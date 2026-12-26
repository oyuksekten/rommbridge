// A button that has to be held for a while, so that nothing happens by accident. Also runs on a PC (tests/hold_test.cpp).
#pragma once
#include <cstdint>

namespace probe {

// Times are in microseconds.
class Hold {
public:
    enum class Phase { LetGoFirst, Ready, Holding };
    static constexpr int64_t needed = 3000000;
    // After a longer time without a look the button may have been let go and pressed again.
    static constexpr int64_t longestGap = 500000;

    // To be called again and again. True once, when the button was down for the whole time.
    bool update(bool down, int64_t now) {
        const bool gap = now < last_ || now - last_ > longestGap;
        last_ = now;
        if (!down) {
            phase_ = Phase::Ready;
        } else if (phase_ == Phase::Ready || (phase_ == Phase::Holding && gap)) {
            phase_ = Phase::Holding;
            since_ = now;
        } else if (phase_ == Phase::Holding && now - since_ >= needed) {
            phase_ = Phase::LetGoFirst;
            return true;
        }
        return false;
    }
    Phase phase() const { return phase_; }
    int64_t left() const { return phase_ == Phase::Holding ? needed - (last_ - since_) : needed; }

private:
    // The button may still be down from whatever came before.
    Phase phase_ = Phase::LetGoFirst;
    int64_t since_ = 0, last_ = 0;
};

}  // namespace probe
