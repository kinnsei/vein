#!/usr/bin/env bash
# Transparent UDP flow soak for Linux (requires root/CAP_NET_ADMIN and ip netns).
# Usage: scripts/transparent-soak.sh [--flows 200] [--idle-seconds 35] [--soak-seconds 0] [--bin PATH]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export PATH="$HOME/.blood/bin:$PATH"

FLOWS=200
IDLE_SECONDS=35
SOAK_SECONDS=0
BIN="${VEIN_BIN:-$ROOT/.blood/transparent-soak-vein}"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --flows) FLOWS="$2"; shift 2 ;;
    --idle-seconds) IDLE_SECONDS="$2"; shift 2 ;;
    --soak-seconds) SOAK_SECONDS="$2"; shift 2 ;;
    --bin) BIN="$2"; shift 2 ;;
    -h|--help)
      sed -n '2,3p' "$0"
      exit 0
      ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
done

if [[ -z "${VEIN_BIN:-}" ]]; then
  mkdir -p "$ROOT/.blood"
  blood build vein.cli.main -o "$BIN" >/dev/null
fi

NS="vein-soak-$$"
TMP="$(mktemp -d /tmp/vein-soak-XXXXXX)"
VPID=""

cleanup() {
  set +e
  if [[ -n "$VPID" ]]; then
    sudo -n kill -TERM "$VPID" 2>/dev/null
    sleep 0.5
  fi
  for pid in $(sudo -n ip netns pids "$NS" 2>/dev/null); do
    sudo -n kill -KILL "$pid" 2>/dev/null
  done
  sudo -n ip netns del "$NS" 2>/dev/null
  rm -rf "$TMP"
}
trap cleanup EXIT

if ! sudo -n true 2>/dev/null; then
  echo "transparent-soak: passwordless sudo is required for ip netns" >&2
  exit 1
fi

cat > "$TMP/udp_echo.py" <<'PY'
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(('127.0.0.1', 18082))
while True:
    data, addr = s.recvfrom(65535)
    s.sendto(b'echo:' + data, addr)
PY

cat > "$TMP/config.json" <<'JSON'
{"mixed_port":17896,"rules":["FINAL,DIRECT"]}
JSON

cat > "$TMP/soak.py" <<'PY'
import os, socket, sys, time

flows = int(sys.argv[1])
idle_s = int(sys.argv[2])
soak_s = int(sys.argv[3])
vpid = int(sys.argv[4])

def fds():
    return len(os.listdir(f"/proc/{vpid}/fd"))

def rss_kb():
    with open(f"/proc/{vpid}/status") as f:
        for line in f:
            if line.startswith("VmRSS:"):
                return int(line.split()[1])
    return -1

def dns_map():
    q = b'\x12\x34\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00' + b'\x03127\x010\x010\x011\x00\x00\x01\x00\x01'
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(3)
    s.bind(('127.0.0.1', 0))
    s.sendto(q, ('198.18.0.3', 53))
    data, _ = s.recvfrom(512)
    s.close()
    return b'\xc6\x12\x00\x03' in data

def send_flows(n, prefix):
    socks = []
    for i in range(n):
        c = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        c.settimeout(3)
        c.bind(('127.0.0.1', 0))
        c.sendto(f'{prefix}-{i}'.encode(), ('198.18.0.3', 18082))
        socks.append(c)
    ok = 0
    for c in socks:
        try:
            data, addr = c.recvfrom(2048)
            if data.startswith(b'echo:') and addr == ('198.18.0.3', 18082):
                ok += 1
        except Exception:
            pass
        c.close()
    return ok

def trigger():
    c = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    c.settimeout(3)
    c.bind(('127.0.0.1', 0))
    c.sendto(b'after-idle', ('198.18.0.3', 18082))
    data, _ = c.recvfrom(2048)
    c.close()
    return data

if not dns_map():
    print('dns map failed')
    sys.exit(1)

base_fd = fds()
base_rss = rss_kb()
print(f"baseline: fds={base_fd} rss={base_rss}kB")
ok = send_flows(flows, 'flow')
print(f"flows: {ok}/{flows} ok, fds={fds()} rss={rss_kb()}kB")
if ok != flows:
    sys.exit(1)

time.sleep(idle_s)
idle_fd = fds()
idle_rss = rss_kb()
print(f"after {idle_s}s idle: fds={idle_fd} rss={idle_rss}kB")
reply = trigger()
print(f"after-idle reply: {reply!r}, fds={fds()} rss={rss_kb()}kB")
if idle_fd > base_fd + 5:
    print(f"fd leak: {idle_fd} > {base_fd}+5")
    sys.exit(1)

if soak_s > 0:
    start = time.time()
    max_fd = fds()
    max_rss = rss_kb()
    batches = 0
    while time.time() - start < soak_s:
        got = send_flows(10, f'churn-{batches}')
        if got != 10:
            print(f"churn batch {batches} failed: {got}/10")
            sys.exit(1)
        batches += 1
        max_fd = max(max_fd, fds())
        max_rss = max(max_rss, rss_kb())
        time.sleep(5)
    time.sleep(idle_s)
    end_fd = fds()
    end_rss = rss_kb()
    print(f"soak {soak_s}s: batches={batches} max_fds={max_fd} max_rss={max_rss}kB end_fds={end_fd} end_rss={end_rss}kB")
    if end_fd > base_fd + 5:
        print(f"fd leak after soak: {end_fd} > {base_fd}+5")
        sys.exit(1)
PY

sudo -n ip netns del "$NS" 2>/dev/null || true
sudo -n ip netns add "$NS"
sudo -n ip netns exec "$NS" ip link set lo up
sudo -n ip netns exec "$NS" python3 -u "$TMP/udp_echo.py" >"$TMP/udp.log" 2>&1 &
sleep 0.5
sudo -n ip netns exec "$NS" "$BIN" run -c "$TMP/config.json" --transparent >"$TMP/vein.log" 2>&1 &
for _ in $(seq 1 50); do
  if grep -q "transparent proxy enabled" "$TMP/vein.log" 2>/dev/null; then break; fi
  sleep 0.1
done
if ! grep -q "transparent proxy enabled" "$TMP/vein.log" 2>/dev/null; then
  echo "transparent-soak: vein failed to start" >&2
  cat "$TMP/vein.log" >&2
  exit 1
fi
VPID="$(pgrep -f "^$BIN run" | head -1)"
if [[ -z "$VPID" ]]; then
  echo "transparent-soak: vein pid not found" >&2
  exit 1
fi

sudo -n ip netns exec "$NS" python3 -u "$TMP/soak.py" "$FLOWS" "$IDLE_SECONDS" "$SOAK_SECONDS" "$VPID"
