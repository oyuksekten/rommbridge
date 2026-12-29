// RomM's collections on a PSP: which ones there are, and when to look for them. App does that, see next_collections there. They come from
// the copy first, and then from the server. Needs App's lock.
#pragma once
#ifdef RB_PSP
#include "rb/romm.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace rb {

class Collections {
public:
    enum class Step : uint8_t { None, Look, Ask };  // Look: in the copy
    static constexpr uint64_t pauseSeconds = 60;    // after a failure

    // By name.
    const std::vector<Collection>& all() const { return all_; }
    // The server says that this PSP may not see them: it was paired before the app asked for the right, or the player didn't give it.
    bool refused() const { return refused_; }

    Step next(uint64_t now) const;
    // Before a step is tried, so that one that fails isn't tried again at once.
    void tried(uint64_t now);
    void looked(std::vector<Collection>);
    void answered(std::vector<Collection>);
    void refuse();
    // The server is to be asked again, and no pause holds that up. What is known stays until then.
    void ask_again();
    // Its answer can't be used, and the same one would come again.
    void of_no_use() { useless_ = true; }
    // There is a connection again, perhaps with another answer.
    void try_again() {
        again_ = 0;
        useless_ = false;
    }
    void clear() { *this = {}; }  // for another server

    // Those of `before` that aren't in `now`. One with the number of another isn't that one.
    static std::vector<CollectionId> gone(const std::vector<Collection>& before, const std::vector<Collection>& now);

private:
    std::vector<Collection> all_;
    uint64_t again_ = 0;  // the second from which on a step may be tried
    bool looked_ = false, asked_ = false, refused_ = false, useless_ = false;
};

// "3 collections"
std::string collections_text(size_t);

}  // namespace rb
#endif
