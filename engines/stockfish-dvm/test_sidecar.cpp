// Standalone host harness to test Stockfish .dvm worker sidecars inside the real
// Extended-Dessen RV32IMC interpreter (dessen_vm.c with DVM_RVC=1).
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "dessen_vm.h"

namespace {
constexpr uint32_t kStdinCap = 4096;
constexpr uint32_t kStdoutCap = 8192;
constexpr int kWorkerExit = 1;
constexpr int kWorkerYield = 2;

struct Worker {
  dvm_t vm{};
  std::vector<uint8_t> mem;
  uint8_t stdinBuf[kStdinCap]{};
  uint32_t inH = 0, inT = 0, inC = 0;
  uint8_t stdoutBuf[kStdoutCap]{};
  uint32_t outH = 0, outT = 0, outC = 0;
  std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
  bool exited = false;
  bool faulted = false;
  int exitCode = 0;
  uint32_t peakSpDrop = 0;

  void send(const std::string& s) {
    for (char ch : s) {
      assert(inC < kStdinCap);
      stdinBuf[inH] = static_cast<uint8_t>(ch);
      inH = (inH + 1) % kStdinCap;
      inC++;
    }
  }
  std::string drain() {
    std::string s;
    s.reserve(outC);
    while (outC > 0) {
      s.push_back(static_cast<char>(stdoutBuf[outT]));
      outT = (outT + 1) % kStdoutCap;
      outC--;
    }
    return s;
  }
};

int workerEcall(dvm_t* vm, void* ctx) {
  auto* w = static_cast<Worker*>(ctx);
  uint32_t* a = &vm->x[10];
  switch (vm->x[17]) {
    case 0:
      w->exited = true;
      w->exitCode = static_cast<int>(a[0]);
      return kWorkerExit;
    case 1: {
      const uint32_t cap = a[1];
      auto* dst = static_cast<uint8_t*>(dvm_ptr(vm, a[0], cap));
      if (!dst) {
        a[0] = static_cast<uint32_t>(-1);
        return 0;
      }
      uint32_t n = std::min(cap, w->inC);
      for (uint32_t i = 0; i < n; ++i) {
        dst[i] = w->stdinBuf[w->inT];
        w->inT = (w->inT + 1) % kStdinCap;
      }
      w->inC -= n;
      a[0] = n;
      return 0;
    }
    case 2: {
      const uint32_t len = a[1];
      const auto* src = static_cast<const uint8_t*>(dvm_ptr(vm, a[0], len));
      if (!src) {
        a[0] = static_cast<uint32_t>(-1);
        return 0;
      }
      uint32_t n = std::min(len, kStdoutCap - w->outC);
      for (uint32_t i = 0; i < n; ++i) {
        w->stdoutBuf[w->outH] = src[i];
        w->outH = (w->outH + 1) % kStdoutCap;
      }
      w->outC += n;
      a[0] = n;
      return 0;
    }
    case 3: {
      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - w->t0).count();
      a[0] = static_cast<uint32_t>(ms);
      return 0;
    }
    case 4:
      return kWorkerYield;
    default:
      a[0] = static_cast<uint32_t>(-4);
      return 0;
  }
}

