#!/usr/bin/env bash
# NFR acceptance measurements for Vein (PRD section 6).
# Usage: scripts/nfr.sh [--idle-seconds 300] [--conns 1000] [--cold-runs 20]
#                       [--soak-seconds 0] [--with-interop] [--out docs/nfr-results.md]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export PATH="$HOME/.blood/bin:$PATH"

IDLE_SECONDS=300
CONNS=1000
COLD_RUNS=20
SOAK_SECONDS=0
WITH_INTEROP=0
OUT=""

while [[ $# -gt 0 ]]; do
  case "$1" in
    --idle-seconds) IDLE_SECONDS="$2"; shift 2 ;;
    --conns) CONNS="$2"; shift 2 ;;
    --cold-runs) COLD_RUNS="$2"; shift 2 ;;
    --soak-seconds) SOAK_SECONDS="$2"; shift 2 ;;
    --with-interop) WITH_INTEROP=1; shift ;;
    --out) OUT="$2"; shift 2 ;;
    -h|--help)
      sed -n '2,4p' "$0"
      exit 0
      ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
done

BIN="${VEIN_BIN:-$ROOT/.blood/nfr-vein}"
if [[ -z "${VEIN_BIN:-}" ]]; then
  mkdir -p "$ROOT/.blood"
  blood build vein.cli.main -o "$BIN" >/dev/null
fi

python3 - "$BIN" "$IDLE_SECONDS" "$CONNS" "$COLD_RUNS" "$SOAK_SECONDS" "$WITH_INTEROP" "$OUT" "$ROOT" <<'PY'
import os, signal, socket, statistics, subprocess, sys, tempfile, time, shutil

bin_path, idle_s, conns_n, cold_runs, soak_s, with_interop, out_path, root = sys.argv[1:]
idle_s = int(idle_s); conns_n = int(conns_n); cold_runs = int(cold_runs); soak_s = int(soak_s); with_interop = int(with_interop)

def rss_kb(pid):
    try:
        with open(f"/proc/{pid}/status") as f:
            for line in f:
                if line.startswith("VmRSS:"):
                    return int(line.split()[1])
    except OSError:
        return -1
    return -1

def fd_count(pid):
    try:
        return len(os.listdir(f"/proc/{pid}/fd"))
    except OSError:
        return -1

