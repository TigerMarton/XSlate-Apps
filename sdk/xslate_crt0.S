#include "dessen_abi.h"

    .section .header, "a"
    .word DSN_MAGIC
    .word __mem_size
    .word _start
#ifdef __riscv_compressed
    .word DSN_API_VERSION | DSN_IMAGE_RVC
#else
    .word DSN_API_VERSION
#endif

    .section .text._start, "ax"
    .globl _start
_start:
    /* Initialize RISC-V thread pointer for picolibc TLS (errno, etc.). */
    la tp, __tls_base

    /* Run C++ static constructors in .init_array. */
    la s0, __init_array_start
    la s1, __init_array_end
1:
    bgeu s0, s1, 2f
    lw t0, 0(s0)
    addi s0, s0, 4
    jalr ra, t0, 0
    j 1b
2:
    call main
    li a7, DSN_SYS_EXIT
    ecall
