KERNEL_VMA = 0xFFFFFFFF80000000;
KERNEL_LMA = 0x0000000000100000;

USER_VMA = 0x0000000000400000;
USER_LMA = 0x0000000000400000;

__kernel_start = KERNEL_VMA;
__kernel_phys_start = LOADADDR(.text);
__kernel_phys_end = LOADADDR(.bss) + SIZEOF(.bss);

PHDRS
{
    kernel     PT_LOAD FLAGS(7);
    user_text  PT_LOAD FLAGS(5);
    user_data  PT_LOAD FLAGS(6);
}

SECTIONS
{
    . = KERNEL_VMA;

    .text : AT(KERNEL_LMA)
    {
        *(.text.entry)
        *(.text*)
    } :kernel

    __kernel_phys_start = LOADADDR(.text);

    .rodata : AT(KERNEL_LMA + (ADDR(.rodata) - KERNEL_VMA))
    {
        *(.rodata*)
    } :kernel

    .data : AT(KERNEL_LMA + (ADDR(.data) - KERNEL_VMA))
    {
        *(.data*)
    } :kernel

    .bss : AT(KERNEL_LMA + (ADDR(.bss) - KERNEL_VMA))
    {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        __bss_end = .;
    } :kernel

    __kernel_end = .;
    __kernel_phys_end = LOADADDR(.bss) + SIZEOF(.bss);

    . = USER_VMA;

    .user_text : AT(USER_LMA)
    {
        __user_start = .;
        KEEP(*(.user_text))
        KEEP(*(.user_text.*))
        __user_text_end = .;
    } :user_text

    . = ALIGN(0x1000);

    .user_data : AT(USER_LMA + (ADDR(.user_data) - USER_VMA))
    {
        __user_data_start = .;
        *(.user_data*)
        __user_data_end = .;
    } :user_data

    .user_bss : AT(USER_LMA + (ADDR(.user_bss) - USER_VMA))
    {
        __user_bss_start = .;
        *(.user_bss*)
        __user_bss_end = .;
    } :user_data

    __user_end = .;
}
