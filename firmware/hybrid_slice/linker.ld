ENTRY(_boot)

SECTIONS
{
    . = 0x01000000;
    .boot : {
        KEEP(*(.boot))
    }
    . = 0x01001000;
    .text : {
        *(.vectors*)
        *(.text*)
        *(.rodata*)
    }
    . = ALIGN(16);
    .data : {
        *(.data*)
    }
    . = ALIGN(16);
    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        __bss_end = .;
    }
    . = ALIGN(16);
    __stack0_top = 0x010f0000;
    __stack1_top = 0x010e0000;
}
