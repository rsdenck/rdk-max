#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$HOME/.cargo/bin:$PATH"

echo "[1/3] Rust core tests"
(cd core && cargo test --release)

echo "[2/3] CMake configure"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release

echo "[3/3] Build"
cmake --build build -j"$(nproc)"

echo "OK: build/matrix"
