/* The compiled menu script, built into the payload. */
    .section .rodata.builtin_script, "a"
    .p2align 4
    .globl builtin_script, builtin_script_end
builtin_script:
    .incbin "menu.gscbin"
builtin_script_end:
