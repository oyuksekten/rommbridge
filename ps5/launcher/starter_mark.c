#include "starter_mark.h"

#include <stdio.h>
#include <string.h>

// Both are far shorter: a mark that says more is broken.
#define LOOP_MAX 256
#define AFTER_MAX 256


int
rb_is_starter_title(const char* title) {
  return !strcmp(title, RB_STARTER_TITLE);
}


int
rb_is_same_process(const rb_process* known, int pid, uint64_t start) {
  return known->pid && known->pid == pid && (!known->start || !start || known->start == start);
}


int
rb_registers_have_mark(const rb_registers* registers, uint64_t nonce) {
  return nonce && registers->r12 == RB_STARTER_MAGIC && registers->r13 == nonce;
}


const char*
rb_not_our_starter(const char* title, const rb_registers* registers, const rb_mark* mark, uint64_t nonce) {
  if(!rb_is_starter_title(title)) {
    return "it isn't our starter";
  }
  if(!rb_registers_have_mark(registers, nonce)) {
    return "the starter didn't wait";
  }
  if(!mark || mark->magic != RB_STARTER_MAGIC || mark->nonce != nonce ||
     mark->to <= mark->from || mark->to - mark->from > LOOP_MAX ||
     mark->after < mark->to || mark->after - mark->to > AFTER_MAX) {
    return "the starter's mark is broken";
  }
  if(registers->rip < mark->from || registers->rip >= mark->to) {
    return "the starter didn't wait";
  }

  return 0;
}


int
rb_write_note(char* text, uint64_t size, int pid, uint64_t after) {
  int length = snprintf(text, size, "%d %llx\n", pid, (unsigned long long)after - 1);

  return length > 0 && (uint64_t)length < size ? length : -1;
}


uint64_t
rb_read_note(const char* text, int pid) {
  unsigned long long at = 0;
  char again[64];
  int owner = 0;

  // Written again it has to be the same text: that finds anything too much, too long or missing.
  if(sscanf(text, "%d %llx", &owner, &at) != 2 || owner != pid || !at ||
     rb_write_note(again, sizeof(again), owner, at + 1) < 0 || strcmp(again, text)) {
    return 0;
  }

  return at;
}
