#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p dist
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build -j"$(nproc)" >/dev/null
(cd build && cpack -G DEB && cpack -G RPM)
cp -f build/*.deb dist/ 2>/dev/null || true
cp -f build/*.rpm dist/ 2>/dev/null || true
ls -lh dist/
