// RomM's collections on a PSP: which ones there are, and when to look for them. App does that, see next_collections there. They come from
// the copy first, and then from the server. Each step stays due until it has worked. Needs App's lock.
#pragma once
#ifdef RB_PSP
#include "rb/romm.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace rb {

class Collections {
public:
    // Look: in the copy. Show: on the pages. Save: what is gone also goes from the stick.
    enum class Step : uint8_t { None, Look, Ask, Show, Save };
    static constexpr uint64_t pauseSeconds = 60, showSeconds = 2;  // after a failure

    // By name.
    const std::vector<Collection>& all() const { return all_; }
    // The server says that this PSP may not see them: it was paired before the app asked for the right, or the player didn't give it.
    bool refused() const { return refused_; }

    Step next(uint64_t now) const;
    // Before a step is tried, so that one that fails isn't tried again at once.
    void tried(Step, uint64_t now);
    void looked(std::vector<Collection>);
    // cut: the server has more.
    void answered(std::vector<Collection>, bool cut);
    void refuse();
    void shown() { unshown_ = false; }
    bool cut() const { return cut_; }
    // Whether the server has said that there is no such one, or that it may not be seen.
    bool lost(CollectionId, const std::string& made) const;
    // What has to be done for Save. drop: first all that is kept goes.
    bool drops() const { return drop_; }
    bool unsaved() const { return unsaved_; }
    void saved(bool all);  // all: also what is known now, not only drops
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
    // For a new pairing, perhaps with another account: nothing that is kept counts. dropped: it is gone from the stick already.
    void begin(bool dropped);

private:
    std::vector<Collection> all_;
    uint64_t again_ = 0, showAgain_ = 0, saveAgain_ = 0;  // the seconds from which on a step may be tried
    bool looked_ = false, asked_ = false, refused_ = false, useless_ = false;
    bool cut_ = false, unshown_ = false, unsaved_ = false, drop_ = false;
};

// "3 collections"
std::string collections_text(size_t);

}  // namespace rb
#endif
