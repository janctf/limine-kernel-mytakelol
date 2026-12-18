OUTPUT_FORMAT(elf64-x86-64)
ENTRY(doom_user_main)
SECTIONS
{
    . = 0x10000000;
    .text : {
        *(.text.start)
        *(.text .text.*)
    }
    .rodata : {
        *(.rodata .rodata.*)
    }
    .data : {
        *(.data .data.*)
        *(.bss .bss.*)
        *(COMMON)
    }
    /DISCARD/ : {
        *(.eh_frame*)
        *(.comment)
    }
}
