#!/usr/bin/env bash
# Generates a CN IPv4 CIDR list for config `geoip_file` from APNIC delegated stats.
# Usage: scripts/gen-geoip-cn.sh [delegated-apnic-latest-or-url] > cn-cidrs.txt
set -euo pipefail

source="${1:-https://ftp.apnic.net/stats/apnic/delegated-apnic-latest}"
input=""
cleanup() {
  if [ -n "$input" ]; then rm -f "$input"; fi
}
trap cleanup EXIT

if [ -f "$source" ]; then
  input="$source"
else
  input="$(mktemp)"
  curl -fsSL "$source" -o "$input"
fi

python3 - "$input" <<'PY'
import ipaddress
import sys

ranges = []
with open(sys.argv[1], encoding="utf-8") as f:
    for line in f:
        if line.startswith("#") or not line.strip():
            continue
        parts = line.strip().split("|")
        if len(parts) < 7 or parts[1] != "CN" or parts[2] != "ipv4" or parts[6] not in ("allocated", "assigned"):
            continue
        start = int(ipaddress.IPv4Address(parts[3]))
        count = int(parts[4])
        ranges.append((start, start + count - 1))

ranges.sort()
merged = []
for start, end in ranges:
    if merged and start <= merged[-1][1] + 1:
        merged[-1] = (merged[-1][0], max(merged[-1][1], end))
    else:
        merged.append((start, end))

out = []
for start, end in merged:
    while start <= end:
        size = 1
        while size * 2 <= end - start + 1 and (start % (size * 2)) == 0:
            size *= 2
        prefix = 32 - (size.bit_length() - 1)
        out.append((ipaddress.IPv4Address(start), prefix))
        start += size

print("# Generated from APNIC delegated stats (CN ipv4 allocated)")
for addr, prefix in out:
    print(f"{addr}/{prefix}")
PY
