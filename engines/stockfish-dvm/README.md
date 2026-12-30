# Stockfish Dessen Worker Sidecars (`engines/stockfish-dvm`)

Optional, standalone **GPL-3.0** chess engine sidecars compiled to Extended-Dessen
(`RV32IMC`, `DSN1` header) headless worker images for **Chess Study** (`chess-study`).

## License Boundary
- This directory and all built `.dvm` sidecars are licensed under **GNU GPL v3.0**
  (see `LICENSE`), matching upstream Stockfish.
- Neither XSlate firmware nor `games/chess-study/app.dvm` links against Stockfish.
  Users download sidecars optionally from inside the app over verified TLS + SHA-256.

## Build & Measured Sizing
Requires `riscv32-esp-elf-gcc` / `riscv32-esp-elf-g++` (PlatformIO's
`toolchain-riscv32-esp` ships `rv32imc_zicsr_zifencei/ilp32/no-rtti/libstdc++.a`).

```bash
./build_sf11.sh   # builds dist/sf11-classic.dvm (3,072 KB arena)
```

| Sidecar | Upstream Tag | Image Size | Static `.bss` | Runtime Arena | Status |
| --- | --- | --- | --- | --- | --- |
| `sf11-classic.dvm` | `sf_11` (classical HCE, no NNUE) | ~450 KB | ~1.11 MB (`RookTable` 800 KB) | **3,072 KB** (`Hash=1 MB`) | **Verified** in `dessen_vm` (`DVM_RVC=1`) |
| `sf19-lite.dvm` | `sf_19` / `stockfish.js` `v19.0.2` | ~1.76 MB (custom small net) | ~1.11 MB | **~4.3–4.6 MB** (over 4 MB cap) | **Deferred** (upstream `sf_19` dropped dual-net `EvalFileDefaultNameSmall`; custom `lite` wasm alone is 1,845,971 B, leaving insufficient headroom for `.bss` + `Thread` + `Hash=1` inside 4,096 KB) |

### Embedded Patches Applied to `sf_11` (in `.cache/sf11-src` only)
- Single-threaded synchronous `ThreadPool` and `TT::clear()` via `st_shim/{thread,mutex,condition_variable}`.
- Default `Hash=1 MB` (max 4 MB), `Threads=1`, Syzygy tablebases stubbed (`tbprobe_stub.cpp`).
- Compact per-thread tables: `Pawns::Table` 2,048 entries, `Material::Table` 1,024 entries, `ContinuationHistory` width 1.
- Precomputed 32-bit magic constants (`sf11_magics32.h`) — startup dropped from `175M` → `~29.8M` instructions.
- Skipped `Bitbases::init()` (which temporarily allocates 3.75 MB at boot) and omitted `KPK` specialized endgame registration so search evaluates KPK normally.
- Non-blocking `worker_poll_stop()` called from `MainThread::check_time()` for mid-search `stop`/`quit`.
