OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(_start)
SECTIONS
{
    . = 0x02000000;
    .text : { *(.start) *(.text .text.* .glue_7 .glue_7t) }
    .rodata : ALIGN(4) { *(.rodata .rodata.*) }
    .data : ALIGN(4) { *(.data .data.*) . = ALIGN(4); }
    .bss (NOLOAD) : ALIGN(32) {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    }
    ASSERT(. < 0x02300000, "the ARM9 program reaches the shared block")
    /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note*) }
}
