# Interop fixtures

Interop tests use real reference implementations as peers:

- **OpenSSL `s_server`** (`127.0.0.1:8443`, TLS 1.3, ALPN `h2,http/1.1`, `-rev` echo) for the TLS probe.
- **sing-box** (`ghcr.io/sagernet/sing-box:latest`, Hysteria2 on UDP `18443`, password `test-password`) for the Hysteria2 probe.
- **sing-box AnyTLS** (`ghcr.io/sagernet/sing-box:latest`, AnyTLS on TCP `18444`, password `test-password`, TLS cert from `/tmp/vein-certs`) for the AnyTLS session reuse and UoT v2 tests.
- **Local HTTP target** (`127.0.0.1:18080`) reached through the Hysteria2 / AnyTLS TCP request path.

Start everything with:

```sh
scripts/interop/run-fixtures.sh
```

Then run the interop tests:

```sh
export PATH="$HOME/.blood/bin:$PATH"
blood test --tag interop
```

The default CI suite skips these tests (`blood test --skip-tag interop`).
