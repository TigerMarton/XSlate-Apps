/* Linker script for XSlate C++17 apps running on Extended-Dessen (RV32IMC).
 * Flat memory image from address 0:
 *   .header -> .text -> .rodata -> .init_array -> .data -> .tdata -> .tbss -> .bss
 *   -> heap [__heap_start .. __heap_end) -> stack [__heap_end .. __mem_size).
 * dvm_load zeroes everything past the image file up to __mem_size, so .tbss and
 * .bss start zero-initialized. */
MEMORY { ram (rwx) : ORIGIN = 0, LENGTH = DEFINED(APP_MEM) ? APP_MEM : 512K }
ENTRY(_start)
SECTIONS {
  .text : {
    KEEP(*(.header))
    *(.text._start)
    *(.text .text.*)
  } > ram

  .rodata : {
    *(.rodata .rodata.* .srodata .srodata.*)
  } > ram

  .init_array : {
    . = ALIGN(4);
    __init_array_start = .;
    KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
    KEEP(*(.init_array))
    __init_array_end = .;
  } > ram

  .data : {
    . = ALIGN(4);
    *(.data .data.* .sdata .sdata.*)
  } > ram

  .tdata : {
    . = ALIGN(4);
    __tls_base = .;
    *(.tdata .tdata.*)
    __tdata_end = .;
  } > ram

  .tbss (NOLOAD) : {
    . = ALIGN(4);
    *(.tbss .tbss.* .tcommon)
    __tbss_end = .;
  } > ram

  .bss (NOLOAD) : {
    . = ALIGN(4);
    *(.bss .bss.* .sbss .sbss.* COMMON)
    . = ALIGN(16);
  } > ram

  __mem_size = LENGTH(ram);
  __app_stack = DEFINED(APP_STACK) ? APP_STACK : 32K;
  __heap_start = .;
  __heap_end = __mem_size - __app_stack;
  ASSERT(__heap_start <= __heap_end, "app exceeds APP_MEM - APP_STACK")

  /DISCARD/ : {
    *(.eh_frame)
    *(.comment)
    *(.riscv.attributes)
    *(.note.*)
  }
}
