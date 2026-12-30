  .section .text.entry, "ax", @progbits
  .globl _start
  .type _start, @function
_start:
  .option push
  .option norelax
  la gp, __global_pointer$
  .option pop
  la sp, _stack_top

  /* Zero .bss */
  la t0, __bss_start
  la t1, __bss_end
1:
  bgeu t0, t1, 2f
  sw zero, 0(t0)
  addi t0, t0, 4
  j 1b
2:

  /* Run .preinit_array */
  la s0, __preinit_array_start
  la s1, __preinit_array_end
3:
  bgeu s0, s1, 4f
  lw t0, 0(s0)
  jalr ra, t0, 0
  addi s0, s0, 4
  j 3b
4:

  /* Run .init_array (C++ global constructors) */
  la s0, __init_array_start
  la s1, __init_array_end
5:
  bgeu s0, s1, 6f
  lw t0, 0(s0)
  jalr ra, t0, 0
  addi s0, s0, 4
  j 5b
6:

  /* Call main(1, argv) so UCI::loop reads stdin instead of exiting immediately */
  li a0, 1
  la a1, _default_argv
  call main

  /* Exit cleanly via worker_exit(a0) */
  li a7, 0
  ecall
7:
  j 7b

  .section .rodata
  .align 4
_prog_name:
  .asciz "stockfish"
  .align 4
_default_argv:
  .word _prog_name
  .word 0
