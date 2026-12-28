#include "surprise.hpp"

#ifdef RB_PSP
#include <algorithm>

namespace rb {

Surprise::Surprise(const std::array<uint8_t, 16>& random) : state_(2166136261u) {
    for (const uint8_t byte : random) state_ = (state_ ^ byte) * 16777619u;
    if (state_ == 0) state_ = 1;  // it would stay so
}

void Surprise::add_row(RomOrder& order) {
    if (order.ids.size() < 2) return;
    order.ids.insert(order.ids.begin(), surpriseId);
    for (Letter& letter : order.letters) ++letter.first;
}

int Surprise::pick(const std::vector<int>& ids) {
    const auto games = static_cast<size_t>(std::ranges::count_if(ids, [](int id) { return id != surpriseId; }));
    const bool again = games == 1;
    const auto counts = [&](int id) { return id != surpriseId && (again || id != last_); };
    const auto count = static_cast<uint32_t>(std::ranges::count_if(ids, counts));
    if (count == 0) return 0;
    // Marsaglia's xorshift.
    state_ ^= state_ << 13;
    state_ ^= state_ >> 17;
    state_ ^= state_ << 5;
    uint32_t left = state_ % count;
    for (const int id : ids)
        if (counts(id) && left-- == 0) return last_ = id;
    return 0;
}

}  // namespace rb
#endif
