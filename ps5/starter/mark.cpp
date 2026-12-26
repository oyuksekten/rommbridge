#include "mark.hpp"

#include <cstddef>

static_assert(offsetof(rb_mark, magic) == 0 && offsetof(rb_mark, nonce) == 8 && offsetof(rb_mark, from) == 16 &&
              offsetof(rb_mark, to) == 24 && offsetof(rb_mark, after) == 32 && RB_STARTER_MAGIC == 0x524f4d4d42524701);

// The registers are those of rb_registers. The stack is a multiple of 16 in the loop: the ELF loader's calls and the app start from it.
asm(R"(
    .text
    .p2align 4
    .hidden rb_wait_at_mark
    .globl rb_wait_at_mark
    .type rb_wait_at_mark, @function
rb_wait_at_mark:
    pushq %rbp
    movq %rsp, %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    andq $-16, %rsp
    movabsq $0x524f4d4d42524701, %r12
    movq %rdi, %rbx
    movq %rsi, %r13
    movq %rdx, %r14
    movq %r12, (%rbx)
    movq %r13, 8(%rbx)
    leaq 1f(%rip), %rax
    movq %rax, 16(%rbx)
    leaq 2f(%rip), %rax
    movq %rax, 24(%rbx)
    leaq 3f(%rip), %rax
    movq %rax, 32(%rbx)
1:
    pause
    rdtsc
    shlq $32, %rdx
    orq %rdx, %rax
    cmpq %r14, %rax
    jb 1b
2:
    leaq -32(%rbp), %rsp
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
3:
    call rb_app_returned
    ud2
    .size rb_wait_at_mark, . - rb_wait_at_mark
)");
