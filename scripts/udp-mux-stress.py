#!/usr/bin/env python3
"""Stress concurrent SOCKS5 UDP flows through a running Vein proxy.

Each association multiplexes --flows-per-assoc target flows (distinct target ports),
matching the mixed inbound limit of 64 flows per SOCKS5 UDP association. The script
starts local UDP echo servers, optionally launches Vein with --binary/--config, sends
one datagram per flow, and reports success, errors, CPU ticks, RSS, FD and threads
before/after closing the associations. With --batches N it repeats the whole cycle N
times against the same Vein process and reports aggregate flow counts.
"""
import argparse
import os
import selectors
import signal
import socket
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


def parse_socks_addr(sock, atyp):
    if atyp == 1:
        addr = socket.inet_ntoa(recv_exact(sock, 4))
    elif atyp == 3:
        ln = recv_exact(sock, 1)[0]
        addr = recv_exact(sock, ln).decode()
    elif atyp == 4:
        addr = socket.inet_ntop(socket.AF_INET6, recv_exact(sock, 16))
    else:
        raise RuntimeError(f"bad atyp {atyp}")
    port = struct.unpack("!H", recv_exact(sock, 2))[0]
    if addr == "0.0.0.0":
        addr = "127.0.0.1"
    return addr, port


def open_assoc(proxy_host, proxy_port):
    ctrl = socket.create_connection((proxy_host, proxy_port), timeout=10)
    ctrl.sendall(b"\x05\x01\x00")
    if recv_exact(ctrl, 2) != b"\x05\x00":
        raise RuntimeError("socks auth failed")
    ctrl.sendall(b"\x05\x03\x00\x01\x00\x00\x00\x00\x00\x00")
    hdr = recv_exact(ctrl, 4)
    if hdr[0] != 5 or hdr[1] != 0:
        raise RuntimeError(f"socks udp associate failed {hdr!r}")
    relay = parse_socks_addr(ctrl, hdr[3])
    return ctrl, relay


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


