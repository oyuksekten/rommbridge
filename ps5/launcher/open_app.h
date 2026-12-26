// Starts a homebrew app full screen, in the app of nexHEN's Homebrew Launcher (FAKE00000) or in our own installed starter.
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// NULL: it was started. Otherwise why not, in English, until the next call; nothing is left running then, and no open app was
// closed. Takes up to a minute.
// Only one thread may call these functions, and no other may use the SDK's kernel_ functions meanwhile: they share one pipe.
// open_app, put_app_into_starter and open_app_busy change the rights of the whole program while they run, so no other thread may call the console's installer
// during either.
const char* open_app(const char* path);

// The same, but in the starter that asked for it with this process id and got this nonce (rb/starter_desk.hpp). Any other process is left as
// it is. Takes up to half a minute.
const char* put_app_into_starter(const char* path, int pid, uint64_t nonce);

// Whether a process of the system is still held by the last open_app. Each call tries to let it go. The program must not end before:
// the system would kill that process.
int open_app_busy(void);

// Whether the last of these couldn't put the program's own rights back. The next open_app_busy tries again.
int open_app_rights_lost(void);

#ifdef __cplusplus
}
#endif
