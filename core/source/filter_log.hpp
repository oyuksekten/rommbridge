// What the log says about "Sort and filter" on a PSP, where the look for a console's games can take minutes. Only numbers: never which
// games or which filters.
#pragma once
#ifdef RB_PSP
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>

namespace rb {

// For one open list at a time. Times are in milliseconds.
class FilterLog {
public:
    static constexpr size_t small = 25;  // a later look for fewer games than this isn't worth its lines

    // memory: the free bytes. Both can be empty.
    FilterLog(std::function<void(const char*, long long)> log, std::function<uint64_t()> memory)
        : log_(std::move(log)), memory_(std::move(memory)) {}

    void open(int filters, int64_t now) {
        filters_ = filters;
        opened_ = now;
        made_ = lookedOnce_ = false;
    }
    // Everything about the list is known. Only the first call after open counts.
    void made(size_t games, int64_t now) {
        if (std::exchange(made_, true)) return;
        say("filtered list, games:", games);
        say("filtered list, filters that are on:", static_cast<size_t>(filters_));
        say("filtered list, made in ms:", static_cast<size_t>(now - opened_));
    }

    // The look for its games on the drive, part by part.
    void look(int64_t now) {
        if (std::exchange(looking_, true)) return;
        began_ = now;
        looked_ = again_ = 0;
    }
    void looked(size_t games) { looked_ += games; }
    // It was held up by the drive, the server or the memory, and doesn't go on as if nothing had been.
    void again() {
        if (looking_) ++again_;
    }
    void done(int64_t now) {
        if (!std::exchange(looking_, false)) return;
        if (std::exchange(lookedOnce_, true) && again_ == 0 && looked_ < small) return;
        say("filter, games looked for on the drive:", looked_);
        say("filter, that look took ms:", static_cast<size_t>(now - began_));
        say("filter, it began again, times:", again_);
        if (memory_) say("filter, free memory after it in KB:", static_cast<size_t>(memory_() / 1024));
    }
    // The list is left. out: the drive is away.
    void close(bool out) {
        if (!std::exchange(looking_, false)) return;
        say(out ? "filter, the look was given up while the drive was out, games looked for:"
                : "filter, the look was given up, games looked for:", looked_);
    }

private:
    void say(const char* what, size_t value) const {
        if (log_) log_(what, static_cast<long long>(value));
    }

    std::function<void(const char*, long long)> log_;
    std::function<uint64_t()> memory_;
    int filters_ = 0;
    int64_t opened_ = 0, began_ = 0;
    bool made_ = false, looking_ = false, lookedOnce_ = false;
    size_t looked_ = 0, again_ = 0;
};

}  // namespace rb
#endif
