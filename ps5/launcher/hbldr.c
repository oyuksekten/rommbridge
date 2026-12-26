/* Copyright (C) 2024 John Törnblom

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

/* From ps5-payload-dev/websrv 7748df9d2a43822a5ebfda149f43d4f2696d640b, src/ps5/hbldr.c (hbldr.h with it).
   Changed for SaveBridge, 2026-12: nothing that remounts or writes /system_ex; an open app is never ended, the caller
   refuses instead (hbldr_app_open); the caller reads the ELF; only a new process titled FAKE00000 is taken as ours, waited for
   15 seconds, 3 of them at most for any one process; every wait for a process has a deadline; a failed launch ends only the
   process it started and says why; the entry sequence below is the one for firmware 14.x.
   Changed for RomMBridge, 2026-12, whose helper goes on running afterwards and may launch again: the deadline and the launch's
   state start anew each time; no launch begins while the one before it hasn't answered; an ended process is waited for, so that
   none stays in the list as dead; a process that isn't ours and can't be let go within 10 seconds is kept in a list and tried
   again (hbldr_release_held), instead of a wait without an end; the ELF can also go into our own installed starter, which waits for
   it (hbldr_take_over, starter_mark.h); before the SDK's kernel functions are used for a process, its place in the kernel is looked up
   anew (proc_entry.h); a process is only ended while we hold it; without its rights the app isn't started. */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <libgen.h>

#include <sys/event.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <sys/wait.h>

#include <ps5/kernel.h>

#include "elfldr.h"
#include "hbldr.h"
#include "proc_entry.h"
#include "pt.h"
#include "starter_mark.h"


#define APP_WAIT_SECONDS 15
// Of those, for one new process to show its title: another app's must not use up the wait for ours.
#define CHILD_WAIT_SECONDS 3
// From the new process being known as ours to its release.
#define LOAD_SECONDS 20
// The second look for a launch that arrives after the wait.
#define LATE_SECONDS 5
#define OLD_MAX 16
// For a process that isn't ours to be let go. After that hbldr_release_held goes on trying.
#define RELEASE_SECONDS 10
// More than one launch can add, and no launch begins while there is one.
#define HELD_MAX 4
// For our starter to come to its mark after its request was answered, and for anybody else who traces it to let it go.
#define MARK_SECONDS 4
#define ATTACH_SECONDS 2


typedef struct app_launch_ctx {
  uint32_t structsize;
  uint32_t user_id;
  uint32_t app_opt;
  uint64_t crash_report;
  uint32_t check_flag;
} app_launch_ctx_t;


/* As SaveBridge's ps5/source/prospero/sources.cpp has it. */
typedef struct app_info {
  uint32_t app_id;
  uint64_t unknown1;
  char title_id[14];
  char unknown2[0x3c];
} app_info_t;
_Static_assert(offsetof(app_info_t, title_id) == 0x10, "app_info_t");


int sceUserServiceGetForegroundUser(uint32_t *user_id);

int sceSystemServiceGetAppIdOfRunningBigApp(void);
int sceSystemServiceLaunchApp(const char* title_id, char** argv,
			      app_launch_ctx_t* ctx);

int sceKernelGetAppInfo(pid_t pid, app_info_t* info);


/* What the launch thread got. FAILED: there is no process to wait for. */
enum { NOT_LAUNCHED, NO_ANSWER, ANSWERED, FAILED, NO_USER };
static atomic_int launch_state;
static atomic_int launch_answer;

/* The FAKE00000 processes there before the launch call: none of them is ever ended. */
static pid_t old_pids[OLD_MAX];
static int old_count;

/* Processes that aren't ours and are still traced by us. */
static pid_t held[HELD_MAX];
static int held_count;

/* The starter that has the app now, or had it last. */
static rb_process taken;

/* When waitpid gives up, in monotonic milliseconds; 0: never. */
static int64_t wait_deadline;


static int64_t
now_ms(void) {
  struct timespec t = {0};

  clock_gettime(CLOCK_MONOTONIC, &t);
  return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}


