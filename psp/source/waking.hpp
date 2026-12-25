#pragma once
#include <cstdint>
#include <optional>

// Tells from the PSP's power events when it woke from sleep. The last event of waking doesn't always come.
class Waking {
public:
    // wait: 2 seconds, in the unit of `now`.
    explicit Waking(int64_t wait = 2'000'000) : wait_(wait) {}

    static constexpr uint32_t resuming = 0x00020000, complete = 0x00040000;  // PSP_POWER_CB_RESUMING and _RESUME_COMPLETE
    // `events`: the flags that came since the last call.
    bool woke(uint32_t events, int64_t now) {
        if (events & resuming) since_ = now;
        if (!(events & complete) && !(since_ && now - *since_ >= wait_)) return false;
        since_.reset();
        return true;
    }
    // It is waking, and woke will say so in a moment.
    bool pending() const { return since_.has_value(); }

private:
    int64_t wait_;
    std::optional<int64_t> since_;
};
