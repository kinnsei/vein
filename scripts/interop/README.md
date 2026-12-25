# Interop fixtures

Interop tests use real reference implementations as peers:

- **OpenSSL `s_server`** (`127.0.0.1:8443`, TLS 1.3, ALPN `h2,http/1.1`, `-rev` echo) for the TLS probe.
- **sing-box Hysteria2** (`ghcr.io/sagernet/sing-box:latest`, UDP `18443`, password `test-password`) for Hysteria2 TCP/UDP, Brutal, and failover tests.
- **sing-box Hysteria2 + Salamander** (UDP `18445`, password `test-password`, obfs `salamander` / `obfs-secret`) for the obfuscation test.
- **sing-box AnyTLS** (`ghcr.io/sagernet/sing-box:latest`, TCP `18444`, password `test-password`, TLS cert from `/tmp/vein-certs`) for AnyTLS session reuse, UoT v2, and failover backup tests.
- **UDP port-hopping forwarder** (`scripts/interop/udp-hop-forwarder.py`, `127.0.0.1:19000-19002` -> `18443`) for the Hysteria2 port-hopping test.
- **Local HTTP target** (`127.0.0.1:18080`) reached through the Hysteria2 / AnyTLS TCP request path and used as the policy-group `test_url`.
- The failover acceptance test starts its own `scripts/interop/udp-block-relay.py` on `127.0.0.1:19010` -> `18443` and drops Hysteria2 traffic while `/tmp/vein-relay-block` exists.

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
