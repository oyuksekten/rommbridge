// Settings > "RomM server" on a PS3: the player's own server has another address now. The sign-in and the downloads stay.
#pragma once
#include "own_page.hpp"

namespace rb {

class ServerPage final : public OwnPage {
public:
    // address: the one until now.
    ServerPage(std::string address, std::function<void()> type) : type_(std::move(type)) {
        page_.title = "RomM server";
        set_rows(page_, {{"Server address", std::move(address)}});
        page_.message = "Has your server moved? Type its new address here. This " RB_DEVICE " stays signed in, and your downloads go on there.";
    }
    void wait(std::string message) {
        page_.message = std::move(message);
        waiting_ = true;
    }
    bool waits() const { return waiting_; }
    void tell(std::string message) {
        page_.message = std::move(message);
        waiting_ = false;
    }

    Keys keys() const override { return {{Key::Ok, "Type the address"}}; }
    // Also while it waits: then the player wants another address than the one being tried.
    Action press(Key key) override { return key == Key::Ok ? type_ : Action(); }

private:
    const std::function<void()> type_;
};

}  // namespace rb
