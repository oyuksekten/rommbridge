#include "proc_entry.h"

#include <stddef.h>

// The SDK's. Not from its header, which a PC doesn't have.
extern rb_proc_entry proc_cache[RB_PROC_ENTRIES];
extern const long KERNEL_OFFSET_PROC_P_PID;
long kernel_get_proc(int pid);
int kernel_copyout(long address, void* to, size_t size);


int
rb_find_process(int pid) {
  int owner = 0;
  long address;

  if(pid <= 0) {
    return -1;
  }
  // 0 is no process here, so such an entry is never found and is filled again in its turn.
  for(int i=0; i<RB_PROC_ENTRIES; i++) {
    if(proc_cache[i].pid == pid) {
      proc_cache[i].pid = 0;
    }
  }
  if(!(address=kernel_get_proc(pid)) ||
     kernel_copyout(address + KERNEL_OFFSET_PROC_P_PID, &owner, sizeof(owner))) {
    return -1;
  }

  return owner == pid ? 0 : -1;
}
