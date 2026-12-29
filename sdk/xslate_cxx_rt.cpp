#include <cstddef>
#include <cstdlib>
#include <new>

extern "C" {
#include "dessen.h"

void* __dso_handle = 0;
int __cxa_atexit(void (*)(void*), void*, void*) { return 0; }
void __cxa_pure_virtual() {
  dsn_exit(DSN_EXIT_PANIC);
  for (;;) {}
}
}  // extern "C"

static void* allocOrExit(std::size_t n) {
  if (n == 0) n = 1;
  void* p = std::malloc(n);
  if (!p) {
    dsn_exit(DSN_EXIT_PANIC);
    for (;;) {}
  }
  return p;
}

void* operator new(std::size_t n) { return allocOrExit(n); }
void* operator new[](std::size_t n) { return allocOrExit(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return std::malloc(n ? n : 1); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return std::malloc(n ? n : 1); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }
