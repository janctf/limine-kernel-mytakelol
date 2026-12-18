OUTPUT_FORMAT(elf64-x86-64)
ENTRY(user_gui_main)
SECTIONS
{
    . = 0x00400000;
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
