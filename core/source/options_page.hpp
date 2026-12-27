// What the player can do with one download on a PSP.
#pragma once
#ifdef RB_PSP
#include "own_page.hpp"
#include "psp_text.hpp"
#include "rb/queue.hpp"

namespace rb {

enum class Option { TryAgain, Pause, Resume, ToTop, GamePage, Remove, Delete, PauseAll, ResumeAll };

// Whether the queue can put it before the others: not once some of it is here.
bool can_go_to_top(const Item&);

class OptionsPage final : public OwnPage {
public:
    // allPaused: nothing in the queue goes on, because all of it is paused. choose is called when this page may be gone.
    OptionsPage(const Item&, bool allPaused, const Progress&, std::function<void(Option, const Item&)> choose);
    // The newest state of the queue. False when the download is no longer there: then close the page.
    bool update(const std::vector<Item>&, bool allPaused, const Progress&);

    std::string bar() const override;
    bool warns() const override { return item_.state == State::NeedsAttention; }
    Keys keys() const override { return {{Key::Ok, "Choose"}}; }
    Action press(Key) override;

private:
    void list(bool allPaused, const Progress&);

    Item item_;
    std::vector<Option> options_;  // one for each row
    std::function<void(Option, const Item&)> choose_;
};

}  // namespace rb
#endif
