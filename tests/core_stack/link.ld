/* The RP2040 layout that matters to core_stack.c, on QEMU's mps2-an385:
   a heap region ending at __StackLimit, then the two 4 KB stack banks. */
MEMORY
{
    FLASH (rx)  : ORIGIN = 0x00000000, LENGTH = 256K
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 192K
}
ENTRY(reset)
SECTIONS
{
    .text : { KEEP(*(.vectors)) *(.text*) *(.rodata*) . = ALIGN(4); } > FLASH
    .ARM.exidx : { *(.ARM.exidx*) } > FLASH
    __data_load = LOADADDR(.data);
    .data : { __data_start = .; *(.data*) . = ALIGN(4); __data_end = .; } > RAM AT > FLASH
    .bss : { __bss_start__ = .; *(.bss*) *(COMMON) . = ALIGN(4); __bss_end__ = .; } > RAM
    end = .;
    __StackLimit     = 0x20020000;          /* = __HeapLimit: end of the heap region */
    __StackOneBottom = 0x20020000;          /* "SCRATCH_X": core 1 */
    __StackOneTop    = 0x20021000;
    __StackBottom    = 0x20021000;          /* "SCRATCH_Y": core 0 */
    __StackTop       = 0x20022000;
}
