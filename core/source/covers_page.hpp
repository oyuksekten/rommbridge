// Settings > Lists and covers on a PSP: whether they are saved, "Store the whole library", and deleting them.
#pragma once
#ifdef RB_PSP
#include "all_covers.hpp"
#include "own_page.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace rb {

enum class CoversChoice { Save, All, Delete };
struct CoversNow {
    bool save = true;
    AllCovers::Stage all = AllCovers::Stage::Off;
    size_t left = 0;
    std::string waits = {};           // why "Store the whole library" doesn't go on now
    bool noRoom = false;              // for something that came while browsing
    std::optional<uint64_t> used = {};  // bytes on the drive, once it is known
    bool operator==(const CoversNow&) const = default;
};

class CoversPage final : public OwnPage {
public:
    // drive: where they are.
    CoversPage(std::string_view drive, std::function<void(CoversChoice)> choose);
    void update(const CoversNow&);
    // Until the player does something: this in place of the usual message.
    void tell(std::string message);

    Keys keys() const override;
    bool warns() const override;
    Action press(Key) override;

private:
    void list();
    std::string state() const;
    std::string message() const;

    const std::string drive_;
    std::function<void(CoversChoice)> choose_;
    CoversNow now_;
    std::string told_;
};

// The question before that. left: games, over 0. each: about what one takes. free: bytes on the drive, 0 when it isn't known.
std::string store_question(size_t left, uint64_t each, uint64_t free, std::string_view drive);
std::string stored_text(size_t left);  // "1 game left"

}  // namespace rb
#endif
