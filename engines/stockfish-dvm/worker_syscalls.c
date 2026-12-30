// Newlib syscall stubs mapped to Extended-Dessen headless worker ECALL ABI:
//   0 = worker_exit(code)
//   1 = worker_read(buf, cap) -> i32
//   2 = worker_write(buf, len) -> i32
//   3 = worker_millis() -> u32
//   4 = worker_yield()
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>

extern char _end[];
extern char _stack_guard[];

static inline long w_call0(long n) {
  register long r7 __asm__("a7") = n;
  register long r0 __asm__("a0");
  __asm__ volatile("ecall" : "=r"(r0) : "r"(r7) : "memory");
  return r0;
}

static inline long w_call1(long n, long a0) {
  register long r7 __asm__("a7") = n;
  register long r0 __asm__("a0") = a0;
  __asm__ volatile("ecall" : "+r"(r0) : "r"(r7) : "memory");
  return r0;
}

static inline long w_call2(long n, long a0, long a1) {
  register long r7 __asm__("a7") = n;
  register long r0 __asm__("a0") = a0;
  register long r1 __asm__("a1") = a1;
  __asm__ volatile("ecall" : "+r"(r0) : "r"(r7), "r"(r1) : "memory");
  return r0;
}

// Small stdin lookahead ring so worker_poll_stop() can check for "stop"/"quit"
// mid-search without losing queued UCI commands.
#define RX_CAP 512
static uint8_t rx_buf[RX_CAP];
static size_t rx_head = 0;
static size_t rx_tail = 0;
static size_t rx_count = 0;
static int stop_requested = 0;

static void rx_fill_nonblock(void) {
  while (rx_count < RX_CAP) {
    uint8_t tmp[64];
    size_t want = RX_CAP - rx_count;
    if (want > sizeof(tmp)) want = sizeof(tmp);
    long n = w_call2(1, (long)tmp, (long)want);
    if (n <= 0) break;
    for (long i = 0; i < n; ++i) {
      rx_buf[rx_head] = tmp[i];
      rx_head = (rx_head + 1) % RX_CAP;
      rx_count++;
    }
  }
}

static int rx_contains_word(const char *word) {
  const size_t wlen = strlen(word);
  if (rx_count < wlen) return 0;
  for (size_t start = 0; start + wlen <= rx_count; ++start) {
    int match = 1;
    for (size_t j = 0; j < wlen; ++j) {
      if (rx_buf[(rx_tail + start + j) % RX_CAP] != (uint8_t)word[j]) {
        match = 0;
        break;
      }
    }
    if (match) {
      int before_ok = (start == 0);
      if (!before_ok) {
        uint8_t prev = rx_buf[(rx_tail + start - 1) % RX_CAP];
        before_ok = (prev == '\n' || prev == '\r' || prev == ' ');
      }
      int after_ok = (start + wlen == rx_count);
      if (!after_ok) {
        uint8_t next = rx_buf[(rx_tail + start + wlen) % RX_CAP];
        after_ok = (next == '\n' || next == '\r' || next == ' ');
      }
      if (before_ok && after_ok) return 1;
    }
  }
  return 0;
}

void worker_reset_stop(void) {
  stop_requested = 0;
}

int worker_poll_stop(void) {
  rx_fill_nonblock();
  if (rx_contains_word("stop") || rx_contains_word("quit")) {
    stop_requested = 1;
  }
  return stop_requested;
}

void _exit(int rc) {
  w_call1(0, rc);
  for (;;) {}
}

int _read(int fd, void *buf, size_t len) {
  if (fd != 0 || len == 0) return 0;
  uint8_t *out = (uint8_t *)buf;
  while (rx_count == 0) {
    rx_fill_nonblock();
    if (rx_count == 0) w_call0(4);  // worker_yield()
  }
  size_t n = len < rx_count ? len : rx_count;
  for (size_t i = 0; i < n; ++i) {
    out[i] = rx_buf[rx_tail];
    rx_tail = (rx_tail + 1) % RX_CAP;
    rx_count--;
  }
  return (int)n;
}

int _write(int fd, const void *buf, size_t len) {
  if ((fd != 1 && fd != 2) || len == 0) return (int)len;
  const uint8_t *src = (const uint8_t *)buf;
  size_t off = 0;
  while (off < len) {
    long n = w_call2(2, (long)(src + off), (long)(len - off));
    if (n < 0) {
      errno = EIO;
      return -1;
    }
    if (n == 0) {
      w_call0(4);  // worker_yield()
      continue;
    }
    off += (size_t)n;
  }
  return (int)len;
}

static char *heap_cur = 0;

void *_sbrk(ptrdiff_t incr) {
  if (!heap_cur) heap_cur = _end;
  char *prev = heap_cur;
  if (incr > 0 && (size_t)incr > (size_t)(_stack_guard - heap_cur)) {
    errno = ENOMEM;
    return (void *)-1;
  }
  if (incr < 0 && (size_t)(-incr) > (size_t)(heap_cur - _end)) {
    errno = ENOMEM;
    return (void *)-1;
  }
  heap_cur += incr;
  return prev;
}

int _gettimeofday(struct timeval *tv, void *tz) {
  (void)tz;
  if (tv) {
    uint32_t ms = (uint32_t)w_call0(3);
    tv->tv_sec = (time_t)(ms / 1000u);
    tv->tv_usec = (suseconds_t)((ms % 1000u) * 1000u);
  }
  return 0;
}

int _close(int fd) {
  (void)fd;
  return -1;
}

