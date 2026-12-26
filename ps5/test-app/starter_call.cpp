#include "starter_call.hpp"

extern "C" int __real_pthread_setspecific(unsigned key, const void* value);

static uint64_t starterReturn = 0;

// The function finds two ways back on the stack: first the starter's return instruction, which then takes the second one, to 1.
// When the function begins, the stack is as after a usual call: 8 more than a multiple of 16.
asm(R"(
    .text
    .p2align 4
    .globl rb_call_through
    .type rb_call_through, @function
rb_call_through:
    pushq %rbp
    movq %rsp, %rbp
    subq $8, %rsp
    movq %rdi, %r11
    movl %esi, %edi
    movq %rdx, %rsi
    leaq 1f(%rip), %rax
    pushq %rax
    pushq %rcx
    jmpq *%r11
1:
    movq %rbp, %rsp
    popq %rbp
    ret
    .size rb_call_through, . - rb_call_through
)");

extern "C" int __wrap_pthread_setspecific(unsigned key, const void* value) {
    return starterReturn ? rb_call_through(__real_pthread_setspecific, key, value, starterReturn) : __real_pthread_setspecific(key, value);
}

void rb::ps5::set_starter_return(uint64_t address) { starterReturn = address; }
