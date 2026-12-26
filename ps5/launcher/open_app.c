/* Copyright (C) 2024 John Törnblom
Copyright (C) 2026 The SaveBridge authors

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


/* From SaveBridge 4822f83a3016589c1a6f89b8e62688f5e9c46456, ps5/launcher/main.c, as a function instead of a program.
   It writes nothing: under /system_ex it only asks whether nexHEN's Homebrew Launcher app (FAKE00000) is there.
   Built on the way ps5-payload-dev/websrv starts homebrew: see hbldr.c. */

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#include <ps5/kernel.h>

#include "hbldr.h"
#include "open_app.h"
#include "whole_elf.h"

#define LAUNCHER_AUTHID 0x4801000000000013L

int sceUserServiceInitialize(void*);


/* The whole ELF, or NULL when there is none to read. */
static uint8_t*
read_elf(const char* path) {
  uint8_t* buf = 0;
  struct stat st;
  off_t n = 0;
  ssize_t r;
  int fd;

  if((fd=open(path, O_RDONLY)) < 0) {
    return 0;
  }
  if(!fstat(fd, &st) && st.st_size > 0 && (buf=malloc(st.st_size))) {
    while(n < st.st_size && (r=read(fd, buf+n, st.st_size-n)) > 0) {
      n += r;
    }
    if(n != st.st_size || !is_whole_elf(buf, n)) {
      free(buf);
      buf = 0;
    }
  }
  close(fd);

  return buf;
}


static char line[200];


/* The folder of the app, where it is started. -1: none. */
static int
folder_of(const char* path, char dir[256]) {
  const char* slash = strrchr(path, '/');

  if(!slash || slash - path >= 256) {
    return -1;
  }
  memcpy(dir, path, slash - path);
  dir[slash - path] = 0;

  return 0;
}


/* With the launcher's rights. NULL, or why nothing was started. */
static const char*
launch(const char* path, uint8_t* elf) {
  static char* argv[] = {0}; // the launch call may read it after this function
  char* envp[] = {0};
  char dir[256];
  const char* why = "";
  int app_open;

  if(folder_of(path, dir)) {
    return "The app's path is wrong";
  }

  sceUserServiceInitialize(0);

  // Last, so little time passes before the launch. Nothing open is ever closed: a game's unsaved progress would be lost.
  if((app_open=hbldr_app_open())) {
    return app_open > 0 ? "Close your game first" : "Couldn't check for open games. Nothing was started.";
  }
  if(hbldr_launch(dir, path, elf, -1, argv, envp, &why) < 0) {
    snprintf(line, sizeof(line), "The app didn't start: %s", why);
    return line;
  }
  // The launch thread may still be in its call, which was made with these rights.
  for(int i=0; i<30 && hbldr_unanswered(); i++) {
    usleep(100000);
  }

  return 0;
}


/* The program's own rights, read once, before anything here changes them. */
static uint64_t own_authid;
static uint8_t own_caps[16];
static int rights_lost;


static int
read_rights(void) {
  if(own_authid) {
    return 0;
  }
  if(kernel_get_ucred_caps(getpid(), own_caps)) {
    return -1;
  }
  own_authid = kernel_get_ucred_authid(getpid());

  return own_authid ? 0 : -1;
}


/* Both, whatever the first one answers. pt.c leaves others there when it fails halfway. */
static void
put_rights_back(void) {
  int authid = kernel_set_ucred_authid(getpid(), own_authid);
  int caps = kernel_set_ucred_caps(getpid(), own_caps);

  rights_lost = authid || caps;
}


const char*
open_app(const char* path) {
  const char* why;
  struct stat st;
  uint8_t* elf;

  if(stat("/system_ex/app/FAKE00000/eboot.bin", &st)) {
    return "Start nexHEN's Homebrew Launcher once first";
  }
  if(!(elf=read_elf(path))) {
    return "The app isn't there, or not all of it";
  }
  if(read_rights()) {
    free(elf);
    return "Couldn't read this program's own rights";
  }

  // They are those of the whole program, so its other threads have them too until they are put back.
  kernel_set_ucred_authid(getpid(), LAUNCHER_AUTHID);
  why = launch(path, elf);
  put_rights_back();
  free(elf);

  return why;
}


/* With the launcher's rights. NULL, or why the starter isn't the app now. */
static const char*
take_over(const char* path, int pid, uint64_t nonce) {
  char* envp[] = {0};
  char dir[256];
  const char* why = "";
  uint8_t* elf;
  int err;

  if(!hbldr_is_free_starter(pid)) {
    return "A program that isn't our starter asked for the app";
  }
  if(folder_of(path, dir)) {
    return "The app's path is wrong";
  }
  if(!(elf=read_elf(path))) {
    return "The app isn't there, or not all of it";
  }
  err = hbldr_take_over(pid, nonce, dir, path, elf, -1, envp, &why);
  free(elf);
  if(err) {
    snprintf(line, sizeof(line), "The app didn't start: %s", why);
    return line;
  }

  return 0;
}


int
is_free_starter(int pid) {
  int is;

  // Then put_app_into_starter says what is wrong.
  if(read_rights()) {
    return 1;
  }
  kernel_set_ucred_authid(getpid(), LAUNCHER_AUTHID);
  is = hbldr_is_free_starter(pid);
  put_rights_back();

  return is;
}


const char*
put_app_into_starter(const char* path, int pid, uint64_t nonce) {
  const char* why;

  if(read_rights()) {
    return "Couldn't read this program's own rights";
  }
  kernel_set_ucred_authid(getpid(), LAUNCHER_AUTHID);
  why = take_over(path, pid, nonce);
  put_rights_back();

  return why;
}


int
open_app_busy(void) {
  int left = 0;

  // Only then does it need the rights, or have to try again to put them back.
  if(hbldr_held()) {
    left = hbldr_release_held();
    put_rights_back();
  } else if(rights_lost) {
    put_rights_back();
  }

  return left > 0;
}


int
open_app_rights_lost(void) {
  return rights_lost;
}
