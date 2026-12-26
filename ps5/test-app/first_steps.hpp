// What the test app does before its picture: it tries what a whole app needs from the console, one after the other, and writes into the
// helper's log.txt before and after each. So when the app ends in the middle, the log says where.
#pragma once

namespace rb::ps5 {

// One line in log.txt, at once. Uses nothing that needs a working C++ library.
void say(const char* text) noexcept;

// False: the app can't go on, and the log says why.
bool first_steps() noexcept;

}  // namespace rb::ps5