def parse_udp_reply(data):
    if len(data) < 10 or data[0] != 0 or data[1] != 0 or data[2] != 0:
        return None
    atyp = data[3]
    if atyp == 1:
        off = 4 + 4 + 2
    elif atyp == 3:
        if len(data) < 5:
            return None
        off = 4 + 1 + data[4] + 2
    elif atyp == 4:
        off = 4 + 16 + 2
    else:
        return None
    if len(data) < off:
        return None
    return data[off:]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", default="")
    ap.add_argument("--config", default="")
    ap.add_argument("--proxy-host", default="127.0.0.1")
    ap.add_argument("--proxy-port", type=int, default=17890)
    ap.add_argument("--associations", type=int, default=20)
    ap.add_argument("--flows-per-assoc", type=int, default=50)
    ap.add_argument("--timeout", type=float, default=20.0)
    ap.add_argument("--launch-wait", type=float, default=1.5)
    ap.add_argument("--close-wait", type=float, default=2.0)
    ap.add_argument("--between-wait", type=float, default=1.0)
    ap.add_argument("--batches", type=int, default=1)
    ap.add_argument("--vein-log", default="")
    ap.add_argument("--verbose", action="store_true")
    args = ap.parse_args()
    if args.flows_per_assoc < 1 or args.flows_per_assoc > 64:
        raise SystemExit("--flows-per-assoc must be 1..64")

    # One UDP echo socket per target port; all associations reuse these target ports.
    echo_socks = []
    echo_ports = []
    for _ in range(args.flows_per_assoc):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind(("127.0.0.1", 0))
        s.setblocking(False)
        echo_socks.append(s)
        echo_ports.append(s.getsockname()[1])
    stop = threading.Event()

    def echo_loop():
        sel = selectors.DefaultSelector()
        for s in echo_socks:
            sel.register(s, selectors.EVENT_READ)
        try:
            while not stop.is_set():
                for key, _ in sel.select(0.2):
                    s = key.fileobj
                    try:
                        data, addr = s.recvfrom(65535)
                        s.sendto(data, addr)
                    except OSError:
                        pass
        finally:
            sel.close()

    t = threading.Thread(target=echo_loop, daemon=True)
    t.start()

    proc = None
    logf = None
    if args.binary:
        if not args.config:
            raise SystemExit("--config required with --binary")
        if args.vein_log:
            logf = open(args.vein_log, "wb")
            stdout = logf
            stderr = logf
        else:
            stdout = subprocess.DEVNULL
            stderr = subprocess.DEVNULL
        proc = subprocess.Popen([args.binary, "run", "-c", args.config],
                                stdout=stdout, stderr=stderr)
        if not wait_port(args.proxy_host, args.proxy_port):
            proc.kill()
            raise SystemExit("vein did not listen")
        time.sleep(args.launch_wait)

    before = read_status(proc.pid) if proc else {}
    try:
        total_ok = 0
        total_err = 0
        total_open_ms = 0.0
        total_traffic_ms = 0.0
        total_cpu = 0
        max_rss = before.get("rss_kb", 0)
        max_threads = before.get("threads", 0)
        max_fds = before.get("fds", 0)
        after_open = before
        after_traffic = before
        after_close = before
        for batch in range(args.batches):
            ctrls = []
            clients = []
            relay_addrs = []
            t0 = time.perf_counter()
            for i in range(args.associations):
                ctrl, relay = open_assoc(args.proxy_host, args.proxy_port)
                ctrls.append(ctrl)
                relay_addrs.append(relay)
                u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                u.setblocking(False)
                clients.append(u)
            opened_ms = (time.perf_counter() - t0) * 1000.0
            total_open_ms += opened_ms
            batch_after_open = read_status(proc.pid) if proc else {}
            if batch == 0:
                after_open = batch_after_open
            cpu0 = batch_after_open.get("cpu_ticks", 0)

            sel = selectors.DefaultSelector()
            expected = {}
            for ai, (u, relay) in enumerate(zip(clients, relay_addrs)):
                for fi in range(args.flows_per_assoc):
                    payload = f"mux-{batch}-{ai}-{fi}".encode()
                    expected[payload] = True
                    pkt = (b"\x00\x00\x00\x01" + socket.inet_aton("127.0.0.1") +
                           struct.pack("!H", echo_ports[fi]) + payload)
                    u.sendto(pkt, relay)
                sel.register(u, selectors.EVENT_READ, data=ai)

            ok = 0
            err = 0
            deadline = time.time() + args.timeout
            pending = set(expected.keys())
            while pending and time.time() < deadline:
                events = sel.select(max(0.0, min(0.05, deadline - time.time())))
                if not events:
                    continue
                for key, _ in events:
                    u = key.fileobj
                    while True:
                        try:
                            data, _ = u.recvfrom(65535)
                        except BlockingIOError:
                            break
                        except OSError:
                            break
                        payload = parse_udp_reply(data)
                        if payload in pending:
                            pending.discard(payload)
                            ok += 1
                        elif payload is not None:
                            err += 1
            err += len(pending)
            sel.close()
            batch_after_traffic = read_status(proc.pid) if proc else {}
            after_traffic = batch_after_traffic
            cpu1 = batch_after_traffic.get("cpu_ticks", 0)
            traffic_ms = (time.perf_counter() - t0) * 1000.0
            total_traffic_ms += traffic_ms
            total_ok += ok
            total_err += err
            total_cpu += cpu1 - cpu0
            max_rss = max(max_rss, batch_after_open.get("rss_kb", 0), batch_after_traffic.get("rss_kb", 0))
            max_threads = max(max_threads, batch_after_open.get("threads", 0), batch_after_traffic.get("threads", 0))
            max_fds = max(max_fds, batch_after_open.get("fds", 0), batch_after_traffic.get("fds", 0))

            if args.verbose:
                print(f"batch={batch} ok={ok} err={err} open_ms={opened_ms:.1f} traffic_ms={traffic_ms:.1f} "
                      f"status={batch_after_traffic}", flush=True)
            for u in clients:
                u.close()
            for c in ctrls:
                c.close()
            if batch + 1 < args.batches:
                time.sleep(args.between_wait)
            else:
                time.sleep(args.close_wait)
            if args.verbose and proc:
                st = read_status(proc.pid)
                print(f"batch={batch} after_close={st}", flush=True)
        after_close = read_status(proc.pid) if proc else {}
        total_flows = args.associations * args.flows_per_assoc * args.batches
        print(f"batches={args.batches} associations={args.associations} flows_per_assoc={args.flows_per_assoc} "
              f"total_flows={total_flows} ok={total_ok} err={total_err} "
              f"open_ms={total_open_ms:.1f} total_ms={total_traffic_ms:.1f}")
        if proc:
            print(f"vein before={before} after_open={after_open} after_traffic={after_traffic} "
                  f"after_close={after_close} max_rss_kb={max_rss} max_threads={max_threads} "
                  f"max_fds={max_fds} traffic_cpu_ticks={total_cpu}")
    finally:
        stop.set()
        for s in echo_socks:
            try:
                s.close()
            except OSError:
                pass
        if proc and proc.poll() is None:
            proc.send_signal(signal.SIGTERM)
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
        if logf:
            logf.close()


if __name__ == "__main__":
    main()
