#ifdef RB_PSP
#include "updates_page.hpp"

#include "app_text.hpp"
#include "rb/name.hpp"

namespace rb {
namespace {

using Stage = Updater::Stage;

constexpr size_t mostNotes = 260;  // bytes, so that the question with them fits on the screen

std::string progress_of(const Updater::State& state) {
    return state.percent > 0 ? state.step + ", " + std::to_string(state.percent) + "%" : state.step;
}
std::string shortened(std::string text) {
    if (text.size() <= mostNotes) return text;
    size_t end = text.rfind(' ', mostNotes);
    if (end == text.npos || end < mostNotes / 2)
        for (end = mostNotes; end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80;) --end;  // not in a letter of several bytes
    return text.substr(0, end) + "...";
}

}  // namespace

std::string update_question(const Updater::State& state) {
    return "It is " + size_text(state.size) + ". New: " + shortened(state.notes) + "\nYour account, lists and games stay.";
}

std::string update_state(const Updater::State& state) {
    switch (state.stage) {
        case Stage::Available: return "Version " + state.version + " is here";
        case Stage::Working: return progress_of(state);
        case Stage::Unfinished: return "Not finished";
        case Stage::Installed: return "Start again to use it";
        default: return state.newest ? "Up to date" : "";
    }
}

UpdatesPage::UpdatesPage(std::string about, std::function<void(UpdateChoice)> choose) : about_(std::move(about)), choose_(std::move(choose)) {
    page_.title = "App updates";
    page_.detail = "Settings";
    list();
}
void UpdatesPage::update(const UpdatesNow& now) {
    if (now == now_) return;
    now_ = now;
    list();
}
void UpdatesPage::tell(std::string message) {
    told_ = std::move(message);
    list();
}

std::vector<std::pair<UpdateChoice, Row>> UpdatesPage::choices() const {
    const Updater::State& state = now_.update;
    std::vector<std::pair<UpdateChoice, Row>> rows;
    switch (state.stage) {
        case Stage::Idle:
            rows.push_back({UpdateChoice::Check, {"Check for updates", state.newest ? "Up to date" : ""}});
            if (state.fromSpare && now_.restarts) rows.push_back({UpdateChoice::Restart, {"Start the new version"}});
            break;
        case Stage::Checking: rows.push_back({UpdateChoice::Stop, {"Check for updates", "Checking"}}); break;
        case Stage::Available: rows.push_back({UpdateChoice::Install, {"Update to " + state.version, size_text(state.size)}}); break;
        case Stage::Working: {
            Row row{"Update to " + state.version, progress_of(state)};
            row.steady = true;
            row.percent = state.percent;
            rows.push_back({UpdateChoice::Stop, std::move(row)});
            break;
        }
        case Stage::Unfinished: rows.push_back({UpdateChoice::Stop, {"Update to " + state.version, "Not finished"}}); break;
        case Stage::Installed:
            if (now_.restarts) rows.push_back({UpdateChoice::Restart, {std::string("Start ") + appName + " again"}});
            break;
    }
    return rows;
}

std::string UpdatesPage::message() const {
    const Updater::State& state = now_.update;
    if (!told_.empty()) return told_;
    if (state.stage == Stage::Installed) {
        const std::string first = !state.message.empty() ? state.message : "Version " + state.version + " is installed.";
        return first + (now_.restarts ? std::string(" It is used once ") + appName + " starts again."
                                      : std::string(" Close ") + appName + " and start it again to use it.");
    }
    if (!state.message.empty()) return state.message;
    if (state.stage == Stage::Working) return std::string("Leave ") + appName + " open and the memory stick in. New games wait until this is done.";
    if (state.stage == Stage::Available) return "Version " + state.version + " is here.";
    if (state.fromSpare) return "This is the version from before the last update.";
    return state.newest ? std::string("You have the newest ") + appName + "." : "";
}

void UpdatesPage::list() {
    std::vector<Row> rows;
    for (auto& [choice, row] : choices()) rows.push_back(std::move(row));
    rows.push_back({"Check at the start", now_.byItself ? "On" : "Off"});
    rows.push_back({.text = "Version", .detail = about_, .kind = RowKind::Fact});
    std::string text = message();
    set_rows(page_, std::move(rows));
    page_.message = std::move(text);
}

OwnPage::Keys UpdatesPage::keys() const {
    const auto rows = choices();
    if (page_.cursor >= rows.size()) return {{Key::Ok, "Change"}};
    switch (rows[page_.cursor].first) {
        case UpdateChoice::Check: return {{Key::Ok, "Check"}};
        case UpdateChoice::Install: return {{Key::Ok, "Update"}};
        case UpdateChoice::Stop:
            return now_.update.stage == Stage::Checking || (now_.update.canStop && now_.update.stage == Stage::Working) ? Keys{{Key::Ok, "Stop"}} : Keys();
        case UpdateChoice::Restart: return {{Key::Ok, "Start"}};
        case UpdateChoice::ByItself: break;
    }
    return {};
}

OwnPage::Action UpdatesPage::press(Key key) {
    if (key != Key::Ok || keys().empty()) return {};
    const auto rows = choices();
    return [choose = choose_, choice = page_.cursor < rows.size() ? rows[page_.cursor].first : UpdateChoice::ByItself] { choose(choice); };
}

}  // namespace rb
#endif
