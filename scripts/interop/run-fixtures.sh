#!/usr/bin/env bash
# Starts the local interop fixtures used by the interop tests:
#   - test CA + localhost cert (/tmp/vein-certs)
#   - OpenSSL TLS 1.3 echo server on 127.0.0.1:8443
#   - sing-box Hysteria2 server on UDP 18443 (Docker, host network)
#   - sing-box AnyTLS server on TCP 18444 (Docker, host network, password test-password)
#   - local HTTP target on 127.0.0.1:18080
set -euo pipefail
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

docker run --rm --network host -v "$certs:/certs:ro" -v "$root/scripts/interop:/etc/sing-box:ro" \
  ghcr.io/sagernet/sing-box:latest run -c /etc/sing-box/sing-box-hy2.json >/dev/null 2>&1 &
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
