#pragma once
#include "preview.hpp"
#include "rb/tv_library.hpp"

#include <algorithm>

namespace rb::tv {

// Keep the local keyboard draft separate from the last successful server query.
class Controller {
public:
    const char* draft() const { return draft_; }
    int option() const { return option_; }
    void press(Library& app, preview::Key button) {
        using Button = preview::Key;
        if (app.view().keyboard) {
            if (button == Button::Circle) app.key(Key::Back);
            else if (button == Button::Options) app.search(draft_);
            else preview::edit_search(button, draft_, option_);
            return;
        }
        switch (button) {
            case Button::Up: return app.key(Key::Up);
            case Button::Down: return app.key(Key::Down);
            case Button::Left: return app.key(Key::Left);
            case Button::Right: return app.key(Key::Right);
            case Button::Cross: return app.key(Key::Ok);
            case Button::Circle: return app.key(Key::Back);
            case Button::Sort: return app.key(Key::Sort);
            case Button::L1: return app.key(Key::Previous);
            case Button::R1: return app.key(Key::Next);
            case Button::Triangle:
                app.key(Key::Search);
                if (const auto& keyboard = app.view().keyboard) {
                    option_ = 0;
                    const auto n = std::min(keyboard->text.size(), sizeof draft_ - 1);
                    std::copy_n(keyboard->text.data(), n, draft_);
                    draft_[n] = 0;
                }
                return;
            default: return;
        }
    }
private:
    char draft_[25]{};
    int option_ = 0;
};

}  // namespace rb::tv
