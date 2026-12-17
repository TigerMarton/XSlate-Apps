#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -lt 2 ]; then
  echo "Usage: $0 <app-dir> <output.xapp>" >&2
  exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP_DIR="$(cd "$1" && pwd)"
OUT_XAPP="$2"

SRC=""
if [ -f "$APP_DIR/main.cpp" ]; then
  SRC="$APP_DIR/main.cpp"
elif [ -f "$APP_DIR/main.c" ]; then
  SRC="$APP_DIR/main.c"
else
  echo "Error: no main.c or main.cpp found in $APP_DIR" >&2
  exit 1
fi

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

WASI_CLANG="${WASI_SDK_PATH:-$HOME/.local/wasi-sdk}/bin/clang++"

if [ -f "$APP_DIR/wasi.txt" ] && [ -x "$WASI_CLANG" ]; then
  # Multi-file C++17 WASI reactor build (compiles native CrossPlay *Core.cpp verbatim!)
  SRCS=("$APP_DIR"/*.cpp)
  INIT_MEM=262144
  MEM_KB="$(python3 -c 'import json,sys; print(int(json.load(open(sys.argv[1])).get("memory_kb", 256)))' "$APP_DIR/manifest.json" 2>/dev/null || echo 256)"
  if [ "$MEM_KB" -gt 512 ]; then
    # Round up to 64 KiB WebAssembly page boundary
    INIT_MEM=$(( ((MEM_KB * 1024 + 65535) / 65536) * 65536 ))
  fi
  "$WASI_CLANG" \
    --target=wasm32-wasi \
    -mexec-model=reactor \
    -Os \
    -ffunction-sections \
    -fdata-sections \
    -std=c++17 \
    -fno-exceptions \
    -fno-rtti \
    -I"$SCRIPT_DIR" \
    -I"$APP_DIR" \
    -Wl,--gc-sections \
    -Wl,--strip-all \
    -Wl,--allow-undefined \
    -Wl,--export=app_init \
    -Wl,--export=app_loop \
    -Wl,--export=app_render \
    -Wl,--export=app_on_exit \
    -Wl,--initial-memory="$INIT_MEM" \
    -Wl,--max-memory=2097152 \
    -Wl,-z,stack-size=32768 \
    "${SRCS[@]}" \
    -o "$WORK_DIR/app.wasm"
else
  COMMON_FLAGS=(
    --target=wasm32
    -nostdlib
    -fno-builtin
    -Os
    -I"$SCRIPT_DIR"
    -Wl,--no-entry
    -Wl,--allow-undefined
    -Wl,--export=app_init
    -Wl,--export=app_loop
    -Wl,--export=app_render
    -Wl,--export=app_on_exit
    -Wl,--initial-memory=65536
    -Wl,--max-memory=262144
    -Wl,-z,stack-size=16384
  )

  if [[ "$SRC" == *.cpp ]]; then
    clang++ "${COMMON_FLAGS[@]}" -std=c++17 -fno-exceptions -fno-rtti "$SRC" -o "$WORK_DIR/app.wasm"
  else
    clang "${COMMON_FLAGS[@]}" -std=c11 "$SRC" -o "$WORK_DIR/app.wasm"
  fi
fi

cp "$APP_DIR/manifest.json" "$WORK_DIR/manifest.json"
if [ -f "$APP_DIR/icon32.bin" ]; then
  cp "$APP_DIR/icon32.bin" "$WORK_DIR/icon32.bin"
fi

mkdir -p "$(dirname "$OUT_XAPP")"
rm -f "$OUT_XAPP"
# Deterministic ZIP metadata (fixed mtime + -X strips UID/GID/extra timestamps)
# so unchanged packages keep identical SHA-256 hashes across catalog rebuilds.
touch -t 202601010000.00 "$WORK_DIR/manifest.json" "$WORK_DIR/app.wasm"
if [ -f "$WORK_DIR/icon32.bin" ]; then
  touch -t 202601010000.00 "$WORK_DIR/icon32.bin"
fi
(cd "$WORK_DIR" && zip -q -X -r "$OUT_XAPP" manifest.json app.wasm $([ -f icon32.bin ] && echo icon32.bin))

echo "Built $OUT_XAPP ($(stat -c%s "$WORK_DIR/app.wasm") bytes wasm, $(stat -c%s "$OUT_XAPP") bytes xapp)"
