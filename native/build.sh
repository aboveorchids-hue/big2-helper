#!/bin/bash
# Builds everything here: the native programs into a folder (default /tmp/big2-native) and big2.wasm next to the page.
cd "$(dirname "$0")" || exit 1
OUT=${1:-/tmp/big2-native}; mkdir -p "$OUT"
F="-O3 -march=native -ffast-math -std=c++20 -pthread -Wall -Wno-unused-function -Wno-misleading-indentation"
for p in train match bench swaps learn; do g++ $F -o "$OUT/$p" $p.cpp || exit 1 & done
clang++ --target=wasm32 -O3 -msimd128 -mbulk-memory -mnontrapping-fptoint -msign-ext -ffast-math -nostdlib -fno-exceptions -fno-rtti \
  -fno-threadsafe-statics -std=c++17 -Wall -Wno-unused-function -Wno-unused-variable -Wl,--no-entry -Wl,--import-undefined \
  -Wl,-z,stack-size=1048576 -o "$OUT/big2.wasm" wasm.cpp || exit 1
wait; [ -n "$2" ] && cp "$OUT/big2.wasm" "$2"
ls -la "$OUT"
