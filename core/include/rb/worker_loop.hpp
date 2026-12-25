#pragma once

namespace rb {

// What each thread does: work() until there is nothing left, then wait(). After stopping() it goes on until work() has
// nothing left, because App finishes something then.
template <typename Work, typename Stopping, typename Wait>
void work_until_stopped(Work work, Stopping stopping, Wait wait) {
    for (;;) {
        const bool last = stopping();
        if (work()) continue;
        if (last) return;
        wait();
    }
}

}  // namespace rb
