    .syntax unified
    .arm
    .cpu arm7tdmi
    .section .start, "ax", %progbits
    .global _start
_start:
    mov     r0, #0x04000000
    str     r0, [r0, #0x208]            @ interrupts off (bit 0 is clear)
    msr     cpsr_c, #0xD2               @ IRQ mode
    ldr     sp, =0x0380FE00
    msr     cpsr_c, #0xD3               @ supervisor mode
    ldr     sp, =0x0380FF00
    msr     cpsr_c, #0x1F               @ system mode, IRQ enabled
    ldr     sp, =0x0380FD00

    ldr     r0, =__bss_start
    ldr     r1, =__bss_end
    mov     r2, #0
1:  cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b

    bl      main
2:  b       2b
    .ltorg

    .text
    .global bios_divide
    .type bios_divide, %function
bios_divide:                            @ quotient + remainder * 65536
    swi     0x090000
    add     r0, r0, r1, lsl #16
    bx      lr
    .size bios_divide, .-bios_divide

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
    pop     {r4-r11, lr}
    bx      lr
    .size wait_vblank, .-wait_vblank
