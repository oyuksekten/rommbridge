// The calls of the custom firmware ARK that start a game. Their imports are weak: where they aren't there, the PSP gives an error for each.
#pragma once
#include "ending.hpp"

// What the firmware answers for its version: 4 or 5 for ARK, a negative error where there is no such function.
int ark_version();
// Whether this is ARK-4 or ARK-5, the only ones that are known to start games in this way.
bool ark_is_here();
// Whether ARK-5 is set to give programs no extra memory. False when that can't be told.
bool extra_memory_is_off();
GameStarter::Console start_calls(std::function<void(const char*)> log);
