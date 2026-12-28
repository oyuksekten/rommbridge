// "Sort and filter" of a console's list on a PSP: SELECT held down there opens it.
#pragma once
#ifdef RB_PSP
#include "game_filter.hpp"
#include "own_page.hpp"

#include <functional>
#include <string>
#include <vector>

namespace rb {

struct SortAndFilter {
    Sort sort = Sort::NameUp;
    GameFilter filter = {};
    bool operator==(const SortAndFilter&) const = default;
};

// The list begins again only when the player goes back, with all that was chosen. Before that nothing is asked for.
class FilterPage final : public OwnPage {
public:
    enum class Pick { Sort, Genre, Players, Region };
    // One of the values for something that has more than three.
    struct Values {
        Pick what;
        std::string title;
        std::vector<std::string> names;
        size_t chosen;
    };
    // open: opens a PickPage. use: what the player has chosen, when it is something else than before. Both are called when this page may
    // be gone.
    FilterPage(std::string console, SortAndFilter now, std::function<void(Values)> open, std::function<void(SortAndFilter)> use);

    // What the server says about its games. A row without any values isn't there, unless one was chosen before.
    void fill(RomValues);
    void picked(const Values&, size_t place);  // of its names

    Keys keys() const override;
    Action press(Key) override;
    Action leave() override;

private:
    enum class What { Sort, Here, Fits, Favourites, Genre, Players, Region, OnServer, Clear };  // OnServer: the favourites there
    Values values(Pick) const;
    void list();

    const SortAndFilter before_;
    SortAndFilter now_;
    RomValues values_;
    bool known_ = false;       // values_
    std::vector<What> what_;   // one for each row
    std::function<void(Values)> open_;
    std::function<void(SortAndFilter)> use_;
};

class PickPage final : public OwnPage {
public:
    PickPage(std::string title, const std::vector<std::string>& names, size_t chosen, std::function<void(size_t place)> pick);
    PickPage(const FilterPage::Values& all, std::function<void(size_t place)> pick) : PickPage(all.title, all.names, all.chosen, std::move(pick)) {}
    Keys keys() const override;
    Action press(Key) override;

private:
    std::function<void(size_t)> pick_;
};

}  // namespace rb
#endif