pid_t __real_waitpid(pid_t pid, int* status, int options);


/**
 * Linked with --wrap=waitpid: every wait for a process, pt.c's included, goes
 * through here and fails after the deadline. Their callers then take their
 * failure paths, the single-step loops too.
 **/
pid_t
__wrap_waitpid(pid_t pid, int* status, int options) {
  pid_t r;

  if(!wait_deadline) {
    return __real_waitpid(pid, status, options);
  }
  while(now_ms() < wait_deadline) {
    if((r=__real_waitpid(pid, status, options | WNOHANG)) > 0 || (r < 0 && errno != EINTR)) {
      return r;
    }
    usleep(1000);
  }
  errno = ETIMEDOUT;

  return -1;
}


/**
 * Get the pid of a process with the given name.
 **/
static pid_t
find_pid(const char* name) {
  int mib[4] = {1, 14, 8, 0};
  pid_t mypid = getpid();
  pid_t pid = -1;
  size_t buf_size;
  uint8_t *buf;

  if(sysctl(mib, 4, 0, &buf_size, 0, 0)) {
    return -1;
  }

  if(!(buf=malloc(buf_size))) {
    return -1;
  }

  if(sysctl(mib, 4, buf, &buf_size, 0, 0)) {
    free(buf);
    return -1;
  }

  for(uint8_t *ptr=buf; ptr<(buf+buf_size);) {
    int ki_structsize = *(int*)ptr;
    pid_t ki_pid = *(pid_t*)&ptr[72];
    char *ki_tdname = (char*)&ptr[447];

    ptr += ki_structsize;
    if(!strcmp(name, ki_tdname) && mypid != ki_pid) {
      pid = ki_pid;
    }
  }

  free(buf);

  return pid;
}


/* Whether letter is one of letters; the end of a string is none. */
static int
one_of(char letter, const char* letters) {
  return letter && strchr(letters, letter);
}


/* Four capitals and five digits: PPSA (PS5), or a game's id as ps4::is_game_id (ps4/source/listing.cpp) has them. */
static int
is_game(const char* title) {
  if(strlen(title) != 9 || strspn(title, "ABCDEFGHIJKLMNOPQRSTUVWXYZ") != 4 || strspn(title + 4, "0123456789") != 5) {
    return 0;
  }
  if(!strncmp(title, "CUSA", 4) || !strncmp(title, "PPSA", 4)) {
    return 1;
  }
  if(title[0] == 'P') {
    return one_of(title[1], "CL") && one_of(title[2], "AJKC") && one_of(title[3], "SMBC");
  }
  if(title[0] == 'S' || title[0] == 'U') {
    return one_of(title[1], "CL") && one_of(title[2], "UEPJAKC");
  }
  return !strncmp(title, "NP", 2) && one_of(title[2], "UEJHKIQ");
}


static int
is_ours(const char* title) {
  return !strcmp(title, "FAKE00000");
}


static void
end_process(pid_t pid) {
  int status = 0;
  pid_t r;

  pt_detach(pid, SIGKILL); // a traced one; fails harmlessly for any other
  kill(pid, SIGKILL);
  // One that is still our child would stay in the list as dead, and count as an open app until this program ends.
  for(int i=0; i<200; i++) {
    r = __real_waitpid(pid, &status, WNOHANG);
    if((r < 0 && errno != EINTR) || (r > 0 && (WIFEXITED(status) || WIFSIGNALED(status)))) {
      return;
    }
    usleep(10000);
  }
}


/**
 * After a failed load. What we still trace, or have to wait for, can't have
 * lost its pid to another process. Anything else has ended already.
 **/
static void
end_held_process(pid_t pid) {
  int status = 0;
  pid_t r = __real_waitpid(pid, &status, WNOHANG);

  if((r < 0 && errno != EINTR) || (r > 0 && (WIFEXITED(status) || WIFSIGNALED(status)))) {
    return;
  }
  end_process(pid);
}


/**
 * One try to let a process that isn't ours run on. 1: it is free or gone.
 * Nothing happens to one we don't trace.
 **/
