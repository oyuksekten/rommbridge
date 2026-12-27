// The PSP's own Wi-Fi calls. The network starts once and stays: only the connection comes and goes, so the threads that use sockets
// just see it fail. For the main thread, and none of join, leave and radio waits.
#pragma once
#include "wifi.hpp"

#include <vector>

namespace net {

// Takes about a second. 0, or the number of the error: then the next join tries it again.
int start();
// Ends it all, when no thread uses it any more. Waits up to 3 seconds.
void stop();

bool join(int id);
void leave();
Radio radio();

std::vector<Connection> saved();
// What is joined now, with id 0.
Connection joined();

}  // namespace net
