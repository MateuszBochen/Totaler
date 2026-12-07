#!/usr/bin/env bash
# Buduje aplikacje i paczke .deb w katalogu build/
set -euo pipefail
cd "$(dirname "$0")"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
(cd build && cpack -G DEB)
ls -1 build/*.deb
