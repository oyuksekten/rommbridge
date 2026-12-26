/* The fonts, inside the app: it reads no file but the key. */
    .section .rodata
    .global rb_regular, rb_regular_end, rb_semibold, rb_semibold_end
    .balign 16
rb_regular:
    .incbin "shared/fonts/IBMPlexSans-Regular.ttf"
rb_regular_end:
    .balign 16
rb_semibold:
    .incbin "shared/fonts/IBMPlexSans-SemiBold.ttf"
rb_semibold_end:
    .section .note.GNU-stack,"",@progbits
