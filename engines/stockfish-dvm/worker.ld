ENTRY(_start)

MEMORY {
  RAM (rwx) : ORIGIN = 0x00000000, LENGTH = WORKER_MEM_BYTES
}

SECTIONS {
  . = 0x00000000;

  /* 16-byte DSN1 header consumed by dvm_load() */
  .dsn_header : {
    LONG(0x314e5344)       /* DSN_MAGIC = "DSN1" */
    LONG(WORKER_MEM_BYTES) /* total arena bytes */
    LONG(_start)           /* entry PC */
    LONG(0x80000001)       /* DSN_API_VERSION (1) | DSN_IMAGE_RVC (0x80000000) */
  } > RAM

  .text : ALIGN(4) {
    KEEP(*(.text.entry))
    *(.text .text.* .gnu.linkonce.t.*)
  } > RAM

  .rodata : ALIGN(4) {
    *(.rodata .rodata.* .gnu.linkonce.r.*)
    *(.srodata .srodata.*)
  } > RAM

  .preinit_array : ALIGN(4) {
    PROVIDE_HIDDEN(__preinit_array_start = .);
    KEEP(*(.preinit_array))
    PROVIDE_HIDDEN(__preinit_array_end = .);
  } > RAM

  .init_array : ALIGN(4) {
    PROVIDE_HIDDEN(__init_array_start = .);
    KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
    KEEP(*(.init_array))
    PROVIDE_HIDDEN(__init_array_end = .);
  } > RAM

  .fini_array : ALIGN(4) {
    PROVIDE_HIDDEN(__fini_array_start = .);
    KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*)))
    KEEP(*(.fini_array))
    PROVIDE_HIDDEN(__fini_array_end = .);
  } > RAM

  .data : ALIGN(4) {
    __global_pointer$ = . + 0x800;
    *(.data .data.* .gnu.linkonce.d.*)
    *(.sdata .sdata.*)
  } > RAM

  .bss (NOLOAD) : ALIGN(8) {
    __bss_start = .;
    *(.sbss .sbss.*)
    *(.bss .bss.* .gnu.linkonce.b.*)
    *(COMMON)
    . = ALIGN(8);
    __bss_end = .;
  } > RAM

  . = ALIGN(16);
  _end = .;
  PROVIDE(end = _end);

  _stack_top = WORKER_MEM_BYTES;
  _stack_guard = WORKER_MEM_BYTES - 65536;

  /DISCARD/ : {
    *(.eh_frame*)
    *(.ARM.exidx*)
    *(.comment)
    *(.note*)
  }
}
