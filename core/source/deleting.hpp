// The games that the player has just told the app to delete: what is asked before, and what is said once the queue has done it. Without
// lock and drive.
#pragma once
#ifdef RB_PSP
#include "delete_game.hpp"
#include "own_page.hpp"
#include "room_page.hpp"

#include <optional>
#include <set>
#include <string>
#include <vector>

namespace rb {

struct NamedRemoval {
    Rom rom;
    Removal removal;
};

// gone: RomM doesn't have it any more.
DeleteQuestion question_for(const NamedRemoval&, bool gone, std::string_view drive);
// For several that the player has ticked. leftOut: how many of those aren't here. What can't be deleted is in its list, with the reason.
// When none can be deleted it isn't a question, and has only one answer.
DeleteQuestion question_for(const std::vector<NamedRemoval>&, size_t leftOut, std::string_view drive);
// The same for one that can't be deleted.
DeleteQuestion why_it_stays(const NamedRemoval&, std::string_view drive);
// Two games of the server can have the same file here. It goes, and counts, only with the first of them.
void count_files_once(std::vector<NamedRemoval>&);
// Those that can be deleted.
std::vector<NamedRemoval> that_go(std::vector<NamedRemoval>);

// What to do with the ticked games, when some of them are here.
class TickedPage final : public OwnPage {
public:
    TickedPage(size_t ticked, size_t here, std::function<void()> download, std::function<void()> remove);

    Keys keys() const override { return {{Key::Ok, "Choose"}}; }
    Action press(Key key) override { return key != Key::Ok ? Action() : page_.cursor == 0 ? download_ : remove_; }

private:
    std::function<void()> download_, remove_;
};

class Deleting {
public:
    // What became of all of them.
    struct Report {
        std::vector<std::string> gone = {};  // their names
        uint64_t bytes = 0;                  // that those had
        struct Stayed {
            std::string name;
            Stays why;
            bool begun;  // some of its files are gone
        };
        std::vector<Stayed> stayed = {};
    };

    void begin(const std::vector<NamedRemoval>&);
    bool any() const { return !waiting_.empty(); }
    bool has(int rom, const std::string& origin) const;
    std::set<int> ids(const std::string& origin) const;  // those for which has is true
    // What the queue said, once what was heard before is taken.
    void hear(std::vector<DeletedGame> games) noexcept { heard_ = std::move(games); }
    const std::vector<DeletedGame>& heard() const { return heard_; }
    std::vector<Rom> roms_heard(const std::string& origin) const;
    // The first `count` that were heard are looked after.
    void taken(size_t count);
    // Once nothing is left to wait for, and only once.
    std::optional<Report> report();

private:
    struct One {
        Rom rom;
        std::string origin;
        uint64_t bytes;
    };
    std::vector<One>::const_iterator find(int rom, const std::string& origin) const;

    std::vector<One> waiting_;
    std::vector<DeletedGame> heard_;
    std::optional<Report> report_;
};

// What a page says: "Deleted, 1.2 GB is free again". Empty when none went.
std::string gone_text(const Deleting::Report&);
// For those that stayed. The question has only one answer.
DeleteQuestion stayed_question(const Deleting::Report&, std::string_view drive);

}  // namespace rb
#endif
