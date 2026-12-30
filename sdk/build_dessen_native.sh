#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -lt 2 ]; then
  echo "Usage: $0 <app-dir> <output.dvm> [output.xapp]" >&2
  exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP_DIR="$(cd "$1" && pwd)"
OUT_DVM="$2"
OUT_XAPP="${3:-}"
DESSEN_SDK="${DESSEN_SDK:-$SCRIPT_DIR/dessen_sdk}"
if [ ! -f "$DESSEN_SDK/dessen.h" ]; then
  echo "Error: dessen.h not found in DESSEN_SDK=$DESSEN_SDK" >&2
  exit 1
fi

if [ -z "${RISCV:-}" ]; then
  if command -v riscv64-unknown-elf-gcc >/dev/null 2>&1; then
    RISCV="riscv64-unknown-elf-"
    MARCH="${MARCH:-rv32imc}"
    LIBGCC_MARCH="${LIBGCC_MARCH:-rv32im}"
    PICOLIBC_INC="${PICOLIBC_INC:-/usr/lib/picolibc/riscv64-unknown-elf/include}"
    if [ -z "${PICOLIBC_LIB:-}" ]; then
      for cand in \
        /usr/lib/picolibc/riscv64-unknown-elf/lib/rv32imc/ilp32 \
        /usr/lib/picolibc/riscv64-unknown-elf/lib/rv32im/ilp32 \
        /usr/lib/picolibc/riscv64-unknown-elf/lib/rv32imac/ilp32; do
        if [ -d "$cand" ]; then
          PICOLIBC_LIB="$cand"
          break
        fi
      done
    fi
  elif [ -x "$HOME/.platformio/packages/toolchain-riscv32-esp/bin/riscv32-esp-elf-gcc" ]; then
    RISCV="$HOME/.platformio/packages/toolchain-riscv32-esp/bin/riscv32-esp-elf-"
    MARCH="${MARCH:-rv32imc_zicsr_zifencei}"
    LIBGCC_MARCH="${LIBGCC_MARCH:-rv32imc_zicsr_zifencei}"
    PICOLIBC_INC="${PICOLIBC_INC:-$HOME/.platformio/packages/toolchain-riscv32-esp/picolibc/riscv32-esp-elf/include}"
    PICOLIBC_LIB="${PICOLIBC_LIB:-$HOME/.platformio/packages/toolchain-riscv32-esp/picolibc/riscv32-esp-elf/lib/rv32imc_zicsr_zifencei/ilp32/no-rtti}"
  else
    echo "Error: No RISC-V toolchain found. Install gcc-riscv64-unknown-elf and picolibc-riscv64-unknown-elf, or set RISCV." >&2
    exit 1
  fi
else
  MARCH="${MARCH:-rv32imc}"
  LIBGCC_MARCH="${LIBGCC_MARCH:-$MARCH}"
  PICOLIBC_INC="${PICOLIBC_INC:-/usr/lib/picolibc/riscv64-unknown-elf/include}"
  PICOLIBC_LIB="${PICOLIBC_LIB:-/usr/lib/picolibc/riscv64-unknown-elf/lib/rv32im/ilp32}"
fi

if [ ! -d "${PICOLIBC_LIB:-}" ]; then
  echo "Error: picolibc lib directory not found: ${PICOLIBC_LIB:-<unset>}" >&2
  exit 1
fi

if [[ "$RISCV" == *riscv32-esp-elf* ]]; then
  LIBGCC_PATH="$("${RISCV}gcc" -march="$LIBGCC_MARCH" -mabi=ilp32 -fno-rtti -print-libgcc-file-name)"
else
  LIBGCC_PATH="$("${RISCV}gcc" -march="$LIBGCC_MARCH" -mabi=ilp32 -print-libgcc-file-name)"
fi
if [ ! -f "$LIBGCC_PATH" ]; then
  LIBGCC_PATH="$("${RISCV}gcc" -march="$MARCH" -mabi=ilp32 -print-libgcc-file-name)"
fi

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

MEM_KB="$(python3 -c 'import json,sys; print(max(64, int(json.load(open(sys.argv[1])).get("memory_kb", 256))))' "$APP_DIR/manifest.json" 2>/dev/null || echo 256)"
MEM_BYTES=$(( MEM_KB * 1024 ))

COMMON_FLAGS=(
  -march="$MARCH"
  -mabi=ilp32
  -Os
  -ffunction-sections
  -fdata-sections
  -mno-relax
  -ftls-model=local-exec
  -fno-tree-loop-distribute-patterns
  -I"$DESSEN_SDK"
  -I"$SCRIPT_DIR"
  -I"$APP_DIR"
  -isystem "$PICOLIBC_INC"
)

OBJS=()

"${RISCV}gcc" "${COMMON_FLAGS[@]}" -c "$SCRIPT_DIR/xslate_crt0.S" -o "$WORK_DIR/crt0.o"
OBJS+=("$WORK_DIR/crt0.o")

"${RISCV}g++" "${COMMON_FLAGS[@]}" -std=c++17 -nostdinc++ -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit \
  -isystem "$SCRIPT_DIR/dessen_cxx" -c "$SCRIPT_DIR/xslate_cxx_rt.cpp" -o "$WORK_DIR/cxx_rt.o"
OBJS+=("$WORK_DIR/cxx_rt.o")

shopt -s nullglob
CPP_SRCS=("$APP_DIR"/*.cpp)
C_SRCS=("$APP_DIR"/*.c)
shopt -u nullglob

if [ "${#CPP_SRCS[@]}" -eq 0 ] && [ "${#C_SRCS[@]}" -eq 0 ]; then
  echo "Error: no .c or .cpp sources in $APP_DIR" >&2
  exit 1
fi

for src in "${CPP_SRCS[@]}"; do
  obj="$WORK_DIR/$(basename "$src").o"
  "${RISCV}g++" "${COMMON_FLAGS[@]}" -std=c++17 -nostdinc++ -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit \
    -isystem "$SCRIPT_DIR/dessen_cxx" -c "$src" -o "$obj"
  OBJS+=("$obj")
done

for src in "${C_SRCS[@]}"; do
  obj="$WORK_DIR/$(basename "$src").o"
  "${RISCV}gcc" "${COMMON_FLAGS[@]}" -std=c11 -c "$src" -o "$obj"
  OBJS+=("$obj")
done

"${RISCV}gcc" -march="$MARCH" -mabi=ilp32 -nostdlib -mno-relax \
  -T "$SCRIPT_DIR/xslate_app.ld" \
  -Wl,--gc-sections \
  -Wl,--no-warn-rwx-segments \
  -Wl,--defsym=vfprintf=__i_vfprintf \
  -Wl,--defsym=vfscanf=__i_vfscanf \
  -Wl,--defsym=APP_MEM="$MEM_BYTES" \
  "${OBJS[@]}" \
  -Wl,--start-group "$PICOLIBC_LIB/libc.a" "$PICOLIBC_LIB/libm.a" "$LIBGCC_PATH" -Wl,--end-group \
  -o "$WORK_DIR/app.elf"

mkdir -p "$(dirname "$OUT_DVM")"
"${RISCV}objcopy" -O binary "$WORK_DIR/app.elf" "$OUT_DVM"
"${RISCV}size" "$WORK_DIR/app.elf"
echo "Built $OUT_DVM ($(stat -c%s "$OUT_DVM") bytes dvm, mem_size=${MEM_KB}KB)"

if [ -n "$OUT_XAPP" ]; then
  python3 -c '
import json, sys
m = json.load(open(sys.argv[1]))
m["entry"] = "app.dvm"
m["runtime"] = "dessen"
json.dump(m, open(sys.argv[2], "w"), indent=2)
' "$APP_DIR/manifest.json" "$WORK_DIR/manifest.json"
  cp "$OUT_DVM" "$WORK_DIR/app.dvm"
  if [ -f "$APP_DIR/icon32.bin" ]; then
    cp "$APP_DIR/icon32.bin" "$WORK_DIR/icon32.bin"
  fi
  touch -t 202601010000.00 "$WORK_DIR/manifest.json" "$WORK_DIR/app.dvm"
  [ -f "$WORK_DIR/icon32.bin" ] && touch -t 202601010000.00 "$WORK_DIR/icon32.bin"
  mkdir -p "$(dirname "$OUT_XAPP")"
  rm -f "$OUT_XAPP"
  OUT_ABS="$(realpath -m "$OUT_XAPP")"
  (cd "$WORK_DIR" && zip -q -X -r "$OUT_ABS" manifest.json app.dvm $([ -f icon32.bin ] && echo icon32.bin))
  echo "Built $OUT_XAPP ($(stat -c%s "$OUT_XAPP") bytes xapp)"
fi