static int
try_release(pid_t pid) {
  int status = 0;
  pid_t r;

  // Not our child: not traced by us, or gone.
  if((r=__real_waitpid(pid, &status, WNOHANG)) < 0 && errno != EINTR) {
    return 1;
  }
  if(r > 0 && (WIFEXITED(status) || WIFSIGNALED(status))) {
    return 1;
  }
  if(pt_detach(pid, SIGCONT)) {
    return 0;
  }
  // Also drops a stop still pending.
  kill(pid, SIGCONT);

  return 1;
}


/**
 * A traced process has to be stopped to be detached, and is killed if this
 * program ends first. One that can't be stopped yet goes into the list.
 **/
static void
release_process(pid_t pid) {
  int64_t until = now_ms() + RELEASE_SECONDS * 1000;
  int stop_sent = 0;

  while(now_ms() < until || held_count == HELD_MAX) {
    if(try_release(pid)) {
      return;
    }
    if(!stop_sent) {
      kill(pid, SIGSTOP);
      stop_sent = 1;
    }
    usleep(10000);
  }
  printf("Process %d can't be stopped to let it go yet\n", (int)pid);
  held[held_count++] = pid;
}


int
hbldr_held(void) {
  return held_count;
}


int
hbldr_release_held(void) {
  int left = 0;

  for(int i=0; i<held_count; i++) {
    if(!try_release(held[i])) {
      held[left++] = held[i];
    }
  }
  held_count = left;

  return left;
}


int
hbldr_unanswered(void) {
  return launch_state == NO_ANSWER;
}


static void
title_of(pid_t pid, char title[15]) {
  app_info_t info = {0};

  memset(title, 0, 15);
  if(!sceKernelGetAppInfo(pid, &info)) {
    memcpy(title, info.title_id, sizeof(info.title_id));
  }
}


static int
was_there(pid_t pid) {
  for(int i=0; i<old_count && i<OLD_MAX; i++) {
    if(old_pids[i] == pid) {
      return 1;
    }
  }

  return 0;
}


static void
remember_old(pid_t pid) {
  if(old_count < OLD_MAX) {
    old_pids[old_count] = pid;
  }
  old_count++;
}


static void
end_new(pid_t pid) {
  if(!was_there(pid)) {
    end_process(pid);
  }
}


/**
 * Count the other processes whose title id matches, and hand each to `each`.
 * -1: the list wasn't read whole, lacks this process, or no process told its
 * title, so a count of 0 would prove nothing.
 **/
static int
match_titles(int (*match)(const char*), void (*each)(pid_t)) {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
  const size_t need = offsetof(struct kinfo_proc, ki_pid) + sizeof(pid_t);
  pid_t mypid = getpid();
  int self = 0, told = 0, found = 0, whole = 1;
  size_t size = 0;
  uint8_t *buf;

  if(sysctl(mib, 4, 0, &size, 0, 0)) {
    return -1;
  }
  // Room for processes started between the two calls.
  size += 64 * sizeof(struct kinfo_proc);
  if(!(buf=malloc(size))) {
    return -1;
  }
  if(sysctl(mib, 4, buf, &size, 0, 0)) {
    free(buf);
    return -1;
  }

  for(size_t pos=0; pos<size;) {
    app_info_t info = {0};
    char title[sizeof(info.title_id) + 1] = {0};
    int entry = 0;
    pid_t pid;

    if(size - pos >= need) {
      memcpy(&entry, buf + pos, sizeof(entry));
    }
    if(entry < 0 || (size_t)entry < need || (size_t)entry > size - pos) {
      whole = 0;
      break;
    }
    memcpy(&pid, buf + pos + offsetof(struct kinfo_proc, ki_pid), sizeof(pid));
    pos += entry;

    if(pid == mypid) {
      self = 1;
    }
    if(sceKernelGetAppInfo(pid, &info)) {
      continue;
    }
    told = 1;
    memcpy(title, info.title_id, sizeof(info.title_id));
    if(pid != mypid && match(title)) {
      found++;
      if(each) {
        each(pid);
      }
    }
  }

  free(buf);

  return whole && self && told ? found : -1;
}


