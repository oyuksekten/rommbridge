// Settings > "Lists and covers" on a PSP, and the pages of the two that it opens: loading all of them, whether those that come while
// the player browses are saved, and deleting them.
#pragma once
#ifdef RB_PSP
#include "all_covers.hpp"
#include "own_page.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace rb {

// The rows of the three pages, in the order of CoversPage::Of and then in theirs.
enum class CoversChoice { OpenLists, OpenCovers, AllOfBoth, AllLists, SaveLists, DeleteLists, AllCovers, SaveCovers, DeleteCovers };
// The game lists, or the covers.
struct SavedNow {
    bool save = true;  // while browsing
    AllCovers::Stage all = AllCovers::Stage::Off;
    size_t left = 0, total = 0;
    int percent = 0;                    // that is done
    std::optional<uint64_t> time = {};  // seconds that it still takes, once that can be told
    bool after = false;                 // loading all of them waits for the others
    std::string waits = {};             // why it doesn't go on now
    bool nowhere = false;               // loading all is wanted, but none of the chosen consoles is on Home
    bool noRoom = false;                // for something that came while browsing
    std::optional<uint64_t> used = {};  // bytes on the drive, once it is known
    bool operator==(const SavedNow&) const = default;
};
struct CoversNow {
    SavedNow lists, covers;
    bool operator==(const CoversNow&) const = default;
};

class CoversPage final : public OwnPage {
public:
    // Both: the first page.
    enum class Of { Both, Lists, Covers };
    // drive: where they are.
    CoversPage(Of, std::string_view drive, std::function<void(CoversChoice)> choose);
    bool about(bool lists) const { return of_ == Of::Both || (of_ == Of::Lists) == lists; }
    void update(const CoversNow&);
    // Until the player does something: this in place of the usual message.
    void tell(std::string message);

    Keys keys() const override;
    bool warns() const override;
    Action press(Key) override;

private:
    void list();
    CoversChoice choice() const;
    // Those that the page is about, the lists first.
    std::vector<const SavedNow*> shown() const;
    std::string state(const SavedNow&) const;
    Row row_of(std::string name, const SavedNow&) const;
    std::string message() const;

    const Of of_;
    const std::string drive_;
    std::function<void(CoversChoice)> choose_;
    CoversNow now_;
    std::string told_;
};

// What is missing of the lists or the covers, and about what one takes.
struct Missing {
    size_t count = 0;
    uint64_t each = 0;
    uint32_t perHour = 0;  // how many came in an hour when that was measured last; 0 without
    size_t without = 0;    // so many games more had no cover when the server was asked
};
// What of the free bytes may be used.
uint64_t room_of(uint64_t free);
// The question before all of them are loaded. Without a value for those that aren't meant. Of the covers, some are missing or are
// asked for again. free: bytes on the drive, 0 when it isn't known.
std::string all_question(const std::optional<Missing>& lists, const std::optional<Missing>& covers, uint64_t free, std::string_view drive);
bool only_lists_fit(const std::optional<Missing>& lists, const std::optional<Missing>& covers, uint64_t free);
std::string covers_text(size_t count);  // "1 cover"
// For Home and Settings: "7,660 covers left, 13%, about 2 h 10 min", or "Lists: 5 games left, 99%".
std::string left_text(const SavedNow&, bool lists);

}  // namespace rb
#endif
