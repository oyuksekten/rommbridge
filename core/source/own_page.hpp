// A page of its own on top of the app's, with a key for each thing to do. Only the PSP opens some: see options_page.hpp,
// room_page.hpp and folder_page.hpp. All of it needs App's lock.
#pragma once
#include "page.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace rb {

class OwnPage {
public:
    using Keys = std::vector<std::pair<Key, std::string>>;
    // What is to be done for a key. It may close the page, so it uses nothing of it. Empty for nothing.
    using Action = std::function<void()>;

    virtual ~OwnPage() = default;

    virtual Kind kind() const { return Kind::Rows; }
    virtual std::string bar() const { return {}; }
    virtual bool warns() const { return false; }  // see View
    virtual Keys keys() const = 0;                // without Back, unless it does more than close the page
    virtual bool can_close() const { return true; }
    // Not for the arrows, Previous, Next and Back.
    virtual Action press(Key) = 0;
    // The player goes back. What is to be done once the page is closed.
    virtual Action leave() { return {}; }

    virtual void move(int by) { move_in_list(page_, by); }
    const Page& page() const { return page_; }
    // Until fill or fail of a page that waits for the memory stick. Its keys do nothing then, but Back.
    bool waiting() const { return waiting_; }
    // What it waited for didn't come. Doesn't throw when the text is empty.
    virtual void fail(std::string message) {
        waiting_ = false;
        page_.message = std::move(message);
    }

protected:
    const Row* row() const { return page_.cursor < page_.rows.size() ? &page_.rows[page_.cursor] : nullptr; }

    Page page_;
    bool waiting_ = false;
};

}  // namespace rb
