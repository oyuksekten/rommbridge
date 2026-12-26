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


/* From SaveBridge 4822f83a3016589c1a6f89b8e62688f5e9c46456, ps5/launcher/main.c, in a file of its own so that a PC test reaches it. */

#include <elf.h>
#include <string.h>

#include "whole_elf.h"


static int
within(uint64_t offset, uint64_t length, uint64_t size) {
  return offset <= size && length <= size - offset;
}


int
is_whole_elf(const uint8_t* buf, uint64_t size) {
  Elf64_Ehdr ehdr;
  Elf64_Phdr phdr;
  Elf64_Shdr shdr;

  if(size < sizeof(ehdr)) {
    return 0;
  }
  memcpy(&ehdr, buf, sizeof(ehdr));
  if(memcmp(ehdr.e_ident, "\177ELF", 4) || ehdr.e_ident[EI_CLASS] != ELFCLASS64 ||
     !ehdr.e_phnum || ehdr.e_phentsize != sizeof(phdr) ||
     !within(ehdr.e_phoff, ehdr.e_phnum * sizeof(phdr), size) ||
     (ehdr.e_shnum && ehdr.e_shentsize != sizeof(shdr)) ||
     !within(ehdr.e_shoff, ehdr.e_shnum * sizeof(shdr), size)) {
    return 0;
  }
  for(int i=0; i<ehdr.e_phnum; i++) {
    memcpy(&phdr, buf + ehdr.e_phoff + i * sizeof(phdr), sizeof(phdr));
    if(!within(phdr.p_offset, phdr.p_filesz, size)) {
      return 0;
    }
  }
  // The loader reads the relocation sections from the file.
  for(int i=0; i<ehdr.e_shnum; i++) {
    memcpy(&shdr, buf + ehdr.e_shoff + i * sizeof(shdr), sizeof(shdr));
    if(shdr.sh_type != SHT_NOBITS && !within(shdr.sh_offset, shdr.sh_size, size)) {
      return 0;
    }
  }

  return 1;
}