/* A FAKE00000 is homebrew, open or suspended, or SaveBridge itself. */
static int
is_in_the_way(const char* title) {
  return is_game(title) || is_ours(title);
}


int
hbldr_app_open(void) {
  int open;

  if(sceSystemServiceGetAppIdOfRunningBigApp() > 0) {
    return 1;
  }
  // The same process is there when a game is open and when it is suspended.
  if((open=match_titles(is_in_the_way, 0)) < 0) {
    return -1;
  }

  return open > 0;
}


/**
 *
 **/
static void*
bigapp_launch_thread(void* arg) {
  char** argv = (char**)arg;
  app_launch_ctx_t ctx = {0};
  int r;

  if((r=sceUserServiceGetForegroundUser(&ctx.user_id))) {
    launch_answer = r;
    launch_state = NO_USER;
    return 0;
  }

  r = sceSystemServiceLaunchApp("FAKE00000", argv, &ctx);
  launch_answer = r;
  launch_state = r < 0 ? FAILED : ANSWERED;

  return 0;
}


/* Why there is no process of ours; `seen` names the last other one. */
static const char*
no_process(const char* seen) {
  static char why[128];
  char answer[48];

  if(launch_state == NO_USER) {
    snprintf(why, sizeof(why), "couldn't get the user in front (0x%x)", launch_answer);
    return why;
  }
  if(launch_state == FAILED) {
    snprintf(why, sizeof(why), "the system refused the launch (0x%x)", launch_answer);
    return why;
  }
  if(launch_state == ANSWERED) {
    snprintf(answer, sizeof(answer), "the launch answered 0x%x", launch_answer);
  } else {
    snprintf(answer, sizeof(answer), "the launch hasn't answered");
  }
  snprintf(why, sizeof(why), "no new FAKE00000 process within %d seconds (%s%s%s)", APP_WAIT_SECONDS,
	   answer, *seen ? "; saw " : "", seen);

  return why;
}


/**
 * Launch FAKE00000 and return its process, stopped after its exec. On failure
 * *why says what failed, and no process of it is left.
 **/
static pid_t
bigapp_launch(char** argv, const char** why) {
  const struct timespec slice = {.tv_nsec = 200000000};
  struct kevent evt = {0};
  char seen[32] = "";
  char title[15];
  pid_t parent = -1;
  pid_t child = -1;
  int64_t until;
  pthread_t trd;
  int kq = -1;
  int broken = 0;
  int held;
  int n;

  if((parent=find_pid("SceSysCore.elf")) < 0) {
    *why = "the system process that starts apps wasn't found";
    return -1;
  }

  if((kq=kqueue()) < 0) {
    *why = "couldn't watch for the new process";
    return -1;
  }

  EV_SET(&evt, parent, EVFILT_PROC, EV_ADD | EV_ENABLE | EV_CLEAR,
	 NOTE_FORK | NOTE_EXEC | NOTE_TRACK, 0, 0);
  if(kevent(kq, &evt, 1, 0, 0, 0) < 0) {
    *why = "couldn't watch for the new process";
    close(kq);
    return -1;
  }

  old_count = 0;
  if(match_titles(is_ours, remember_old) < 0 || old_count > OLD_MAX) {
    *why = "couldn't check the running processes";
    close(kq);
    return -1;
  }

  launch_state = NO_ANSWER;
  if(pthread_create(&trd, 0, &bigapp_launch_thread, (void*)argv)) {
    launch_state = NOT_LAUNCHED;
    *why = "couldn't watch for the new process";
    close(kq);
    return -1;
  }
  pthread_detach(trd);

  until = now_ms() + APP_WAIT_SECONDS * 1000;
  while(launch_state != FAILED && launch_state != NO_USER && now_ms() < until) {
    if((n=kevent(kq, 0, 0, &evt, 1, &slice)) < 0 && errno != EINTR) {
      broken = 1;
      break;
    }
    if(n <= 0 || !(evt.fflags & NOTE_CHILD)) {
      continue;
    }

    // It may be any process the system starts just now: only its title after the exec tells.
    child = evt.ident;
    wait_deadline = now_ms() + CHILD_WAIT_SECONDS * 1000;
    if(wait_deadline > until) {
      wait_deadline = until;
    }
    held = !pt_attach(child) && pt_follow_exec(child) >= 0 &&
           pt_continue(child, SIGCONT) >= 0 && !pt_await_exec(child);
    wait_deadline = 0;
    title_of(child, title);

    if(is_ours(title) && !was_there(child)) {
      if(held) {
        close(kq);
        return child;
      }
      end_process(child);
      close(kq);
      *why = "couldn't take hold of the new process";
      return -1;
    }

    release_process(child);
    snprintf(seen, sizeof(seen), "%s", *title ? title : "a process without a title");
  }
  close(kq);
  *why = broken ? "couldn't watch for the new process" : no_process(seen);

  // The watch may have missed it, or it may still come.
  match_titles(is_ours, end_new);
  if(launch_state != FAILED && launch_state != NO_USER) {
    sleep(LATE_SECONDS);
    match_titles(is_ours, end_new);
  }

  return -1;
}


