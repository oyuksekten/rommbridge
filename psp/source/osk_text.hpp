// The texts that go to the PSP's keyboard and come from it. Without anything of the console, so that the PC tests cover it.
#pragma once
#include "ps/keyboard_text.hpp"
#include "rb/app.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <utility>

class OskText {
public:
    static constexpr size_t longest = 200;  // units of UTF-16: an address or a search

    // As sceUtilityOsk wants them, each ending with 0. They stay where they are while the keyboard is open.
    std::array<char16_t, 80> title = {};
    std::array<char16_t, longest + 1> before = {}, typed = {};

    explicit OskText(rb::Keyboard request) : request_(std::move(request)) {
        const auto put = [](const std::string& text, auto& into) { std::ranges::copy(ps::utf16_of(text, into.size() - 1), into.begin()); };
        put(request_.title, title);
        put(request_.text, before);
    }
    // result: the PSP's, 0 for the same text as before, 1 for Cancel and 2 for another text.
    ps::Typed answer(int result) const {
        return result == 0 || result == 2 ? ps::Typed::Entered : result == 1 ? ps::Typed::Cancelled : ps::Typed::Failed;
    }
    // For App::text.
    std::string text(int result) const { return result == 2 ? ps::utf8_of(typed.data(), longest) : request_.text; }

private:
    const rb::Keyboard request_;
};
