#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TOOLCHAIN="${RISCV_BIN:-/home/david/.platformio/packages/toolchain-riscv32-esp/bin}"
CC="$TOOLCHAIN/riscv32-esp-elf-gcc"
CXX="$TOOLCHAIN/riscv32-esp-elf-g++"
OBJCOPY="$TOOLCHAIN/riscv32-esp-elf-objcopy"
SIZE="$TOOLCHAIN/riscv32-esp-elf-size"
LIB_BASE="/home/david/.platformio/packages/toolchain-riscv32-esp/riscv32-esp-elf/lib/rv32imc_zicsr_zifencei/ilp32/no-rtti"
LIBGCC="$("$CXX" -march=rv32imc_zicsr_zifencei -mabi=ilp32 -fno-rtti -print-libgcc-file-name)"

SF11_CLONE="$SCRIPT_DIR/.cache/sf11"
SRC_WORK="$SCRIPT_DIR/.cache/sf11-src"
BUILD_DIR="$SCRIPT_DIR/.cache/sf11-build"
OUT_DVM="$SCRIPT_DIR/dist/sf11-classic.dvm"
WORKER_MEM_BYTES="${WORKER_MEM_BYTES:-3145728}"

if [ ! -d "$SF11_CLONE/src" ]; then
  mkdir -p "$SCRIPT_DIR/.cache"
  git clone --depth 1 --branch sf_11 https://github.com/official-stockfish/Stockfish.git "$SF11_CLONE"
fi

[ -f "$SCRIPT_DIR/LICENSE" ] || cp "$SF11_CLONE/Copying.txt" "$SCRIPT_DIR/LICENSE"

rm -rf "$SRC_WORK" "$BUILD_DIR"
cp -r "$SF11_CLONE/src" "$SRC_WORK"
mkdir -p "$BUILD_DIR" "$SCRIPT_DIR/dist"

# Minimal single-threaded + embedded-arena patches applied to the build copy.
python3 - "$SRC_WORK" <<'EOF'
import sys
from pathlib import Path
src = Path(sys.argv[1])

# 1. Default Hash=1 MB (not 16 MB), max 4 MB, max Threads=1.
opt = (src / "ucioption.cpp").read_text()
opt = opt.replace('o["Hash"]                  << Option(16, 1, MaxHashMB, on_hash_size);',
                  'o["Hash"]                  << Option(1, 1, 4, on_hash_size);')
opt = opt.replace('o["Threads"]               << Option(1, 1, 512, on_threads);',
                  'o["Threads"]               << Option(1, 1, 1, on_threads);')
(src / "ucioption.cpp").write_text(opt)

# 2. Single-threaded synchronous ThreadPool & Thread.
th = 'extern "C" void worker_reset_stop(void);\n' + (src / "thread.cpp").read_text()
th = th.replace(
    'Thread::Thread(size_t n) : idx(n), stdThread(&Thread::idle_loop, this) {\n\n  wait_for_search_finished();\n}',
    'Thread::Thread(size_t n) : idx(n) { searching = false; }'
)
th = th.replace(
    '  assert(!searching);\n\n  exit = true;\n  start_searching();\n  stdThread.join();',
    '  exit = true;'
)
th = th.replace(
    '  main()->start_searching();',
    '  worker_reset_stop();\n  main()->search();'
)
(src / "thread.cpp").write_text(th)

# 3. Single-threaded TT::clear() (no std::thread spawn).
tt = (src / "tt.cpp").read_text()
old_clear = '''void TranspositionTable::clear() {

  std::vector<std::thread> threads;

  for (size_t idx = 0; idx < Options["Threads"]; ++idx)
  {
      threads.emplace_back([this, idx]() {

          // Thread binding gives faster search on systems with a first-touch policy
          if (Options["Threads"] > 8)
              WinProcGroup::bindThisThread(idx);

          // Each thread will zero its part of the hash table
          const size_t stride = clusterCount / Options["Threads"],
                       start  = stride * idx,
                       len    = idx != Options["Threads"] - 1 ?
                                stride : clusterCount - start;

          std::memset(&table[start], 0, len * sizeof(Cluster));
      });
  }

  for (std::thread& th: threads)
      th.join();
}'''
new_clear = '''void TranspositionTable::clear() {
  if (table && clusterCount)
      std::memset(table, 0, clusterCount * sizeof(Cluster));
}'''
assert old_clear in tt, "TT::clear() pattern not found"
(src / "tt.cpp").write_text(tt.replace(old_clear, new_clear))

