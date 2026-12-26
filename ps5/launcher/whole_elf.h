#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A 64-bit ELF with everything its headers name inside the file: a half-copied one isn't. */
int is_whole_elf(const uint8_t* buf, uint64_t size);

#ifdef __cplusplus
}
#endif
