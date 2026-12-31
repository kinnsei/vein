#!/usr/bin/env bash
set -euo pipefail

export PATH="$HOME/.blood/bin:$PATH"

blood --version
blood pkg fetch
blood check
blood lint
# Interop tests need local OpenSSL s_server / sing-box fixtures (scripts/interop).
blood test --skip-tag interop
