#!/usr/bin/env bash
# Verifies the Linux netlink SysEvent provider in an isolated user+network namespace.
# Requires `unshare -Urn` and `ip` (no root on the host).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export PATH="$HOME/.blood/bin:$PATH"

if ! unshare -Urn true 2>/dev/null; then
  echo "sysevent-netlink-test: unshare -Urn is required" >&2
  exit 1
fi

cd "$ROOT"
unshare -Urn bash -c '
  set -euo pipefail
  export PATH="$HOME/.blood/bin:$PATH"
  (
    for _ in 1 2 3 4 5 6 7 8 9 10 11 12; do
      ip link add veintest0 type veth peer name veintest1 2>/dev/null || true
      sleep 0.25
      ip link del veintest0 2>/dev/null || true
      sleep 0.25
    done
  ) &
  bg=$!
  VEIN_NETLINK_TEST=1 blood test "vein.resilience.native SysEventSource reports interface changes when VEIN_NETLINK_TEST=1" --engine native
  wait "$bg" || true
'
