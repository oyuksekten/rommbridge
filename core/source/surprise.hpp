// "Surprise me", the first row of My games: one of the games that the list shows, taken at random.
#pragma once
#ifdef RB_PSP
#include "rb/app.hpp"
#include "rb/romm.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace rb {

inline constexpr char surpriseText[] = "Surprise me";

class Surprise {
public:
    explicit Surprise(const std::array<uint8_t, 16>& random);

    // The row's place in the list is that of a game with the id surpriseId. With fewer than two games there is nothing to choose, and no row.
    static void add_row(RomOrder&);
    // One of these, but not the one of the last time when there is another. 0 without any. ids: each once, also with the row's.
    int pick(const std::vector<int>& ids);
    // Its page is open now, or the last one has this id now.
    void opened(int id) { last_ = id; }
    int last() const { return last_; }

private:
    uint32_t state_;
    int last_ = 0;
};

}  // namespace rb
#endif
