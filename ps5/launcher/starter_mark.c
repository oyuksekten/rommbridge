#include "starter_mark.h"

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