/**
 *
 **/
static int
bigapp_set_argv0(pid_t pid, const char* argv0) {
  intptr_t pos = pt_getargv(pid);
  intptr_t buf = 0;

  // allocate memory
  if((buf=pt_mmap(pid, 0, PAGE_SIZE, PROT_WRITE | PROT_READ,
		  MAP_ANONYMOUS | MAP_PRIVATE,
		  -1, 0)) == -1) {
    return -1;
  }

  // copy string
  if(pt_copyin(pid, argv0, buf, strlen(argv0)+1)) {
    pt_munmap(pid, buf, PAGE_SIZE);
    return -1;
  }

  // copy pointer to string
  if(pt_setlong(pid, pos, buf)) {
    pt_munmap(pid, buf, PAGE_SIZE);
    return -1;
  }

  return 0;
}


static int
break_at(pid_t pid, intptr_t addr) {
  uint8_t int3 = 0xcc, org;
  int status = 0;

  if(kernel_mprotect(pid, addr, PAGE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC) ||
     pt_copyout(pid, addr, &org, 1) || pt_copyin(pid, &int3, addr, 1) ||
     pt_continue(pid, SIGCONT) || waitpid(pid, &status, 0) == -1) {
    return -1;
  }
  if(!WIFSTOPPED(status) || WSTOPSIG(status) != SIGTRAP) {
    return -1;
  }
  return pt_copyin(pid, &org, addr, 1);
}


/**
 * What both ways have in common: the process is stopped, has done its own
 * start and is about to do, or does, nothing of its own any more.
 **/
static int
put_app(pid_t pid, uint8_t* elf, const char* progname, int stdio,
	const char* cwd, char** envp, const char** why) {
  if(bigapp_set_argv0(pid, progname)) {
    printf("The app doesn't get its path\n"); // ours doesn't use it
  }
  if(elfldr_raise_privileges(pid)) {
    *why = "it couldn't get the rights that it needs";
    return -1;
  }
  // These say themselves what failed. The app starts without them too.
  elfldr_set_procname(pid, basename(progname));
  elfldr_set_environ(pid, envp);
  elfldr_set_cwd(pid, cwd);
  elfldr_set_stdio(pid, stdio);

  // invoke sys_set_butget(0). This allows bigapp homebrew to operate on
  // relative paths using open, mkdir, etc. TODO: On older firmwares, this
  // causes a kernel panic when the bigapp is restarted. Figure out what
  // firmwares this issue affect, and how to address it.
  if(kernel_get_fw_version() > 0x10000000) {
    pt_syscall(pid, 0x23b, 0);
  }

  // Execute the ELF
  if(elfldr_exec(pid, elf)) {
    *why = "eboot.elf couldn't be loaded";
    return -1;
  }

  return 0;
}


/**
 * Load the ELF into the stopped process and let it go. On failure *why says
 * what failed, and the process is still stopped: the caller ends it.
 **/
