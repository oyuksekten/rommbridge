// "About" of a game: its facts and its description, to scroll. A row for each line: a fact has a name and a detail, and where it goes on in
// another line only the detail.
#pragma once
#ifdef RB_PSP
#include "own_page.hpp"
#include "rb/romm.hpp"

namespace rb {

class AboutPage final : public OwnPage {
public:
    static constexpr size_t linesShown = 11;
    static constexpr size_t mostLines = 1000;

    // lines: see Outside::textLines.
    AboutPage(const std::string& game, const RomAbout&, const TextLines& lines);

    Kind kind() const override { return Kind::Text; }
    Keys keys() const override;
    Action press(Key) override { return {}; }
    // By lines, or by pages when it is more than one.
    void move(int by) override;
};

}  // namespace rb
#endif
