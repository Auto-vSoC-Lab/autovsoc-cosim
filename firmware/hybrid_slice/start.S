/* Bare-metal AArch64 boot trampoline for APP SRAM alias at 0x0.
 * QEMU resets the APP CPUs at 0x0, which aliases the first 512 KiB of
 * APP SRAM (loaded at 0x01000000). Jump to the linked address and set up
 * per-CPU stacks. */
.section .boot, "ax"
.global _boot
_boot:
    ldr x2, =_start_real
    br x2
    .ltorg

.section .text.boot, "ax"
.global _start_real
_start_real:
    mrs x0, CurrentEL
    lsr x0, x0, #2
    cmp x0, #3
    b.ne el1_entry
    /* Drop from EL3 to non-secure EL1 (standard bare-metal setup). */
    mrs x1, scr_el3
    movz x2, #0x401
    orr x1, x1, x2
    msr scr_el3, x1
    mov x1, #(1 << 31)
    msr hcr_el2, x1
    mov x1, #0x3c5
    msr spsr_el3, x1
    adr x1, el1_entry
    msr elr_el3, x1
    isb
    eret

el1_entry:
    mrs x0, mpidr_el1
    and x0, x0, #0xff
    movz x1, #0x010f, lsl #16
    movz x3, #0x010e, lsl #16
    cmp x0, #0
    csel x1, x1, x3, eq
    mov sp, x1
    /* clear BSS (only CPU0 does it before other CPUs may run) */
    cmp x0, #0
    b.ne 2f
    adrp x4, __bss_start
    add x4, x4, :lo12:__bss_start
    adrp x5, __bss_end
    add x5, x5, :lo12:__bss_end
1:
    cmp x4, x5
    b.hs 2f
    str xzr, [x4], #8
    b 1b
2:
    mov x19, x0
    cmp x0, #0
    b.ne 3f
    bl main
    b .
3:
    bl secondary_main
    b .

.section .vectors, "ax"
.balign 2048
.global el3_vectors
el3_vectors:
    .rept 4
    .balign 128
    b vec_hang
    .balign 128
    b irq_entry
    .balign 128
    b vec_hang
    .balign 128
    b vec_hang
    .endr

vec_hang:
    b vec_hang

irq_entry:
    sub sp, sp, #160
    stp x0, x1, [sp, #0]
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp x8, x9, [sp, #64]
    stp x10, x11, [sp, #80]
    stp x12, x13, [sp, #96]
    stp x14, x15, [sp, #112]
    stp x16, x17, [sp, #128]
    stp x18, x30, [sp, #144]
    bl gic_irq_handler
    ldp x18, x30, [sp, #144]
    ldp x16, x17, [sp, #128]
    ldp x14, x15, [sp, #112]
    ldp x12, x13, [sp, #96]
    ldp x10, x11, [sp, #80]
    ldp x8, x9, [sp, #64]
    ldp x6, x7, [sp, #48]
    ldp x4, x5, [sp, #32]
    ldp x2, x3, [sp, #16]
    ldp x0, x1, [sp, #0]
    add sp, sp, #160
    eret
