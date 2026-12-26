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

#pragma once

#include <stdint.h>
#include <unistd.h>


/**
 * 1: an app is open or suspended, or a FAKE00000 process exists. 0: none. -1: couldn't check.
 **/
int hbldr_app_open(void);


/**
 * Start FAKE00000 and put the ELF in it. -1: *why says what failed, and the
 * process started for it is ended. The system may still read argv afterwards,
 * while hbldr_unanswered.
 **/
pid_t hbldr_launch(const char* cwd, const char* path, uint8_t* elf, int stdio,
		   char** argv, char** envp, const char** why);


/**
 * Whether this process has the title id of our installed starter and isn't the
 * one that has the app already.
 **/
int hbldr_is_free_starter(pid_t pid);


/**
 * Put the ELF into our starter, which waits at its mark with this nonce. Any
 * other process is let go as it was. -1: *why says what failed. The starter is
 * ended only when something was changed in it already; before that it goes on
 * and says itself that nobody came.
 **/
int hbldr_take_over(pid_t pid, uint64_t nonce, const char* cwd, const char* path,
		    uint8_t* elf, int stdio, char** envp, const char** why);


/**
 * Whether the system is still busy with the launch call.
 **/
int hbldr_unanswered(void);


/**
 * How many processes the next call would try to let go.
 **/
int hbldr_held(void);


/**
 * Try again to let go of processes that aren't ours and couldn't be stopped
 * yet. Returns how many are left. If this program ends before that, the system
 * kills them.
 **/
int hbldr_release_held(void);
