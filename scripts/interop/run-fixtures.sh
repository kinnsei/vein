#!/usr/bin/env bash
# Starts the local interop fixtures used by the interop tests:
#   - test CA + localhost cert (/tmp/vein-certs)
#   - OpenSSL TLS 1.3 echo server on 127.0.0.1:8443
#   - local HTTPS DoH server on 127.0.0.1:18446
#   - sing-box Hysteria2 server on UDP 18443 (Docker, host network)
#   - sing-box Hysteria2 + Salamander server on UDP 18445 (Docker, host network, obfs password obfs-secret)
#   - sing-box AnyTLS server on TCP 18444 (Docker, host network, password test-password)
#   - UDP port-hopping forwarder on 127.0.0.1:19000-19002 -> 18443
#   - local HTTP target on 127.0.0.1:18080
set -euo pipefail
if [ -z "${OPENSSL_CONF:-}" ] && [ ! -f /usr/local/ssl/openssl.cnf ] && [ -f /etc/ssl/openssl.cnf ]; then
  export OPENSSL_CONF=/etc/ssl/openssl.cnf
fi
root="$(cd "$(dirname "$0")/../.." && pwd)"
certs=/tmp/vein-certs
"$root/scripts/gen-test-certs.sh" "$certs"

mkdir -p /tmp/vein-www
echo 'hello-vein' > /tmp/vein-www/index.html

openssl s_server -accept 127.0.0.1:8443 -cert "$certs/server.pem" -key "$certs/server.key" \
  -CAfile "$certs/ca.pem" -tls1_3 -alpn h2,http/1.1 -rev -quiet -naccept 200 &
pids=("$!")

python3 -m http.server 18080 --bind 127.0.0.1 --directory /tmp/vein-www >/dev/null 2>&1 &
pids+=("$!")

python3 "$root/scripts/interop/doh_server.py" "$certs/server.pem" "$certs/server.key" 18446 >/dev/null 2>&1 &
pids+=("$!")

python3 "$root/scripts/interop/udp-hop-forwarder.py" 19000 19002 18443 >/dev/null 2>&1 &
pids+=("$!")

python3 "$root/scripts/interop/udp-hop-forwarder.py" 19020 19022 18443 >/dev/null 2>&1 &
pids+=("$!")

docker run --rm --network host -v "$certs:/certs:ro" -v "$root/scripts/interop:/etc/sing-box:ro" \
  ghcr.io/sagernet/sing-box:latest run -c /etc/sing-box/sing-box-hy2.json >/dev/null 2>&1 &
pids+=("$!")

docker run --rm --network host -v "$certs:/certs:ro" -v "$root/scripts/interop:/etc/sing-box:ro" \
  ghcr.io/sagernet/sing-box:latest run -c /etc/sing-box/sing-box-hy2-obfs.json >/dev/null 2>&1 &
pids+=("$!")

docker run --rm --network host -v "$certs:/certs:ro" -v "$root/scripts/interop:/etc/sing-box:ro" \
  ghcr.io/sagernet/sing-box:latest run -c /etc/sing-box/sing-box-anytls.json >/dev/null 2>&1 &
pids+=("$!")

cleanup() {
  for pid in "${pids[@]}"; do kill "$pid" 2>/dev/null || true; done
  docker rm -f "$(docker ps -q --filter ancestor=ghcr.io/sagernet/sing-box:latest)" >/dev/null 2>&1 || true
}
trap cleanup EXIT INT TERM

echo "fixtures running; Ctrl-C to stop"
wait
