// Settings > Covers on a PSP: whether covers are saved, "Download all covers", and deleting them.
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
    std::string waits = {};           // why "Download all covers" doesn't go on now
    bool noRoom = false;              // for a cover that came while browsing
    std::optional<uint64_t> used = {};  // bytes on the drive, once it is known
    bool operator==(const CoversNow&) const = default;
};

class CoversPage final : public OwnPage {
public:
    // drive: where the covers are.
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

// The question before all of them are loaded. missing: over 0. each: about what one takes. free: bytes on the drive, 0 when it
// isn't known.
std::string all_covers_question(size_t missing, uint64_t each, uint64_t free, std::string_view drive);
std::string covers_text(size_t count);  // "1 cover"

}  // namespace rb
#endif
