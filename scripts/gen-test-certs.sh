#!/usr/bin/env bash
# Generates a throwaway CA and localhost server certificate for Phase 0 TLS probes.
set -euo pipefail
if [ -z "${OPENSSL_CONF:-}" ] && [ ! -f /usr/local/ssl/openssl.cnf ] && [ -f /etc/ssl/openssl.cnf ]; then
  export OPENSSL_CONF=/etc/ssl/openssl.cnf
fi
out="${1:-/tmp/vein-certs}"
mkdir -p "$out"
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes \
  -keyout "$out/ca.key" -out "$out/ca.pem" -days 365 -subj "/CN=Vein Test CA" \
  -addext "basicConstraints=critical,CA:TRUE" -addext "keyUsage=critical,keyCertSign,cRLSign" 2>/dev/null
openssl req -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes \
  -keyout "$out/server.key" -out "$out/server.csr" -subj "/CN=localhost" 2>/dev/null
cat > "$out/server.ext" <<EXT
basicConstraints=CA:FALSE
keyUsage=digitalSignature
extendedKeyUsage=serverAuth
subjectAltName=DNS:localhost,IP:127.0.0.1
EXT
openssl x509 -req -in "$out/server.csr" -CA "$out/ca.pem" -CAkey "$out/ca.key" -CAcreateserial \
  -out "$out/server.pem" -days 365 -extfile "$out/server.ext" 2>/dev/null
echo "certs in $out"
