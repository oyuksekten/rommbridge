// Starts a homebrew app full screen, in the app of nexHEN's Homebrew Launcher (FAKE00000).
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// NULL: it was started. Otherwise why not, in English, until the next call; nothing is left running then, and no open app was
// closed. Takes up to a minute.
// Only one thread may call these two, and no other may use the SDK's kernel_ functions meanwhile: they share one pipe. While it runs,
// the whole program has the launcher's rights.
const char* open_app(const char* path);

// Whether a process of the system is still held by the last open_app. Each call tries to let it go. The program must not end before:
// the system would kill that process.
int open_app_busy(void);

#ifdef __cplusplus
}
#endif