def wait_port(port, timeout=5.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            s = socket.create_connection(("127.0.0.1", port), 0.1)
            s.close()
            return True
        except OSError:
            time.sleep(0.005)
    return False

def start_vein(port, extra=None, home=None):
    home = home or tempfile.mkdtemp(prefix="vein-nfr-")
    cfg = os.path.join(home, "config.json")
    with open(cfg, "w") as f:
        f.write('{"mixed_port":%d,"rules":["FINAL,DIRECT"]}' % port)
    env = dict(os.environ, HOME=home)
    p = subprocess.Popen([bin_path, "run", "-c", cfg] + (extra or []), env=env,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return p, home

def stop_vein(p, home):
    if p.poll() is None:
        p.send_signal(signal.SIGTERM)
        try:
            p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            p.kill(); p.wait()
    shutil.rmtree(home, ignore_errors=True)

def p99(values):
    if not values:
        return 0.0
    s = sorted(values)
    idx = max(0, min(len(s) - 1, int(round(0.99 * (len(s) - 1)))))
    return s[idx]

results = {}

# 1. Cold start: process spawn -> mixed port accepts a TCP connection.
cold_ms = []
for i in range(cold_runs):
    port = 18100 + i
    home = tempfile.mkdtemp(prefix="vein-nfr-cold-")
    cfg = os.path.join(home, "config.json")
    with open(cfg, "w") as f:
        f.write('{"mixed_port":%d,"rules":["FINAL,DIRECT"]}' % port)
    env = dict(os.environ, HOME=home)
    t0 = time.perf_counter()
    p = subprocess.Popen([bin_path, "run", "-c", cfg], env=env,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    ok = wait_port(port, 5.0)
    dt = (time.perf_counter() - t0) * 1000.0
    if ok:
        cold_ms.append(dt)
    if p.poll() is None:
        p.send_signal(signal.SIGTERM)
        try:
            p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            p.kill(); p.wait()
    shutil.rmtree(home, ignore_errors=True)
results["cold_p50_ms"] = statistics.median(cold_ms) if cold_ms else -1
results["cold_p99_ms"] = p99(cold_ms)
results["cold_runs"] = len(cold_ms)

# 2. Idle RSS after the configured idle window.
p, home = start_vein(17890)
if not wait_port(17890):
    raise SystemExit("vein did not listen for idle RSS measurement")
time.sleep(idle_s)
results["idle_rss_kb"] = rss_kb(p.pid)
results["idle_fds"] = fd_count(p.pid)
results["idle_seconds"] = idle_s
stop_vein(p, home)

# 3. High-concurrency RSS and FD baseline.
p, home = start_vein(17891)
if not wait_port(17891):
    raise SystemExit("vein did not listen for connection measurement")
time.sleep(0.3)
base_fds = fd_count(p.pid)
base_rss = rss_kb(p.pid)
socks = []
try:
    for _ in range(conns_n):
        s = socket.create_connection(("127.0.0.1", 17891), 5.0)
        socks.append(s)
    time.sleep(1.0)
    results["conns"] = conns_n
    results["conns_rss_kb"] = rss_kb(p.pid)
    results["conns_fds"] = fd_count(p.pid)
    results["base_fds"] = base_fds
    results["base_rss_kb"] = base_rss
finally:
    for s in socks:
        try: s.close()
        except OSError: pass
time.sleep(1.0)
results["after_close_fds"] = fd_count(p.pid)
results["after_close_rss_kb"] = rss_kb(p.pid)
stop_vein(p, home)

# 4. Graceful exit and sysproxy restore (<1s), idle and with an active connection.
def exit_case(port, hold):
    p, home = start_vein(port, ["--sysproxy"])
    if not wait_port(port):
        raise SystemExit("vein did not listen for exit measurement")
    env_file = os.path.join(home, ".config/vein/proxy.env")
    state_file = os.path.join(home, ".config/vein/sysproxy-state.json")
    if not (os.path.exists(env_file) and os.path.exists(state_file)):
        raise SystemExit("sysproxy state was not written")
    s = None
    if hold:
        s = socket.create_connection(("127.0.0.1", port), 2.0)
        s.sendall(b"CONNECT example.com:443 HTTP/1.1\r\nHost: example.com:443\r\n\r\n")
        time.sleep(0.2)
    t0 = time.perf_counter()
    p.send_signal(signal.SIGTERM)
    try:
        rc = p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p.kill(); rc = p.wait()
    dt = (time.perf_counter() - t0) * 1000.0
    restored = not os.path.exists(env_file) and not os.path.exists(state_file)
    if s is not None:
        s.close()
    shutil.rmtree(home, ignore_errors=True)
    return dt, rc, restored

dt_idle, rc_idle, ok_idle = exit_case(17892, False)
dt_hold, rc_hold, ok_hold = exit_case(17893, True)
results["exit_idle_ms"] = dt_idle
results["exit_idle_rc"] = rc_idle
results["exit_idle_restored"] = ok_idle
results["exit_active_ms"] = dt_hold
results["exit_active_rc"] = rc_hold
results["exit_active_restored"] = ok_hold

# 5. Optional soak: periodic connection churn + RSS/FD sampling.
if soak_s > 0:
    p, home = start_vein(17894)
    if not wait_port(17894):
        raise SystemExit("vein did not listen for soak")
    start = time.time()
    max_rss = 0; max_fd = 0; min_fd = 10**9; samples = 0; crashes = 0
    next_sample = start
    while time.time() - start < soak_s:
        if p.poll() is not None:
            crashes += 1
            break
        batch = []
        try:
            for _ in range(10):
                s = socket.create_connection(("127.0.0.1", 17894), 2.0)
                batch.append(s)
        except OSError:
            crashes += 1
        for s in batch:
            try: s.close()
            except OSError: pass
        now = time.time()
        if now >= next_sample:
            r = rss_kb(p.pid); f = fd_count(p.pid)
            if r > max_rss: max_rss = r
            if f > max_fd: max_fd = f
            if f < min_fd: min_fd = f
            samples += 1
            next_sample = now + 60.0
        time.sleep(5.0)
    results["soak_seconds"] = soak_s
    results["soak_samples"] = samples
    results["soak_max_rss_kb"] = max_rss
    results["soak_max_fds"] = max_fd
    results["soak_min_fds"] = min_fd
    results["soak_crashes"] = crashes
    stop_vein(p, home)

# 6. Optional interop suite (requires scripts/interop/run-fixtures.sh running).
if with_interop:
    r = subprocess.run(["blood", "test", "--tag", "interop"], cwd=root,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    results["interop_rc"] = r.returncode
    results["interop_tail"] = "\n".join(r.stdout.strip().splitlines()[-3:])

def mb(kb):
    return "%.2f MB" % (kb / 1024.0) if kb >= 0 else "n/a"

lines = []
lines.append("## 实测结果（Linux 云工作区）")
lines.append("")
lines.append("| 指标 | 目标 | 实测 | 结论 |")
lines.append("| :--- | :--- | :--- | :--- |")
cold_ok = results["cold_p99_ms"] < 200.0
lines.append("| 冷启动 P99（%d 次） | < 200 ms | %.1f ms（P50 %.1f ms） | %s |" % (
    results["cold_runs"], results["cold_p99_ms"], results["cold_p50_ms"], "通过" if cold_ok else "未达标"))
idle_ok = 0 <= results["idle_rss_kb"] < 20 * 1024
lines.append("| 空载 RSS（静置 %ds） | < 20 MB | %s（FD %d） | %s |" % (
    results["idle_seconds"], mb(results["idle_rss_kb"]), results["idle_fds"], "通过" if idle_ok else "未达标"))
conns_ok = 0 <= results["conns_rss_kb"] < 80 * 1024
lines.append("| %d 活跃连接 RSS | < 80 MB | %s（FD %d，基线 FD %d） | %s |" % (
    results["conns"], mb(results["conns_rss_kb"]), results["conns_fds"], results["base_fds"], "通过" if conns_ok else "未达标"))
fd_ok = results["after_close_fds"] <= results["base_fds"] + 2
lines.append("| 连接关闭后 FD 收敛 | 回到基线 | %d（基线 %d） | %s |" % (
    results["after_close_fds"], results["base_fds"], "通过" if fd_ok else "未达标"))
exit_ok = results["exit_idle_ms"] < 1000.0 and results["exit_idle_restored"] and results["exit_active_ms"] < 1000.0 and results["exit_active_restored"]
lines.append("| 优雅退出 + 系统代理还原（空闲 / 活跃连接） | < 1000 ms 且 100%% 还原 | %.1f ms / %.1f ms，还原 %s / %s | %s |" % (
    results["exit_idle_ms"], results["exit_active_ms"],
    "是" if results["exit_idle_restored"] else "否", "是" if results["exit_active_restored"] else "否",
    "通过" if exit_ok else "未达标"))
if soak_s > 0:
    lines.append("| 长稳采样（%ds） | 零崩溃、FD 稳定 | 崩溃 %d，RSS 峰值 %s，FD %d–%d | %s |" % (
        results["soak_seconds"], results["soak_crashes"], mb(results["soak_max_rss_kb"]),
        results["soak_min_fds"], results["soak_max_fds"], "通过" if results["soak_crashes"] == 0 else "未达标"))
if with_interop:
    lines.append("| 互操作验收（自愈/切换） | 全绿 | exit %d | %s |" % (
        results["interop_rc"], "通过" if results["interop_rc"] == 0 else "未达标"))
lines.append("")
lines.append("说明：")
lines.append("- 空载 RSS 为进程启动并监听后静置 %d 秒的 VmRSS；高并发为 %d 条空闲 TCP 连接到 Mixed 端口后的 VmRSS。" % (results["idle_seconds"], results["conns"]))
lines.append("- 优雅退出测量从发送 SIGTERM 到进程退出并确认 `~/.config/vein/proxy.env` 与 `sysproxy-state.json` 已清理；活跃连接场景保持一条半开 CONNECT 连接。")
lines.append("- 7×24 长稳与真实 Mac 验收需在用户环境运行：`scripts/nfr.sh --soak-seconds 259200`（72 小时）与 macOS 真机 `networksetup` 还原测试。")
if with_interop:
    lines.append("- 互操作测试输出尾部：`%s`" % results["interop_tail"].replace("\n", " / "))
text = "\n".join(lines) + "\n"
print(text)
if out_path:
    with open(out_path, "w") as f:
        f.write(text)
PY
