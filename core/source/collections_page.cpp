#ifndef RB_PSP
#include "collections_page.hpp"

#include "app_text.hpp"
#include "text.hpp"

#include <algorithm>

namespace rb {

CollectionsPage::CollectionsPage(std::function<void(const Collection&)> open) : open_(std::move(open)) {
    page_.title = "Collections";
    page_.message = "Loading your collections";
    waiting_ = true;
}

void CollectionsPage::fill(std::vector<Collection> collections, std::optional<CollectionId> chosen, std::string problem) {
    // Home has the favourites.
    std::erase_if(collections, [](const Collection& one) { return one.favourites; });
    std::ranges::stable_sort(collections, {}, [](const Collection& one) { return lower(one.name); });
    std::vector<Row> rows;
    size_t cursor = 0;
    for (const Collection& one : collections) {
        if (chosen == one.id) cursor = rows.size();
        rows.push_back({.text = one.name, .detail = games_text(static_cast<size_t>(one.games)),
                        .note = one.id.smart ? "Smart collection" : ""});
    }
    collections_ = std::move(collections);
    page_.shown = 10;  // below a message
    page_.cursor = cursor;
    page_.message = !problem.empty() ? std::move(problem) : rows.empty() ? "You have no collections yet. Make one in RomM." : "";
    set_rows(page_, std::move(rows));
    move(0);  // brings the cursor's row into view
    waiting_ = false;
}

OwnPage::Action CollectionsPage::press(Key key) {
    if (waiting_ || key != Key::Ok || page_.cursor >= collections_.size()) return {};
    return [open = open_, one = collections_[page_.cursor]] { open(one); };
}

}  // namespace rb
#endif
