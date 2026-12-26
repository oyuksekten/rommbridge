// Before "Download all covers" and "Download all game lists" on a PSP: the player ticks the consoles that they are for.
#pragma once
#ifdef RB_PSP
#include "covers_page.hpp"
#include "own_page.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace rb {

struct ConsoleChoice {
    int platform = 0;
    std::string name = {};
    size_t games = 0;
    bool ticked = true;
};

class ConsolesPage final : public OwnPage {
public:
    enum class Of { Lists, Covers, Both };
    // What is saved of a console has to be looked up on the drive.
    struct Count {
        int platform = 0;
        bool lists = false;  // or its covers
        bool operator==(const Count&) const = default;
    };
    // Below, the sizes are bytes. eachList: about what one game takes in the lists. go: the player wants to go on, and what is
    // ticked is counted. Then take_request comes.
    ConsolesPage(Of, std::vector<ConsoleChoice>, std::string_view drive, uint64_t eachList, std::function<void()> go);

    Of of() const { return of_; }
    // The next one: the ticked consoles first. Nothing after a failure, until the player does something.
    std::optional<Count> to_count() const;
    // without: so many of its games are known to have no cover. A count that this page isn't about is dropped.
    void counted(const Count&, size_t saved, size_t without);
    void count_failed();
    // free: 0 when it isn't known.
    void measured(uint64_t free, uint64_t eachCover);
    // Once: the player wanted to go on before all was counted, and now it is. Then take_request comes.
    bool take_ready();
    // Once after START, unless the player has done something else since, but looking through the consoles is fine. When something
    // isn't counted after all, it waits for that.
    bool take_request();

    std::vector<int> ticked() const;
    bool all_ticked() const;
    // Of the ticked ones. Nothing for what this page isn't about.
    std::optional<Missing> lists() const { return sum(true, false); }
    std::optional<Missing> covers() const { return sum(false, false); }
    void tell(std::string message);

    Kind kind() const override { return Kind::Room; }
    std::string bar() const override;
    Keys keys() const override;
    Action press(Key) override;

private:
    struct One {
        ConsoleChoice console;
        std::optional<size_t> lists = {}, covers = {};  // that are missing
        size_t without = 0;
    };
    bool about(bool lists) const { return of_ == Of::Both || (of_ == Of::Lists) == lists; }
    bool known(const One&) const;
    bool all_counted() const;  // of the ticked ones
    std::optional<Missing> sum(bool lists, bool all) const;
    uint64_t bytes(bool all) const;
    bool fits() const;
    void list();

    const Of of_;
    const std::string drive_;
    const uint64_t eachList_;
    std::function<void()> go_;
    std::vector<One> consoles_;
    uint64_t free_ = 0, eachCover_ = 0;
    // What START has asked for: Counting waits for the counts, Counted for take_request.
    enum class Request { None, Counting, Counted } request_ = Request::None;
    bool failed_ = false;
    std::string told_;
};

}  // namespace rb
#endif