# 4. Non-blocking mid-search stop/quit check inside MainThread::check_time().
sc = 'extern "C" int worker_poll_stop(void);\n' + (src / "search.cpp").read_text()
old_ct = '  // When using nodes, ensure checking rate is not lower than 0.1% of nodes\n  callsCnt = Limits.nodes ? std::min(1024, int(Limits.nodes / 1024)) : 1024;'
new_ct = '''  callsCnt = Limits.nodes ? std::min(1024, int(Limits.nodes / 1024)) : 256;
  if (worker_poll_stop()) Threads.stop = true;'''
assert old_ct in sc, "check_time pattern not found"
sc = sc.replace(old_ct, new_ct)
assert sc.count('[to_sq(move)];') == 3, f"expected 3 contHist [to_sq(move)] lines, found {sc.count('[to_sq(move)];')}"
sc = sc.replace('[to_sq(move)];', '[0];')
(src / "search.cpp").write_text(sc)

# 5. Force stdout unbuffered for responsive UCI lines over worker_write.
mc = (src / "main.cpp").read_text()
mc = mc.replace('int main(int argc, char* argv[]) {',
                'int main(int argc, char* argv[]) {\n  setvbuf(stdout, nullptr, _IONBF, 0);')
(src / "main.cpp").write_text(mc)

# 6. Disable debug log file writing inside misc.cpp (no filesystem in worker).
mi = (src / "misc.cpp").read_text()
mi = mi.replace('void start_logger(const std::string& fname) {',
                'void start_logger(const std::string&) { return; }\nstatic void unused_start_logger(const std::string& fname) {')
(src / "misc.cpp").write_text(mi)

# 7. Shrink per-thread tables to fit comfortably inside the 3 MB worker arena.
pw = (src / "pawns.h").read_text()
assert 'typedef HashTable<Entry, 131072> Table;' in pw
(src / "pawns.h").write_text(pw.replace('typedef HashTable<Entry, 131072> Table;',
                                        'typedef HashTable<Entry, 2048> Table;'))

mt = (src / "material.h").read_text()
assert 'typedef HashTable<Entry, 8192> Table;' in mt
(src / "material.h").write_text(mt.replace('typedef HashTable<Entry, 8192> Table;',
                                           'typedef HashTable<Entry, 1024> Table;'))

mp = (src / "movepick.h").read_text()
assert 'typedef Stats<PieceToHistory, NOT_USED, PIECE_NB, SQUARE_NB> ContinuationHistory;' in mp
(src / "movepick.h").write_text(mp.replace(
    'typedef Stats<PieceToHistory, NOT_USED, PIECE_NB, SQUARE_NB> ContinuationHistory;',
    'typedef Stats<PieceToHistory, NOT_USED, PIECE_NB, 1> ContinuationHistory;'))

# 8. Use precomputed 32-bit magics so Bitboards::init() skips brute-force RNG trials at boot.
bb = (src / "bitboard.cpp").read_text()
bb = bb.replace('namespace {', '#include "sf11_magics32.h"\nnamespace {', 1)
old_im = '  void init_magics(Bitboard table[], Magic magics[], Direction directions[]);'
new_im = '  void init_magics(Bitboard table[], Magic magics[], Direction directions[], const Bitboard precomp[64]);'
assert old_im in bb
bb = bb.replace(old_im, new_im)
bb = bb.replace('init_magics(RookTable, RookMagics, RookDirections);',
                'init_magics(RookTable, RookMagics, RookDirections, kPrecompRookMagics);')
bb = bb.replace('init_magics(BishopTable, BishopMagics, BishopDirections);',
                'init_magics(BishopTable, BishopMagics, BishopDirections, kPrecompBishopMagics);')
bb = bb.replace('void init_magics(Bitboard table[], Magic magics[], Direction directions[]) {',
                'void init_magics(Bitboard table[], Magic magics[], Direction directions[], const Bitboard precomp[64]) {')
