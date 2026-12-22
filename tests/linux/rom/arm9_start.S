    .syntax unified
    .arm
    .cpu arm946e-s
    .section .start, "ax", %progbits
    .global _start
_start:
    mov     r0, #0x04000000
    str     r0, [r0, #0x208]            @ interrupts off (bit 0 is clear)

    ldr     r1, =0x027E000A             @ DTCM, 16 KB at 0x027E0000
    mcr     p15, 0, r1, c9, c1, 0
    mov     r1, #0x20                   @ ITCM, mirrored up to 32 MB
    mcr     p15, 0, r1, c9, c1, 1
    mrc     p15, 0, r1, c1, c0, 0
    orr     r1, r1, #0x50000            @ both on
    orr     r1, r1, #0x2000             @ exception vectors in the BIOS
    mcr     p15, 0, r1, c1, c0, 0

    msr     cpsr_c, #0xD2               @ IRQ mode
    ldr     sp, =0x027E3E00
    msr     cpsr_c, #0xD3               @ supervisor mode
    ldr     sp, =0x027E3F00
    msr     cpsr_c, #0x1F               @ system mode, IRQ enabled
    ldr     sp, =0x027E3D00

    ldr     r0, =__bss_start
    ldr     r1, =__bss_end
    mov     r2, #0
1:  cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b

    bl      main
2:  b       2b
    .ltorg

@ void block_copy(uint32_t *to, const uint32_t *from): 15 words, by load and
@ store multiple in all four addressing modes.
    .text
    .global block_copy
    .type block_copy, %function
block_copy:
    push    {r4-r11, lr}
    ldmia   r1!, {r2-r5}
    stmia   r0!, {r2-r5}
    ldmia   r1, {r6-r9, r12, lr}
    add     r1, r1, #24
    add     r0, r0, #24
    stmdb   r0, {r6-r9, r12, lr}
    sub     r1, r1, #4
    ldmib   r1, {r2, r4, r10}
    add     r1, r1, #20
    ldmda   r1, {r3, r11}
    sub     r0, r0, #4
    stmib   r0, {r2, r4, r10}
    add     r0, r0, #20
    stmda   r0, {r3, r11}
    pop     {r4-r11, pc}
    .size block_copy, .-block_copy

@ void dsp(uint32_t results[8], uint32_t a, uint32_t b): ARMv5TE arithmetic
    .global dsp
    .type dsp, %function
dsp:
    push    {r4-r9}
    msr     cpsr_f, #0
    clz     r3, r1
    qadd    r4, r1, r2
    mrs     r9, cpsr                    @ bit 27: the sum was saturated
    qdadd   r5, r2, r1
    smulbt  r6, r1, r2
    smlawb  r7, r1, r2, r6
    smultb  r8, r2, r1
    qsub    r12, r2, r1
    and     r9, r9, #0x08000000
    stmia   r0!, {r3-r8}
    stmia   r0, {r9, r12}
    msr     cpsr_f, #0
    pop     {r4-r9}
    bx      lr
    .size dsp, .-dsp

@ void code_written(void): drain the write buffer, drop the instruction cache
    .global code_written
    .type code_written, %function
code_written:
    mov     r0, #0
    mcr     p15, 0, r0, c7, c10, 4
    mcr     p15, 0, r0, c7, c5, 0
    bx      lr
    .size code_written, .-code_written

    .global bios_divide
    .type bios_divide, %function
bios_divide:                            @ quotient + remainder * 65536
    swi     0x090000
    add     r0, r0, r1, lsl #16
    bx      lr
    .size bios_divide, .-bios_divide

    .global bios_square_root
    .type bios_square_root, %function
bios_square_root:
    swi     0x0D0000
    bx      lr
    .size bios_square_root, .-bios_square_root

    .global bios_crc16
    .type bios_crc16, %function
bios_crc16:
    swi     0x0E0000
    bx      lr
    .size bios_crc16, .-bios_crc16

    .global wait_vblank
    .type wait_vblank, %function
wait_vblank:
    push    {r4-r11, lr}
    swi     0x050000
    pop     {r4-r11, pc}
    .size wait_vblank, .-wait_vblank
