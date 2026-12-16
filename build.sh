#!/usr/bin/env bash
set -euo pipefail

MODE="${1:-debug}"

case "$MODE" in
    debug)
        cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
        cmake --build build
        ;;
    release)
        cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
        cmake --build build
        ;;
    clean)
        rm -rf build
        ;;
    *)
        echo "Usage: $0 [debug|release|clean]" >&2
        exit 1
        ;;
esac
