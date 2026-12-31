#!/usr/bin/env bash
# Builds the native QUIC dependencies required by third_party/quic on clean CI runners:
#   - OpenSSL 4.1.1 (QUIC TLS callbacks)
#   - ngtcp2 1.27.0 + scripts/patches/ngtcp2-brutal.patch
# Installs both under /usr/local, matching the -I/usr/local/include and -L/usr/local/lib
# flags declared by third_party/quic/package.blood (and /opt/homebrew paths on macOS).
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
prefix="${VEIN_NATIVE_PREFIX:-/usr/local}"
jobs="$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)"
tmp="${RUNNER_TEMP:-/tmp}/vein-native-deps"
rm -rf "$tmp"
mkdir -p "$tmp"

run_root() {
  if [ "$(id -u)" -eq 0 ]; then
    "$@"
  else
    sudo "$@"
  fi
}

case "$(uname -s):$(uname -m)" in
  Linux:x86_64) openssl_target="linux-x86_64" ;;
  Darwin:arm64) openssl_target="darwin64-arm64-cc" ;;
  Darwin:x86_64) openssl_target="darwin64-x86_64-cc" ;;
  *)
    echo "unsupported platform: $(uname -s) $(uname -m)" >&2
    exit 1
    ;;
esac

if [ "$(uname -s)" = "Linux" ] && ! command -v cmake >/dev/null 2>&1; then
  run_root apt-get update -qq
  run_root apt-get install -y -qq --no-install-recommends build-essential cmake pkg-config
fi
if [ "$(uname -s)" = "Darwin" ] && ! command -v cmake >/dev/null 2>&1; then
  brew install cmake
fi

# macOS runner images preinstall an unpatched Homebrew ngtcp2 whose headers and
# libraries shadow /usr/local under the package's -I/-L search order; install the
# patched build into the Homebrew prefix so it wins that lookup.
ngtcp2_prefix="$prefix"
if [ "$(uname -s)" = "Darwin" ] && command -v brew >/dev/null 2>&1; then
  brew_prefix="$(brew --prefix)"
  if [ -n "$brew_prefix" ] && [ -d "$brew_prefix" ]; then
    ngtcp2_prefix="$brew_prefix"
  fi
fi

echo "building OpenSSL 4.1.1 for $openssl_target into $prefix"
git clone -q --depth 1 --branch openssl-4.1.1 https://github.com/openssl/openssl.git "$tmp/openssl"
(
  cd "$tmp/openssl"
  ./Configure "$openssl_target" --prefix="$prefix" --openssldir="$prefix/ssl" shared no-tests no-docs
  make -j"$jobs"
  run_root make install_sw
) >"$tmp/openssl-build.log" 2>&1 || {
  tail -n 120 "$tmp/openssl-build.log" >&2
  exit 1
}

if [ -d "$prefix/lib64" ]; then
  for f in "$prefix"/lib64/libssl.so* "$prefix"/lib64/libcrypto.so*; do
    [ -e "$f" ] || continue
    run_root ln -sf "$f" "$prefix/lib/$(basename "$f")"
  done
fi

echo "building patched ngtcp2 1.27.0 into $ngtcp2_prefix"
git clone -q --depth 1 --branch v1.27.0 https://github.com/ngtcp2/ngtcp2.git "$tmp/ngtcp2"
(
  cd "$tmp/ngtcp2"
  git checkout -q 7e02290
  git apply "$root/scripts/patches/ngtcp2-brutal.patch"
  cmake -S . -B build \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$ngtcp2_prefix" \
    -DENABLE_SHARED_LIB=ON \
    -DENABLE_STATIC_LIB=ON \
    -DENABLE_LIB_ONLY=ON \
    -DBUILD_TESTING=OFF \
    -DOPENSSL_ROOT_DIR="$prefix" \
    -DCMAKE_PREFIX_PATH="$prefix"
  cmake --build build -j"$jobs"
  run_root cmake --install build
) >"$tmp/ngtcp2-build.log" 2>&1 || {
  tail -n 120 "$tmp/ngtcp2-build.log" >&2
  exit 1
}

if [ "$(uname -s)" = "Linux" ]; then
  run_root ldconfig
fi

grep -q "NGTCP2_CC_ALGO_BRUTAL" "$ngtcp2_prefix/include/ngtcp2/ngtcp2.h"
echo "native QUIC dependencies installed"
