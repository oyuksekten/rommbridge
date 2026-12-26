// How the helper knows our starter (ps5/starter), the small installed app that waits to be turned into the real one. Both are built
// with this file. Plain C without the console, so that a PC test reaches it.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RB_STARTER_TITLE "PPSA97512"
// "ROMMBRG" and the form of the mark, which changes with anything in this file.
#define RB_STARTER_MAGIC 0x524f4d4d42524701ull

// What the starter has in its memory while it waits.
typedef struct rb_mark {
    uint64_t magic;
    uint64_t nonce;     // from the helper's answer to its request
    uint64_t from, to;  // the loop in which its only thread goes round
    uint64_t after;     // where the thread has to go on when the app that was put into it returns
} rb_mark;

// Its registers meanwhile.
typedef struct rb_registers {
    uint64_t rip;
    uint64_t rbx;  // where its rb_mark is
    uint64_t r12;  // RB_STARTER_MAGIC
    uint64_t r13;  // the nonce
} rb_registers;

int rb_is_starter_title(const char* title);

// A process, also when its number has got a new owner later. start: in microseconds. 0: the system didn't say.
typedef struct rb_process {
    int pid;
    uint64_t start;
} rb_process;

// With a start that isn't known, the same number counts as the same process.
int rb_is_same_process(const rb_process* known, int pid, uint64_t start);

// Whether rbx is worth following: a stranger's register can be anything.
int rb_registers_have_mark(const rb_registers* registers, uint64_t nonce);

// NULL: this stopped process is our starter, it waits, and it is the one that got this nonce. Otherwise why not. mark: a copy of what rbx
// names, NULL when it couldn't be read.
const char* rb_not_our_starter(const char* title, const rb_registers* registers, const rb_mark* mark, uint64_t nonce);

// What the helper leaves beside the app for it (RB_STARTER_NOTE), one line: the process, and where in the starter's code there is a return
// instruction, the one just before `after`. The app needs it for ps5/test-app/starter_call.hpp.
#define RB_STARTER_NOTE "starter"
int rb_write_note(char* text, uint64_t size, int pid, uint64_t after);
// That address. 0: the note is wrong or for another process.
uint64_t rb_read_note(const char* text, int pid);

#ifdef __cplusplus
}
#endif