static int
bigapp_replace(pid_t pid, uint8_t* elf, const char* progname, int stdio,
	       const char* cwd, char** envp, const char** why) {
  intptr_t libkernel_entry = kernel_dynlib_entry_addr(pid, 1);
  intptr_t eboot_entry = kernel_dynlib_entry_addr(pid, 0);
  int new_fw = kernel_get_fw_version() >= 0x14000000;
  uint8_t relocate_call = 0, main_call = 0;

  if(!libkernel_entry) libkernel_entry = kernel_dynlib_entry_addr(pid, 0x2001);
  if(!libkernel_entry || !eboot_entry) {
    *why = "the new process's code wasn't found";
    return -1;
  }
  kernel_mprotect(pid, libkernel_entry, PAGE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC);
  kernel_mprotect(pid, eboot_entry, PAGE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC);
  if(pt_copyout(pid, libkernel_entry + 10, &relocate_call, 1) ||
     pt_copyout(pid, eboot_entry + (new_fw ? 63 : 58), &main_call, 1)) {
    *why = "the new process's code couldn't be read";
    return -1;
  }
  if(relocate_call != 0xe8 || main_call != 0xe8) {
    *why = "this firmware isn't supported";
    return -1;
  }
  // Firmware 14.x, as ps5-payload-dev/elfldr 2a8da00: libkernel makes its own sys_dynlib_process_needed_and_relocate call (made
  // from here, loading modules fails later), so stop at its entry + 15, set the heap size, then stop again at the program's
  // entry + 0x3f (0x3a below 14.00).
  if(break_at(pid, libkernel_entry + 15)) {
    *why = "the new process didn't reach the first stop";
    return -1;
  }
  elfldr_set_heap_size(pid, -1);
  if(break_at(pid, eboot_entry + (new_fw ? 63 : 58))) {
    *why = "the new process didn't reach the second stop";
    return -1;
  }

  return put_app(pid, elf, progname, stdio, cwd, envp, why);
}


pid_t
hbldr_launch(const char* cwd, const char* path, uint8_t* elf, int stdio,
	     char** argv, char** envp, const char** why) {
  pid_t pid;
  int err;

  if(hbldr_unanswered()) {
    *why = "the launch before it hasn't been answered yet";
    return -1;
  }
  if(hbldr_release_held()) {
    *why = "a process from the launch before it isn't free yet";
    return -1;
  }
  if((pid=bigapp_launch(argv, why)) < 0) {
    return -1;
  }

  wait_deadline = now_ms() + LOAD_SECONDS * 1000;
  if((err=rb_find_process(pid))) {
    *why = "the new process wasn't found in the kernel";
  } else {
    err = bigapp_replace(pid, elf, path, stdio, cwd, envp, why);
  }
  wait_deadline = 0;
  if(err) {
    end_held_process(pid);
    return -1;
  }

  return pid;
}


// ki_start is between these two, which are where find_pid reads them on the console.
_Static_assert(offsetof(struct kinfo_proc, ki_pid) == 72 && offsetof(struct kinfo_proc, ki_comm) == 447, "kinfo_proc");


/* When the process was started, in microseconds. 0: the system doesn't say. */
static uint64_t
start_of(pid_t pid) {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, pid};
  struct kinfo_proc info = {0};
  size_t size = sizeof(info);

  if(sysctl(mib, 4, &info, &size, 0, 0) || info.ki_pid != pid) {
    return 0;
  }

  return (uint64_t)info.ki_start.tv_sec * 1000000 + info.ki_start.tv_usec;
}


int
hbldr_is_free_starter(pid_t pid) {
  char title[15];

  title_of(pid, title);

  return rb_is_starter_title(title) && !rb_is_same_process(&taken, pid, start_of(pid));
}


/**
 * NULL: the process, stopped by us, is our starter at its mark. Reads only.
 * Asked again here because the pid may have got another owner before the stop;
 * from the stop on it can't.
 **/