std::string runUntil(Worker& w, const std::string& needle, int maxSlices = 20000) {
  std::string acc;
  for (int i = 0; i < maxSlices; ++i) {
    int rc = dvm_run(&w.vm, 200000, workerEcall, &w);
    acc += w.drain();
    if (rc < 0) {
      fprintf(stderr, "VM FAULT rc=%d pc=0x%08x fault_addr=0x%08x icount=%llu\n",
              rc, w.vm.pc, w.vm.fault_addr, static_cast<unsigned long long>(w.vm.icount));
      fprintf(stderr, "Output so far:\n%s\n", acc.c_str());
      std::exit(2);
    }
    if (rc == kWorkerExit) {
      fprintf(stderr, "WORKER EXITED early waiting for '%s': exitCode=%d ra=0x%08x sp=0x%08x icount=%llu\n",
              needle.c_str(), w.exitCode, w.vm.x[1], w.vm.x[2], static_cast<unsigned long long>(w.vm.icount));
      fprintf(stderr, "Stack words:");
      for (uint32_t off = 0; off < 64; off += 4) {
        if (w.vm.x[2] + off + 4 <= w.mem.size()) {
          uint32_t val = 0;
          memcpy(&val, w.mem.data() + w.vm.x[2] + off, 4);
          fprintf(stderr, " %08x", val);
        }
      }
      fprintf(stderr, "\n");
      break;
    }
    if (acc.find(needle) != std::string::npos) return acc;
  }
  fprintf(stderr, "Timed out waiting for '%s' (pc=0x%08x icount=%llu inC=%u exited=%d exitCode=%d)\nOutput so far:\n%s\n",
          needle.c_str(), w.vm.pc, static_cast<unsigned long long>(w.vm.icount), w.inC, w.exited ? 1 : 0, w.exitCode,
          acc.c_str());
  std::exit(3);
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    fprintf(stderr, "Usage: %s <sidecar.dvm> [arena_kb]\n", argv[0]);
    return 1;
  }
  FILE* f = fopen(argv[1], "rb");
  if (!f) {
    perror("fopen");
    return 1;
  }
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint32_t arenaBytes = (argc >= 3) ? static_cast<uint32_t>(std::atoi(argv[2]) * 1024) : (2u * 1024u * 1024u);
  if (arenaBytes < static_cast<uint32_t>(sz) + 65536u) arenaBytes = static_cast<uint32_t>(sz) + 65536u;

  Worker w;
  w.mem.resize(arenaBytes, 0);
  assert(fread(w.mem.data(), 1, static_cast<size_t>(sz), f) == static_cast<size_t>(sz));
  fclose(f);

  int loadRc = dvm_load(&w.vm, w.mem.data(), static_cast<uint32_t>(sz), arenaBytes);
  if (loadRc != DVM_LOAD_OK) {
    fprintf(stderr, "dvm_load failed: %d\n", loadRc);
    return 1;
  }
  printf("Loaded %s (%ld bytes) into %u KB arena\n", argv[1], sz, arenaBytes / 1024u);

  // 1. uci -> uciok
  w.send("uci\n");
  std::string out = runUntil(w, "uciok");
  assert(out.find("id name") != std::string::npos);
  printf("[PASS] uci handshake\n");

  // 2. Hash=1, MultiPV=3, isready -> readyok
  w.send("setoption name Hash value 1\nsetoption name MultiPV value 3\nisready\n");
  runUntil(w, "readyok");
  printf("[PASS] setoption + isready\n");

  // 3. go depth 3 -> info depth 3 + bestmove
  w.send("position startpos\ngo depth 3\n");
  out = runUntil(w, "bestmove");
  assert(out.find("info depth 3") != std::string::npos);
  printf("[PASS] go depth 3:\n%s", out.c_str());

  // 4. Mid-search stop on go movetime 10000
  w.send("position startpos moves e2e4 e7e5\ngo movetime 10000\n");
  for (int i = 0; i < 40; ++i) {
    int rc = dvm_run(&w.vm, 200000, workerEcall, &w);
    if (rc < 0) {
      fprintf(stderr, "VM FAULT during movetime rc=%d pc=0x%08x\n", rc, w.vm.pc);
      return 2;
    }
    (void)w.drain();
  }
  w.send("stop\n");
  out = runUntil(w, "bestmove");
  printf("[PASS] mid-search stop:\n%s", out.c_str());

  // 5. quit -> clean exit
  w.send("quit\n");
  for (int i = 0; i < 500 && !w.exited; ++i) {
    int rc = dvm_run(&w.vm, 200000, workerEcall, &w);
    (void)w.drain();
    if (rc < 0) {
      fprintf(stderr, "VM FAULT during quit rc=%d pc=0x%08x\n", rc, w.vm.pc);
      return 2;
    }
  }
  assert(w.exited && w.exitCode == 0);
  printf("[PASS] clean quit (exit=%d, total icount=%llu)\n",
         w.exitCode, static_cast<unsigned long long>(w.vm.icount));
  return 0;
}
