# ngtcp2 Brutal congestion control patch

Hysteria2 uses the **Brutal** congestion controller: a fixed-rate, loss-insensitive sender that
paces at the configured bandwidth instead of backing off on packet loss. Upstream ngtcp2 1.27.0
ships Cubic, Reno and BBR only, so Vein carries a small patch that adds
`NGTCP2_CC_ALGO_BRUTAL` and `ngtcp2_conn_set_brutal_rate`.

The patch lives at [`scripts/patches/ngtcp2-brutal.patch`](../scripts/patches/ngtcp2-brutal.patch)
against ngtcp2 commit `7e02290` (v1.27.0).

## What the patch adds

- `lib/includes/ngtcp2/ngtcp2.h`: `NGTCP2_CC_ALGO_BRUTAL = 0x03` and
  `ngtcp2_conn_set_brutal_rate(conn, tx_bps, rx_bps)`.
- `lib/ngtcp2_cc.h` / `lib/ngtcp2_cc.c`: `ngtcp2_cc_brutal` — cwnd = 2 × BDP, pacing interval
  `(1e9 << 10) / tx_bps`, fixed send quantum, and loss events do not reduce cwnd.
- `lib/ngtcp2_conn.h` / `lib/ngtcp2_conn.c`: stores the Brutal state in the congestion-controller
  union and wires the setter.

`third_party/quic/quic_shim.c` maps `CongestionControl.Brutal` to `NGTCP2_CC_ALGO_BRUTAL` and calls
`ngtcp2_conn_set_brutal_rate` with the configured `brutal_tx_bps` / `brutal_rx_bps`.

## Build and install

```sh
git clone https://github.com/ngtcp2/ngtcp2.git
cd ngtcp2
git checkout 7e02290
git apply /path/to/vein/scripts/patches/ngtcp2-brutal.patch
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local \
  -DENABLE_SHARED_LIB=ON -DENABLE_STATIC_LIB=ON
cmake --build build -j
sudo cmake --install build
sudo ldconfig
```

Verify the symbol is exported:

```sh
nm -D /usr/local/lib/libngtcp2.so.16 | grep ngtcp2_conn_set_brutal_rate
```

Without the patched library, `blood build` still links (the shim references the symbol), but the
Hysteria2 Brutal path fails at runtime; rebuild and reinstall ngtcp2 before running the Hysteria2
interop tests.
