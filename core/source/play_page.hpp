// What the app asks before it starts a game in its place, on a PSP.
#pragma once
#ifdef RB_PSP
#include "own_page.hpp"
#include "rb/play.hpp"

namespace rb {

inline constexpr char stopsDownloads[] = "Downloads stop while you play. They go on when you open RomMBridge again.";
inline constexpr char notFoundInUpdate[] = "The app is being updated. Try again when that is done.";
inline constexpr char memoryIsOff[] =
    "ARK's extra memory is off, and RetroArch can turn the PSP off without it. Set \"Use Extra Memory\" to Max in ARK's custom firmware settings.";

// Which of a game's files, such as its discs.
class PlayPage final : public OwnPage {
public:
    PlayPage(const std::string& game, std::vector<GameFile> files, std::function<void(const GameFile&)> pick)
        : files_(std::move(files)), pick_(std::move(pick)) {
        page_.title = game;
        page_.detail = "Which one?";
        std::vector<Row> rows;
        for (const GameFile& file : files_) rows.push_back({.text = file.name});
        set_rows(page_, std::move(rows));
    }

    Keys keys() const override { return {{Key::Ok, "Play"}}; }
    Action press(Key key) override {
        if (key != Key::Ok || page_.cursor >= files_.size()) return {};
        return [pick = pick_, file = files_[page_.cursor]] { pick(file); };
    }

private:
    std::vector<GameFile> files_;
    std::function<void(const GameFile&)> pick_;
};

}  // namespace rb
#endif
