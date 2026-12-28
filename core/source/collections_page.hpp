// Home > "Collections" on a PS3: the player's collections on RomM. One of them opens as a list of games.
#pragma once
#ifndef RB_PSP
#include "own_page.hpp"
#include "rb/romm.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace rb {

class CollectionsPage final : public OwnPage {
public:
    explicit CollectionsPage(std::function<void(const Collection&)> open);
    // chosen: the one for the cursor. problem: for the player, or empty.
    void fill(std::vector<Collection>, std::optional<CollectionId> chosen, std::string problem);

    Keys keys() const override { return row() ? Keys{{Key::Ok, "Open"}} : Keys(); }
    Action press(Key) override;

private:
    std::vector<Collection> collections_;  // one for each row
    const std::function<void(const Collection&)> open_;
};

}  // namespace rb
#endif
