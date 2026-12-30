#!/usr/bin/env bash
# Blood passes -fno-gnu-inline-asm to C compilers, but pkg/ui's Linux shim emits
# ELF .deplibs via GNU inline asm. Use as BLOOD_CC for native Linux UI builds/tests.
set -euo pipefail

cc="${VEIN_GUI_CC:-clang-19}"
if ! command -v "$cc" >/dev/null 2>&1; then
  cc="${VEIN_GUI_CC:-clang}"
fi

prefix="${WGPU_NATIVE_PREFIX:-/usr/local}"
extra=()
if [ -d "$prefix/include/webgpu" ]; then
  extra+=("-DUI_LINUX_HAS_WGPU=1" "-I$prefix/include")
fi
if [ -d "$prefix/lib" ]; then
  extra+=("-L$prefix/lib" "-Wl,-rpath,$prefix/lib")
fi

args=()
for arg in "$@"; do
  if [ "$arg" = "-fno-gnu-inline-asm" ]; then
    args+=("-fgnu-inline-asm")
  else
    args+=("$arg")
  fi
done

exec "$cc" "${extra[@]}" "${args[@]}"
