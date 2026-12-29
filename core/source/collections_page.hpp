// Home > "Collections": the player's collections on RomM. One of them opens as a list of games.
#pragma once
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
#ifdef RB_PSP
    void move(int by) override;
    // Until the next fill, when what it shows isn't true any more.
    void forget() noexcept;
#endif

private:
    std::vector<Collection> collections_;  // one for each row
#ifdef RB_PSP
    bool changed_ = false;  // the cursor is on another one than a moment ago, and the player may not have seen that
#endif
    const std::function<void(const Collection&)> open_;
};

}  // namespace rb