int _fstat(int fd, struct stat *st) {
  if (!st) return -1;
  memset(st, 0, sizeof(*st));
  if (fd == 0 || fd == 1 || fd == 2) {
    st->st_mode = S_IFCHR;
    return 0;
  }
  return -1;
}

int _isatty(int fd) { return (fd == 0 || fd == 1 || fd == 2) ? 1 : 0; }
off_t _lseek(int fd, off_t pos, int whence) { (void)fd; (void)pos; (void)whence; return -1; }
int _kill(int pid, int sig) { (void)pid; (void)sig; errno = EINVAL; return -1; }
int _getpid(void) { return 1; }
int _open(const char *path, int flags, ...) { (void)path; (void)flags; errno = ENOENT; return -1; }
int _unlink(const char *path) { (void)path; errno = ENOENT; return -1; }
int _rename(const char *a, const char *b) { (void)a; (void)b; errno = ENOENT; return -1; }
int _stat(const char *path, struct stat *st) { (void)path; (void)st; errno = ENOENT; return -1; }
int _link(const char *a, const char *b) { (void)a; (void)b; errno = EMLINK; return -1; }
int _fork(void) { errno = EAGAIN; return -1; }
int _execve(const char *a, char *const b[], char *const c[]) { (void)a; (void)b; (void)c; errno = ENOMEM; return -1; }
int _wait(int *s) { (void)s; errno = ECHILD; return -1; }
void __cxa_pure_virtual(void) { _exit(99); }
void __dso_handle_stub(void) {}
void *__dso_handle = (void *)&__dso_handle_stub;

// Single-threaded newlib reentrancy hook (ESP32 toolchain builds newlib with __DYNAMIC_REENT__).
#include <reent.h>
struct _reent *__getreent(void) { return _GLOBAL_REENT; }

// Single-threaded 64-bit / generic atomic helpers (worker VM executes strictly one thread).
uint64_t __atomic_load_8(const volatile void *ptr, int memorder) {
  (void)memorder;
  return *(const volatile uint64_t *)ptr;
}
void __atomic_store_8(volatile void *ptr, uint64_t val, int memorder) {
  (void)memorder;
  *(volatile uint64_t *)ptr = val;
}
uint64_t __atomic_fetch_add_8(volatile void *ptr, uint64_t val, int memorder) {
  (void)memorder;
  volatile uint64_t *p = (volatile uint64_t *)ptr;
  uint64_t old = *p;
  *p = old + val;
  return old;
}
uint64_t __atomic_exchange_8(volatile void *ptr, uint64_t val, int memorder) {
  (void)memorder;
  volatile uint64_t *p = (volatile uint64_t *)ptr;
  uint64_t old = *p;
  *p = val;
  return old;
}
uint32_t __atomic_load_4(const volatile void *ptr, int memorder) {
  (void)memorder;
  return *(const volatile uint32_t *)ptr;
}
void __atomic_store_4(volatile void *ptr, uint32_t val, int memorder) {
  (void)memorder;
  *(volatile uint32_t *)ptr = val;
}
uint32_t __atomic_fetch_add_4(volatile void *ptr, uint32_t val, int memorder) {
  (void)memorder;
  volatile uint32_t *p = (volatile uint32_t *)ptr;
  uint32_t old = *p;
  *p = old + val;
  return old;
}
uint8_t __atomic_load_1(const volatile void *ptr, int memorder) {
  (void)memorder;
  return *(const volatile uint8_t *)ptr;
}
void __atomic_store_1(volatile void *ptr, uint8_t val, int memorder) {
  (void)memorder;
  *(volatile uint8_t *)ptr = val;
}

// Single-threaded pthread no-op stubs (ESP32 libgcc/libstdc++ uses gthr-default).
int pthread_once(int *once_control, void (*init_routine)(void)) {
  if (once_control && *once_control == 0) {
    *once_control = 1;
    if (init_routine) init_routine();
  }
  return 0;
}
int pthread_mutex_init(void *m, const void *a) { (void)m; (void)a; return 0; }
int pthread_mutex_destroy(void *m) { (void)m; return 0; }
int pthread_mutex_lock(void *m) { (void)m; return 0; }
int pthread_mutex_trylock(void *m) { (void)m; return 0; }
int pthread_mutex_unlock(void *m) { (void)m; return 0; }
#include <time.h>

int clock_gettime(clockid_t clk_id, struct timespec *tp) {
  (void)clk_id;
  if (tp) {
    uint32_t ms = (uint32_t)w_call0(3);
    tp->tv_sec = (time_t)(ms / 1000u);
    tp->tv_nsec = (long)((ms % 1000u) * 1000000u);
  }
  return 0;
}
int pthread_cond_init(void *c, const void *a) { (void)c; (void)a; return 0; }
int pthread_mutexattr_init(void *a) { (void)a; return 0; }
int pthread_mutexattr_settype(void *a, int t) { (void)a; (void)t; return 0; }
int pthread_mutexattr_destroy(void *a) { (void)a; return 0; }
int pthread_cond_wait(void *c, void *m) { (void)c; (void)m; return 0; }
int pthread_cond_signal(void *c) { (void)c; return 0; }
int pthread_cond_broadcast(void *c) { (void)c; return 0; }
int pthread_key_create(void *k, void (*d)(void *)) { (void)k; (void)d; return 0; }
int pthread_key_delete(int k) { (void)k; return 0; }
void *pthread_getspecific(int k) { (void)k; return 0; }
int pthread_setspecific(int k, const void *v) { (void)k; (void)v; return 0; }
void _abort(void) { _exit(134); }
__attribute__((noreturn)) void abort(void) { _exit(134); for (;;) {} }
