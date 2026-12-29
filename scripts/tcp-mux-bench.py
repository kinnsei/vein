#!/usr/bin/env python3
"""Benchmark concurrent SOCKS5 TCP flows through a running Vein proxy.

Each flow opens one SOCKS5 connection to a local TCP echo server, then exchanges
request/echo payloads for --duration seconds. The script optionally launches Vein
with --binary/--config, samples /proc/<pid> CPU/RSS/FD/threads, and reports the
aggregate message count, error count and resource peaks.
"""
import argparse
import json
import os
import signal
import socket
import socketserver
import struct
import subprocess
import threading
import time


def recv_exact(sock, n):
    buf = b""
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise RuntimeError("eof")
        buf += chunk
    return buf


def socks_connect(proxy_host, proxy_port, target_host, target_port, timeout=10.0):
    s = socket.create_connection((proxy_host, proxy_port), timeout=timeout)
    s.settimeout(timeout)
    s.sendall(b"\x05\x01\x00")
    if recv_exact(s, 2) != b"\x05\x00":
        raise RuntimeError("socks auth failed")
    s.sendall(b"\x05\x01\x00\x01" + socket.inet_aton(target_host) + struct.pack("!H", target_port))
    hdr = recv_exact(s, 4)
    if hdr[0] != 5 or hdr[1] != 0:
        raise RuntimeError(f"socks connect failed {hdr!r}")
    atyp = hdr[3]
    if atyp == 1:
        recv_exact(s, 4 + 2)
    elif atyp == 3:
        ln = recv_exact(s, 1)[0]
        recv_exact(s, ln + 2)
    elif atyp == 4:
        recv_exact(s, 16 + 2)
    else:
        raise RuntimeError(f"bad atyp {atyp}")
    s.settimeout(timeout)
    return s


class EchoHandler(socketserver.BaseRequestHandler):
    def handle(self):
        while True:
            try:
                data = self.request.recv(65536)
            except OSError:
                return
            if not data:
                return
            try:
                self.request.sendall(data)
            except OSError:
                return


class ThreadingTCPServer(socketserver.ThreadingMixIn, socketserver.TCPServer):
    allow_reuse_address = True
    daemon_threads = True


def read_status(pid):
    out = {}
    try:
        with open(f"/proc/{pid}/status") as f:
            for line in f:
                if line.startswith("VmRSS:"):
                    out["rss_kb"] = int(line.split()[1])
                elif line.startswith("Threads:"):
                    out["threads"] = int(line.split()[1])
    except OSError:
        pass
    try:
        out["fds"] = len(os.listdir(f"/proc/{pid}/fd"))
    except OSError:
        pass
    try:
        with open(f"/proc/{pid}/stat") as f:
            parts = f.read().split()
        out["cpu_ticks"] = int(parts[13]) + int(parts[14])
    except OSError:
        pass
    return out


def wait_port(host, port, timeout=10.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            s = socket.create_connection((host, port), 0.2)
            s.close()
            return True
        except OSError:
            time.sleep(0.02)
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", default="")
    ap.add_argument("--config", default="")
    ap.add_argument("--proxy-host", default="127.0.0.1")
    ap.add_argument("--proxy-port", type=int, default=17890)
    ap.add_argument("--flows", type=int, default=8)
    ap.add_argument("--duration", type=float, default=10.0)
    ap.add_argument("--interval", type=float, default=0.02)
    ap.add_argument("--payload", type=int, default=1024)
    ap.add_argument("--timeout", type=float, default=10.0)
    ap.add_argument("--close-wait", type=float, default=2.0)
    ap.add_argument("--launch-wait", type=float, default=0.0)
    ap.add_argument("--vein-cpu", default="0")
    ap.add_argument("--vein-log", default="")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()

    echo = ThreadingTCPServer(("127.0.0.1", 0), EchoHandler)
    target_port = echo.server_address[1]
    echo_thread = threading.Thread(target=echo.serve_forever, daemon=True)
    echo_thread.start()

    vein = None
    log_file = None
    if args.binary:
        log_path = args.vein_log or "/tmp/tcp-mux-bench-vein.log"
        log_file = open(log_path, "wb")
        cmd = [args.binary, "run", "-c", args.config]
        if args.vein_cpu != "":
            cmd = ["taskset", "-c", args.vein_cpu] + cmd
        vein = subprocess.Popen(cmd, stdout=log_file, stderr=subprocess.STDOUT)
        if not wait_port(args.proxy_host, args.proxy_port, 10.0):
            vein.kill()
            raise SystemExit("proxy port did not open")
        if args.launch_wait > 0:
            time.sleep(args.launch_wait)
    elif not wait_port(args.proxy_host, args.proxy_port, 2.0):
        raise SystemExit("proxy port not reachable")

    payload = (bytes(range(256)) * ((args.payload + 255) // 256))[: args.payload]
    barrier = threading.Barrier(args.flows + 1)
    stop_at = [0.0]
    stats = {"messages": 0, "bytes": 0, "errors": 0}
    stats_lock = threading.Lock()
    sockets = []
    setup_start = time.monotonic()

    def worker(sock):
        try:
            barrier.wait(timeout=args.timeout)
        except threading.BrokenBarrierError:
            with stats_lock:
                stats["errors"] += 1
            return
        msgs = 0
        nbytes = 0
        errors = 0
        try:
            while time.monotonic() < stop_at[0]:
                sock.sendall(payload)
                got = recv_exact(sock, args.payload)
                if got != payload:
                    errors += 1
                    break
                msgs += 1
                nbytes += args.payload
                if args.interval > 0:
                    time.sleep(args.interval)
        except OSError:
            errors += 1
        finally:
            try:
                sock.close()
            except OSError:
                pass
            with stats_lock:
                stats["messages"] += msgs
                stats["bytes"] += nbytes
                stats["errors"] += errors

    threads = []
    try:
        for _ in range(args.flows):
            s = socks_connect(args.proxy_host, args.proxy_port, "127.0.0.1", target_port, args.timeout)
            sockets.append(s)
        setup_ms = (time.monotonic() - setup_start) * 1000.0
        for s in sockets:
            t = threading.Thread(target=worker, args=(s,), daemon=True)
            t.start()
            threads.append(t)

        pid = vein.pid if vein is not None else None
        peak = {"rss_kb": 0, "fds": 0, "threads": 0}
        if pid is not None:
            st = read_status(pid)
            peak.update({k: v for k, v in st.items() if k in peak})
        c0 = st.get("cpu_ticks", 0) if pid is not None else 0

        barrier.wait(timeout=args.timeout)
        run_start = time.monotonic()
        stop_at[0] = run_start + args.duration
        if pid is not None:
            while time.monotonic() < stop_at[0]:
                st = read_status(pid)
                for k in peak:
                    if st.get(k, 0) > peak[k]:
                        peak[k] = st[k]
                time.sleep(0.05)
        else:
            time.sleep(args.duration)
        for t in threads:
            t.join(timeout=args.timeout + 5.0)
        run_elapsed = time.monotonic() - run_start
        if pid is not None:
            st = read_status(pid)
            for k in peak:
                if st.get(k, 0) > peak[k]:
                    peak[k] = st[k]
            c1 = st.get("cpu_ticks", c0)
        else:
            c1 = c0
        if args.close_wait > 0:
            time.sleep(args.close_wait)
        after = read_status(pid) if pid is not None else {}
        cpu_ticks = c1 - c0
        mps = stats["messages"] / run_elapsed if run_elapsed > 0 else 0.0
        summary = {
            "flows": args.flows,
            "duration_s": round(run_elapsed, 3),
            "messages": stats["messages"],
            "bytes": stats["bytes"],
            "errors": stats["errors"],
            "msgs_per_s": round(mps, 1),
            "setup_ms": round(setup_ms, 1),
            "cpu_ticks": cpu_ticks,
            "cpu_pct_one_core": round(cpu_ticks / run_elapsed, 1) if run_elapsed > 0 else 0.0,
            "peak_rss_kb": peak["rss_kb"],
            "peak_fds": peak["fds"],
            "peak_threads": peak["threads"],
            "after_close_fds": after.get("fds", 0),
            "after_close_threads": after.get("threads", 0),
            "after_close_rss_kb": after.get("rss_kb", 0),
        }
        if args.json:
            print(json.dumps(summary))
        else:
            print(
                "flows={flows} dur={duration_s}s msgs={messages} err={errors} "
                "rate={msgs_per_s}/s setup={setup_ms}ms cpu_ticks={cpu_ticks} "
                "cpu={cpu_pct_one_core}% rss={peak_rss_kb}KB fds={peak_fds} "
                "threads={peak_threads} after_fds={after_close_fds} "
                "after_threads={after_close_threads}".format(**summary)
            )
    finally:
        for s in sockets:
            try:
                s.close()
            except OSError:
                pass
        echo.shutdown()
        echo.server_close()
        if vein is not None:
            vein.send_signal(signal.SIGTERM)
            try:
                vein.wait(timeout=5)
            except subprocess.TimeoutExpired:
                vein.kill()
                vein.wait()
        if log_file is not None:
            log_file.close()


if __name__ == "__main__":
    main()