static const char*
check_starter(pid_t pid, uint64_t nonce, rb_mark* mark) {
  rb_registers seen;
  char title[15];
  struct reg r;
  int has_mark;

  title_of(pid, title);
  if(pt_getregs(pid, &r)) {
    return "the starter's registers couldn't be read";
  }
  seen.rip = r.r_rip;
  seen.rbx = r.r_rbx;
  seen.r12 = r.r_r12;
  seen.r13 = r.r_r13;
  has_mark = rb_is_starter_title(title) && rb_registers_have_mark(&seen, nonce) &&
             !pt_copyout(pid, seen.rbx, mark, sizeof(*mark));

  return rb_not_our_starter(title, &seen, has_mark ? mark : 0, nonce);
}


/**
 * After the stop, before the SDK's kernel functions are used for the starter
 * and before anything is changed. The SDK's start code takes the C library from
 * module 2 without looking at its name, and what isn't there it can't call.
 **/
static const char*
check_modules(pid_t pid) {
  uint32_t libc = 0;

  if(rb_find_process(pid)) {
    return "the starter wasn't found in the kernel";
  }
  if(!pt_resolve(pid, "HoLVWNanBBc")) { // getpid
    return "the starter's libkernel wasn't found";
  }
  if(!kernel_dynlib_handle(pid, "libc.prx", &libc) && libc == 2) {
    return "the starter's modules are in another order than the app needs";
  }
  if(!kernel_dynlib_dlsym(pid, 2, "malloc")) {
    return "the starter's C library wasn't found";
  }

  return 0;
}


/**
 * For the app, which can't find it itself: see RB_STARTER_NOTE.
 **/
static int
leave_note(pid_t pid, const char* cwd, const rb_mark* mark) {
  char path[300];
  char text[64];
  int length = rb_write_note(text, sizeof(text), pid, mark->after);
  int good;
  int fd;

  if(length < 0 || snprintf(path, sizeof(path), "%s/%s", cwd, RB_STARTER_NOTE) >= (int)sizeof(path) ||
     (fd=open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666)) < 0) {
    return -1;
  }
  good = write(fd, text, length) == length;

  return close(fd) || !good ? -1 : 0;
}


int
hbldr_take_over(pid_t pid, uint64_t nonce, const char* cwd, const char* path,
		uint8_t* elf, int stdio, char** envp, const char** why) {
  int64_t until = now_ms() + MARK_SECONDS * 1000;
  int ours = 0, err = -1;
  rb_mark mark = {0};
  uint64_t start;
  struct reg r;

  if(hbldr_release_held()) {
    *why = "a process from the launch before it isn't free yet";
    return -1;
  }

  // The answer to the starter and this can come in any order, so it may not be at its mark yet.
  for(;;) {
    if(!hbldr_is_free_starter(pid)) {
      *why = "it isn't a waiting starter, or has ended";
      return -1;
    }
    wait_deadline = now_ms() + ATTACH_SECONDS * 1000;
    *why = pt_attach(pid) ? "couldn't take hold of the starter" : check_starter(pid, nonce, &mark);
    if(!*why) {
      ours = 1;
      *why = check_modules(pid);
      if(!*why && leave_note(pid, cwd, &mark)) {
        *why = "couldn't write the file starter beside the app";
      }
    }
    wait_deadline = 0;
    if(!*why) {
      break;
    }
    release_process(pid);
    if(ours || hbldr_held() || now_ms() >= until) {
      return -1;
    }
    usleep(50000);
  }

  start = start_of(pid);
  wait_deadline = now_ms() + LOAD_SECONDS * 1000;
  // Where the app returns to: not into the loop, which would go on as if nobody had come.
  if(pt_getregs(pid, &r)) {
    *why = "the starter's registers couldn't be read";
  } else {
    r.r_rip = mark.after;
    if(pt_setregs(pid, &r)) {
      *why = "the starter's registers couldn't be set";
    } else {
      err = put_app(pid, elf, path, stdio, cwd, envp, why);
    }
  }
  wait_deadline = 0;
  if(err) {
    end_held_process(pid);
    return -1;
  }
  // It still has the starter's title, so without this any program could have it stopped again and again.
  taken = (rb_process){pid, start};

  return 0;
}
