// From PSL1GHT's samples/graphics/blitting (rsxutil.h), Copyright (c) 2011 PSL1GHT Development Team, MIT license
// (licenses/PSL1GHT.txt), changed for SaveBridge.
#ifndef __RSXUTIL_H__
#define __RSXUTIL_H__

#include <ppu-types.h>

#include <rsx/rsx.h>

#define CB_SIZE		0x100000
#define HOST_SIZE	(32*1024*1024)

extern gcmContextData *context;
extern u32 display_width;
extern u32 display_height;
extern u32 curr_fb;

extern u32 color_pitch;
extern u32 color_offset[2];
extern u32 *color_buffer[2];

extern u32 depth_pitch;
extern u32 depth_offset;

void setRenderTarget(u32 index);
/* Returns 1, or 0 when the RSX hasn't done its first commands after RSX_LIMIT_MS, or a negative error when it didn't start.
   After 0 or an error there is no screen: call nothing else here. */
#define RSX_LIMIT_MS	5000
int init_screen(void *host_addr,u32 size);
/* As init_screen, at `preferred` (a VIDEO_RESOLUTION_*) when the TV takes it; 0 keeps the system's resolution. */
int init_screen_at(void *host_addr,u32 size,u32 preferred);
/* For a trace of init_screen_at: before each of its steps, and what the console's calls gave. NULL without one. */
extern void (*init_screen_step)(const char *what);
extern void (*init_screen_value)(const char *what,int value);
/* Waits until the last flip has happened, so that color_buffer[curr_fb] is no longer on the screen. At most FLIP_LIMIT_MS:
   returns 0 when it hasn't happened by then, and the next call waits for the same flip again. After a 1, calls return 1 at
   once until the next flip(). */
#define FLIP_LIMIT_MS	200
int waitflip();
/* Calls waitflip() itself when that wasn't done. When that returns 0, it does nothing and returns 0 too: a second flip in the
   queue could not be told from the first, and the RSX's commands would pile up. */
int flip();
/* Waits until the RSX has done all it was told, at most `ms`. Returns 0 when it hasn't. */
int finish_rsx(u32 ms);

#endif
