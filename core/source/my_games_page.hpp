// "Sort and filter" of My games: SELECT held down there opens it.
#pragma once
#ifdef RB_PSP
#include "my_games.hpp"
#include "own_page.hpp"

#include <functional>
#include <string>
#include <vector>

namespace rb {

struct MyView {
    MySort sort = MySort::Played;
    MyFilter filter = {};
    bool operator==(const MyView&) const = default;
};

// As FilterPage: the list changes only when the player goes back.
class MyFilterPage final : public OwnPage {
public:
    enum class What { Sort, Console, Favourites, NotInRomm, Clear };
    struct Values {
        What what;
        std::string title;
        std::vector<std::string> names;
        size_t chosen;
    };
    // consoles: the names of those with games here. open: opens a PickPage. use: what the player has chosen, when it is something else
    // than before. Both are called when this page may be gone.
    // list: the title of the list that it is for. favourites: whether there is something to choose about them.
    MyFilterPage(std::string list, bool favourites, MyView now, std::vector<std::string> consoles, std::function<void(Values)> open, std::function<void(MyView)> use);

    void picked(const Values&, size_t place);  // of its names

    Keys keys() const override;
    Action press(Key) override;
    Action leave() override;

private:
    Values values(What) const;
    What what() const { return what_[page_.cursor]; }
    void list();

    const MyView before_;
    MyView now_;
    std::vector<std::string> consoles_;
    std::vector<What> what_;  // one for each row
    std::function<void(Values)> open_;
    std::function<void(MyView)> use_;
};

}  // namespace rb
#endif
