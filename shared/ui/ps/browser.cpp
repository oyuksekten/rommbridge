#include "browser.hpp"
#include <algorithm>

namespace rb::tv {
using Button = preview::Key;

bool Browser::start(const preview::Screens& screens) {
    if (active_ || screens.page() != preview::Page::Settings || screens.in_menu() || screens.row() ||
        screens.card() != preview::Card::None || !screens.can_pair()) return false;
    // Copy from static storage so resetting four panels needs no Browser-sized stack temporary.
    static constexpr Browser empty{};
    *this = empty;
    active_ = true;
    panel_.title = "Pair with RomM";
    panel_.who = screens.server().host;
    submit({Action::Start, screens.server(), screens.consoles() == 2});
    return true;
}

void Browser::submit(Request request) {
    request_ = request;
    queued_ = true;
    if (request.action != Action::Poll) panel_.message =
        request.action == Action::Disconnect ? "Disconnecting..." : "Contacting RomM...";
}

bool Browser::take(Request& request, uint64_t now) {
    if (!queued_) return false;
    if (request_.action == Action::Start) started_ = now;
    request = request_;
    queued_ = false;
    sent_ = true;
    return true;
}

void Browser::end(const char* message) {
    // Copy from static storage so resetting four panels needs no Browser-sized stack temporary.
    static constexpr Browser empty{};
    *this = empty;
    if (!message) return;
    active_ = true;
    panel_.title = "RomM server";
    panel_.message = message;
    panel_.hint(Key::Back, "Settings");
}

void Browser::leave() {
    cancelling_ = true;
    panel_ = {};
    panel_.title = "RomM server";
    panel_.message = "Disconnecting...";
    if (!sent_) submit({Action::Disconnect});
}

void Browser::home() {
    panel_ = home_;
    query_ = {};
    query_.order = order_;
    list_ = {};
}

void Browser::hints() {
    panel_.keys.count = 0;
    panel_.grid = grid_;
    panel_.order = query_.order;
    panel_.hint(Key::Back, "Home");
    panel_.hint(Key::Search, "Search");
    panel_.hint(Key::Sort, "Sort");
    if (panel_.starts.size() > 1) panel_.hint(Key::NextLetter, "Letter");
    if (panel_.total > 8) panel_.hint(Key::Next, "Page");
    if (panel_.cursor >= 0) {
        panel_.hint(Key::ChangeView, grid_ ? "List" : "Grid");
        panel_.hint(Key::Ok, "Open");
    }
}

void Browser::browse(Query query) {
    Request job{Action::List};
    job.query = query;
    submit(job);
}

void Browser::files(int first) {
    const auto& page = panel_.kind == Kind::Game ? list_ : panel_;
    const auto& entry = page.cells[page.cursor];
    Request job{Action::Details};
    job.game = entry.id;
    job.firstFile = first;
    job.query = query_;
    if (std::string_view(entry.console) == "PS4") job.query.ps5 = 0;
    else job.query.ps4 = 0;
    submit(job);
}

bool Browser::tick(uint64_t now) {
    if (!active_ || panel_.kind != Kind::Pairing) return false;
    if (now >= expires_) {
        expired_ = true;
        leave();
        panel_.message = "The code expired.";
        return true;
    }
    if (!busy() && now >= nextPoll_) {
        submit({Action::Poll});
        return true;
    }
    return false;
}

void Browser::worker_failed() {
    // No worker is running. Keep the signed-in session available for a disconnect retry.
    sent_ = queued_ = false;
    if (request_.action == Action::Start) return end("Could not start pairing.");
    if (request_.action == Action::Disconnect) {
        panel_.message = "Could not start sign-out. Press Cross to retry.";
        return;
    }
    if (request_.action == Action::Poll) nextPoll_ += interval_;
    panel_.message = "Could not start the network request.";
}

void Browser::accept(const Answer& reply, uint64_t now) {
    if (!sent_) return;
    sent_ = false;
    const auto action = request_.action;
    if (action == Action::Disconnect) {
        if (reply.result != Result::Ok) return end("Local session cleared. Revoke this device in RomM.");
        return end(expired_ ? "The code expired. Pair again." : nullptr);
    }
    if (reply.result == Result::RevokeFailed) return end("Check this device in RomM and revoke its access.");
    if (cancelling_) return submit({Action::Disconnect});
    if (reply.result == Result::SignedOut) return end("RomM signed you out. Pair again.");
    if (action == Action::Start || action == Action::Poll) {
        if (reply.result == Result::DeviceUnavailable) return end("Could not create a device ID. Press Circle to return.");
        if (reply.result == Result::Denied) return end("Pairing was declined.");
        if (reply.result == Result::Expired) return end("The code expired. Pair again.");
        if (action == Action::Poll && (reply.result == Result::Pending || reply.result == Result::Slow ||
                                      reply.result == Result::Offline)) {
            if (reply.result == Result::Slow) interval_ += 5;
            nextPoll_ = now + interval_;
            panel_.message = reply.result == Result::Offline ? "Waiting for the server" : "Waiting for approval";
            return;
        }
        if (reply.result != Result::Ok) return end("Could not pair with this RomM server.");
        if (action == Action::Start) {
            interval_ = reply.interval;
            expires_ = started_ + reply.expires;
            nextPoll_ = now + interval_;
            panel_ = reply.panel;
            return;
        }
        if (now >= expires_) { expired_ = true; return leave(); }
        signedIn_ = true;
        panel_ = {};
        panel_.title = "Your consoles";
        panel_.hint(Key::Back, "Disconnect");
        panel_.hint(Key::Ok, "Retry");
        return submit({Action::Shelves});
    }

    if (reply.result != Result::Ok) {
        panel_.message = reply.result == Result::Retry ? "Could not reach RomM. Try again." : "Could not read this page.";
        return;
    }
    if (action == Action::Shelves) {
        const int selected = home_.cursor >= 0 && home_.cursor < home_.tiles.size()
            ? home_.tiles[home_.cursor].id : -1;
        home_ = reply.panel;
        for (int i = 0; i < home_.tiles.size(); ++i)
            if (home_.tiles[i].id == selected) home_.cursor = i;
        home_.hint(Key::Back, "Disconnect");
        if (home_.tiles.empty()) home_.hint(Key::Ok, "Refresh");
        else {
            home_.hint(Key::Select, "Refresh");
            home_.hint(Key::Search, "Search all");
            home_.hint(Key::Ok, "Open");
        }
        return home();
    }
    if (action == Action::List) {
        panel_ = reply.panel;
        query_ = request_.query;
        if (panel_.title.empty()) panel_.title = home_.tiles[home_.cursor].name.c_str();
        order_ = query_.order;
        if (!panel_.cells.empty()) panel_.cursor = std::min(query_.focus, panel_.cells.size() - 1);
        query_.focus = 0;
        hints();
    } else if (action == Action::Details) {
        if (panel_.kind == Kind::Library) {
            list_ = panel_;
            list_.message = {};
        }
        panel_ = reply.panel;
    }
}

bool Browser::submit_text(std::string_view text) {
    if (!panel_.keyboard || text.size() >= sizeof draft_) return false;
    for (char c : text) if (c < 32 || c > 126) return false;
    std::fill_n(draft_, sizeof draft_, 0);
    std::copy(text.begin(), text.end(), draft_);
    press(Button::Options);
    return !panel_.keyboard;
}

void Browser::press(Button button) {
    if (!active_) return;
    if (cancelling_) {
        if (!busy() && button == Button::Cross) submit({Action::Disconnect});
        return;
    }
    if (busy()) {
        if (button == Button::Circle && !signedIn_) leave();
        return;
    }
    if (!signedIn_) {
        if (button == Button::Circle) {
            if (panel_.kind == Kind::Pairing) leave();
            else end(nullptr);
        }
        return;
    }
    if (confirm_) {
        if (button == Button::Square) return leave();
        if (button == Button::Circle || button == Button::Cross) {
            confirm_ = false;
            panel_ = beforeConfirm_;
        }
        return;
    }
    if (panel_.sorting >= 0) {
        int& row = panel_.sorting;
        if (button == Button::Up && row) --row;
        if (button == Button::Down && row + 1 < int(std::size(orders))) ++row;
        if (button == Button::Circle) row = -1;
        if (button == Button::Cross) {
            auto q = query_;
            q.order = row;
            row = -1;
            if (q.order != query_.order) {
                q.offset = 0;
                browse(q);
            }
        }
        return;
    }
    if (panel_.keyboard) {
        if (button == Button::Circle) panel_.keyboard.reset();
        else if (button == Button::Options) {
            panel_.keyboard.reset();
            Query q = query_;
            if (panel_.kind == Kind::Home) {
                if (!*draft_) return;
                for (const auto& tile : home_.tiles) (tile.ps5 ? q.ps5 : q.ps4) = tile.id;
            }
            if (!*draft_ && q.ps4 && q.ps5) return home();
            q.offset = 0;
            std::memcpy(q.search, draft_, sizeof draft_);
            browse(q);
        } else preview::edit_search(button, draft_, option_);
        return;
    }
    if (button == Button::Circle) {
        if (panel_.kind == Kind::Game) panel_ = list_;
        else if (panel_.kind == Kind::Library) home();
        else {
            beforeConfirm_ = panel_;
            confirm_ = true;
            panel_ = {};
            panel_.title = "Disconnect from RomM?";
            panel_.message = "This ends your session. You can pair again in Settings.";
            panel_.hint(Key::Back, "Cancel");
            panel_.hint(Key::Select, "Disconnect");
        }
        return;
    }
    if (panel_.kind == Kind::Rows || (panel_.kind == Kind::Home && panel_.tiles.empty())) {
        if (button == Button::Cross) submit({Action::Shelves});
        return;
    }
    if (button == Button::Triangle && (panel_.kind == Kind::Home || panel_.kind == Kind::Library)) {
        option_ = 0;
        std::memcpy(draft_, query_.search, sizeof draft_);
        panel_.keyboard = KeyboardTitle{panel_.kind == Kind::Home || (query_.ps4 && query_.ps5) ? "Search all" : "Search"};
        return;
    }
    auto& cursor = panel_.cursor;
    if (panel_.kind == Kind::Home) {
        if (button == Button::Square) return submit({Action::Shelves});
        if (button == Button::Left && cursor > 0) --cursor;
        if (button == Button::Right && cursor + 1 < panel_.tiles.size()) ++cursor;
        home_.cursor = cursor;
        if (button == Button::Cross) {
            Query q;
            q.order = order_;
            const auto& shelf = panel_.tiles[cursor];
            (shelf.ps5 ? q.ps5 : q.ps4) = shelf.id;
            return browse(q);
        }
    } else if (panel_.kind == Kind::Library || panel_.kind == Kind::Game) {
        const bool game = panel_.kind == Kind::Game;
        const int count = game ? panel_.rows.size() : panel_.cells.size();
        if (!game && button == Button::View) {
            grid_ = !grid_;
            return hints();
        }
        const auto jump = [&](int absolute) {
            if (absolute < 0 || absolute >= panel_.total) return;
            auto q = query_;
            q.offset = absolute / 8 * 8;
            q.focus = absolute % 8;
            if (q.offset == panel_.first) cursor = q.focus;
            else browse(q);
        };
        if (!game && (button == Button::L2 || button == Button::R2)) {
            const int here = panel_.first + cursor;
            int target = -1;
            for (int first : panel_.starts) {
                if (button == Button::L2 && first < here) target = first;
                if (button == Button::R2 && first > here) { target = first; break; }
            }
            return jump(target);
        }
        if (!game && cursor >= 0) {
            const int here = panel_.first + cursor, step = grid_ ? 4 : 1;
            if (grid_ && button == Button::Left) return jump(here - 1);
            if (grid_ && button == Button::Right && here < panel_.total - 1) return jump(here + 1);
            if (button == Button::Up) return jump(here - step);
            if (button == Button::Down && here / step < (panel_.total - 1) / step)
                return jump(here + std::min(step, panel_.total - 1 - here));
        }
        if (game && button == Button::Up && cursor > 0) --cursor;
        if (game && button == Button::Down && cursor + 1 < count) ++cursor;
        if ((button == Button::L1 && panel_.first) || (button == Button::R1 && panel_.total - panel_.first > 8)) {
            const int first = panel_.first + (button == Button::R1 ? 8 : -8);
            if (game) return files(first);
            auto q = query_;
            q.offset = first;
            return browse(q);
        }
        if (!game && button == Button::Sort) {
            panel_.sorting = query_.order;
            return;
        }
        if (!game && button == Button::Cross && cursor >= 0) files(0);
    }
}
}  // namespace rb::tv
