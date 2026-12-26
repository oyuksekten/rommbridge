/* The certificates, inside the helper: it is started from anywhere, as one file. */
    .section .rodata
    .global rb_roots, rb_roots_end
rb_roots:
    .incbin "ps3/assets/roots.pem"
rb_roots_end:
    .section .note.GNU-stack,"",@progbits