old_loop = '''        PRNG rng(seeds[Is64Bit][rank_of(s)]);

        // Find a magic for square 's' picking up an (almost) random number
        // until we find the one that passes the verification test.
        for (int i = 0; i < size; )
        {
            for (m.magic = 0; popcount((m.magic * m.mask) >> 56) < 6; )
                m.magic = rng.sparse_rand<Bitboard>();

            // A good magic must map every possible occupancy to an index that
            // looks up the correct sliding attack in the attacks[s] database.
            // Note that we build up the database for square 's' as a side
            // effect of verifying the magic. Keep track of the attempt count
            // and save it in epoch[], little speed-up trick to avoid resetting
            // m.attacks[] after every failed attempt.
            for (++cnt, i = 0; i < size; ++i)
            {
                unsigned idx = m.index(occupancy[i]);

                if (epoch[idx] < cnt)
                {
                    epoch[idx] = cnt;
                    m.attacks[idx] = reference[i];
                }
                else if (m.attacks[idx] != reference[i])
                    break;
            }
        }'''
new_loop = '''        m.magic = precomp[s];
        for (int i = 0; i < size; ++i)
            m.attacks[m.index(occupancy[i])] = reference[i];'''
assert old_loop in bb, "init_magics loop not found"
bb = bb.replace(old_loop, new_loop)
(src / "bitboard.cpp").write_text(bb)

# 9. Skip the KPK bitbase generator (temporarily allocates a 3.75 MB solver array
#    at boot to fill a 24 KB table) and fall back to normal search/eval for KPK/KRPKR.
(src / "bitbase.cpp").write_text('''#include "bitboard.h"
#include "types.h"
namespace Bitbases {
  void init() {}
  bool probe(Square, Square, Square, Color) { return true; }
}
''')
eg = (src / "endgame.cpp").read_text()
old_kpk = '  if (!Bitbases::probe(wksq, psq, bksq, us))\n      return VALUE_DRAW;'
assert old_kpk in eg
eg = eg.replace(old_kpk, '  return pos.side_to_move() == strongSide ? evaluate(pos) : -evaluate(pos);', 1)
# Actually simpler: don't register KPK in Material::probe / Endgames if bitbase absent.
eg = (src / "endgame.cpp").read_text()
eg = eg.replace('  add<KPK>("KPK");', '  /* KPK bitbase omitted for embedded arena; evaluated by search */')
(src / "endgame.cpp").write_text(eg)
EOF

COMMON_FLAGS=(
  -march=rv32imc_zicsr_zifencei
  -mabi=ilp32
  -Os
  -ffunction-sections
  -fdata-sections
  -mno-relax
  -DNDEBUG
  -DNO_PREFETCH
  -D__STDC_LIMIT_MACROS
  -I"$SCRIPT_DIR/st_shim"
  -I"$SCRIPT_DIR"
  -I"$SRC_WORK"
)

OBJS=()
"$CC" "${COMMON_FLAGS[@]}" -c "$SCRIPT_DIR/worker_crt0.S" -o "$BUILD_DIR/crt0.o"
OBJS+=("$BUILD_DIR/crt0.o")

"$CC" "${COMMON_FLAGS[@]}" -std=c11 -c "$SCRIPT_DIR/worker_syscalls.c" -o "$BUILD_DIR/syscalls.o"
OBJS+=("$BUILD_DIR/syscalls.o")

"$CXX" "${COMMON_FLAGS[@]}" -std=c++11 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit \
  -c "$SCRIPT_DIR/tbprobe_stub.cpp" -o "$BUILD_DIR/tbprobe_stub.o"
OBJS+=("$BUILD_DIR/tbprobe_stub.o")

for src in "$SRC_WORK"/*.cpp; do
  base="$(basename "$src" .cpp)"
  obj="$BUILD_DIR/$base.o"
  "$CXX" "${COMMON_FLAGS[@]}" -std=c++11 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit \
    -c "$src" -o "$obj"
  OBJS+=("$obj")
done

"$CXX" -march=rv32imc_zicsr_zifencei -mabi=ilp32 -nostdlib -mno-relax \
  -T "$SCRIPT_DIR/worker.ld" \
  -Wl,--defsym=WORKER_MEM_BYTES="$WORKER_MEM_BYTES" \
  -Wl,--gc-sections \
  -Wl,--no-warn-rwx-segments \
  "${OBJS[@]}" \
  -Wl,--start-group "$LIB_BASE/libstdc++.a" "$LIB_BASE/libc.a" "$LIB_BASE/libm.a" "$LIBGCC" -Wl,--end-group \
  -o "$BUILD_DIR/sf11.elf"

"$OBJCOPY" -O binary "$BUILD_DIR/sf11.elf" "$OUT_DVM"
"$SIZE" "$BUILD_DIR/sf11.elf"
echo "Built $OUT_DVM ($(stat -c%s "$OUT_DVM") bytes, arena=${WORKER_MEM_BYTES} bytes)"
