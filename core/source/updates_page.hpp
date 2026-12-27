// Settings > "App updates" on a PSP, see updater.hpp.
#pragma once
#ifdef RB_PSP
#include "own_page.hpp"
#include "updater.hpp"

#include <vector>

namespace rb {

enum class UpdateChoice { Check, Install, Stop, Restart, ByItself };
struct UpdatesNow {
    Updater::State update;
    bool byItself = true;  // look for updates when the app starts
    bool restarts = true;  // the app can start itself again
    bool operator==(const UpdatesNow&) const = default;
};

class UpdatesPage final : public OwnPage {
public:
    // about: the version that runs, and its channel.
    UpdatesPage(std::string about, std::function<void(UpdateChoice)> choose);
    void update(const UpdatesNow&);
    // Until the player does something: why it can't be done now.
    void tell(std::string message);

    Keys keys() const override;
    bool warns() const override { return !told_.empty() || now_.update.warns; }
    Action press(Key) override;

private:
    void list();
    std::string message() const;
    // What the first rows are for. The switch is below them.
    std::vector<std::pair<UpdateChoice, Row>> choices() const;

    const std::string about_;
    std::function<void(UpdateChoice)> choose_;
    UpdatesNow now_;
    std::string told_;
};

std::string update_question(const Updater::State&);
// For the row in Settings.
std::string update_state(const Updater::State&);

}  // namespace rb
#endif
