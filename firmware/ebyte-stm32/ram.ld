MEMORY
{
    /* Leave the first 2 KiB available to the STM32 system bootloader. */
    RAM (rwx) : ORIGIN = 0x20000800, LENGTH = 18K
}

ENTRY(reset_handler)

PHDRS
{
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    .vectors : {
        LONG(ORIGIN(RAM) + LENGTH(RAM));
        LONG(reset_handler);
    } > RAM :code
    .text : { *(.text.startup.reset) *(.text*) *(.rodata*) } > RAM :code
    .ARM.exidx : { *(.ARM.exidx*) } > RAM :code
    .data : { *(.data*) } > RAM :data
    .bss (NOLOAD) : {
        . = ALIGN(8);
        _bss_start = .;
        *(.bss*) *(COMMON)
        . = ALIGN(8);
        _bss_end = .;
    } > RAM :data
    ASSERT(ADDR(.text) == 0x20000808, "Update the documented SWD entry address")
    ASSERT(_bss_end <= ORIGIN(RAM) + LENGTH(RAM) - 4096,
           "The diagnostic must leave 4 KiB for stack")
}
