// The PS5 SDK's table of processes (kernel_get_proc, crt/kernel.c of v0.50). It keeps the kernel's address of the last 100 processes that it
// was asked for and never looks again, so in a program that runs for days a number that has a new owner leads to an old address. The SDK
// has no call for that: ps5/Makefile makes its table visible to us.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#define RB_PROC_ENTRIES 100
typedef struct rb_proc_entry {
    int pid;
    unsigned long address;
} rb_proc_entry;

// Drops what is kept for this process and looks it up anew, then reads its number there. 0: the SDK's kernel_ functions reach the right
// process now. It stays so as long as the process can't end, so call this after it was stopped, and before any of them.
int rb_find_process(int pid);

#ifdef __cplusplus
}
#endif
