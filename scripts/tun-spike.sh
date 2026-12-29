#!/bin/bash
# Netns + /dev/net/tun spike for Vein (Phase 3).
# Build the probe first: blood build vein.spike.tun.main -o /tmp/tun-probe
set -u
BIN=${1:-/tmp/tun-probe}
NS=${VEIN_TUN_NS:-vein-tun-spike}
LOG=${TMPDIR:-/tmp}/vein-tun-spike-probe.log
if [ ! -x "$BIN" ]; then
  echo "tun-spike: probe binary not found or not executable: $BIN" >&2
  exit 2
fi
if ! sudo -n true 2>/dev/null; then
  echo "tun-spike: passwordless sudo is required for ip netns" >&2
  exit 2
fi
TMP=$(mktemp -d)
cleanup() {
  sudo -n ip netns del "$NS" 2>/dev/null || true
  rm -rf "$TMP"
}
trap cleanup EXIT
cat > "$TMP/client.py" <<'PY'
import socket, struct

def build_dns(name, qid=0x1234):
    parts = b"".join(bytes([len(p)]) + p.encode() for p in name.split("."))
    return struct.pack("!HHHHHH", qid, 0x0100, 1, 0, 0, 0) + parts + b"\x00" + struct.pack("!HH", 1, 1)

def parse_a(resp):
    if len(resp) < 12:
        raise RuntimeError("short dns")
    ancount = struct.unpack("!H", resp[6:8])[0]
    pos = 12
    while resp[pos] != 0:
        pos += 1 + resp[pos]
    pos += 5
    if ancount < 1:
        raise RuntimeError("no answer")
    if resp[pos] & 0xC0 == 0xC0:
        pos += 2
    else:
        while resp[pos] != 0:
            pos += 1 + resp[pos]
        pos += 1
    typ, cls, ttl, rdlen = struct.unpack("!HHIH", resp[pos:pos+10])
    pos += 10
    if typ != 1 or rdlen != 4:
        raise RuntimeError(f"unexpected answer {typ} {rdlen}")
    return socket.inet_ntoa(resp[pos:pos+4])

s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.settimeout(2.0)
s.sendto(build_dns("example.com"), ("198.18.0.2", 53))
resp, addr = s.recvfrom(512)
fake_ip = parse_a(resp)
print(f"dns reply from {addr} ancount {struct.unpack('!H', resp[6:8])[0]} fake ip {fake_ip}", flush=True)

u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u.settimeout(2.0)
payload = b"hello-tun-udp"
u.sendto(payload, (fake_ip, 12345))
echo, src = u.recvfrom(512)
print(f"udp echo from {src} bytes {len(echo)} payload {echo.decode(errors='replace')}", flush=True)
if echo != payload:
    raise SystemExit("udp echo mismatch")

t = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
t.settimeout(1.0)
try:
    t.connect((fake_ip, 443))
    raise SystemExit("tcp connected without a user-space stack")
except OSError as e:
    print(f"tcp connect (expected timeout) {type(e).__name__}", flush=True)
PY
sudo -n ip netns del "$NS" 2>/dev/null || true
sudo -n ip netns add "$NS"
sudo -n ip netns exec "$NS" ip link set lo up
: > "$LOG"
sudo -n ip netns exec "$NS" "$BIN" --name tun0 --seconds 30 >"$LOG" 2>&1 &
PROBE=$!
for _ in $(seq 1 100); do
  if grep -q "tun ready" "$LOG" 2>/dev/null; then break; fi
  sleep 0.05
done
if ! grep -q "tun ready" "$LOG" 2>/dev/null; then
  echo "tun-spike: probe did not become ready" >&2
  cat "$LOG" >&2
  exit 1
fi
sudo -n ip netns exec "$NS" python3 "$TMP/client.py" || { cat "$LOG" >&2; exit 1; }
sudo -n ip netns exec "$NS" pkill -TERM -x tun-probe || true
wait $PROBE 2>/dev/null || true
cat "$LOG"
if grep -q "lookup 2022" <(sudo -n ip netns exec "$NS" ip rule show); then
  echo "tun-spike: ip rule cleanup failed" >&2
  exit 1
fi
if [ -n "$(sudo -n ip netns exec "$NS" ip route show table 2022)" ]; then
  echo "tun-spike: route cleanup failed" >&2
  exit 1
fi
if sudo -n ip netns exec "$NS" ip link show tun0 >/dev/null 2>&1; then
  echo "tun-spike: tun0 still exists after exit" >&2
  exit 1
fi
if ! grep -q "tun probe done" "$LOG"; then
  echo "tun-spike: probe did not exit cleanly" >&2
  exit 1
fi
echo "tun-spike: PASS"
