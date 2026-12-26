#include "preview.hpp"

#include <algorithm>
#include <cstring>

namespace rb::preview {

int Screens::rows() const {
    switch (page_) {
        case Page::Home: return consoles_;
        case Page::Library: return matches_;
        case Page::Downloads: return count_;
        case Page::Installed: return std::count(installed_, installed_ + sampleCount, true);
        case Page::Settings: return method_ == Method::Stream ? 2 : 3;
    }
    return 0;
}

int Screens::installed_game(int index) const {
    for (int i = 0; i < sampleCount; ++i)
        if (installed_[i] && !index--) return i;
    return -1;
}

int Screens::selected_count() const { return std::count(selected_, selected_ + sampleCount, true); }

unsigned Screens::selected_size() const {
    unsigned total = 0;
    for (int i = 0; i < sampleCount; ++i)
        if (selected_[i]) total += for_game(i).size();
    return total;
}

int Screens::queued(int id) const {
    for (int i = 0; i < count_; ++i)
        if (queue_[i].game == id) return i;
    return -1;
}

Choice Screens::for_game(int id) const {
    const int index = queued(id);
    if (index >= 0) return queue_[index];
    if (installed_[id]) return finished_[id];
    return {id, method_, method_ == Method::SaveFirst && keep_};
}

void Screens::add(int id) {
    if (queued(id) >= 0 || installed_[id]) return;
    queue_[count_] = details_ == id ? edit_ : for_game(id);
    ++count_;
    selected_[id] = false;
}

int Screens::running() const {
    for (int i = 0; i < count_; ++i)
        if (!queue_[i].paused && !queue_[i].done()) return i;
    return -1;
}

void Screens::advance(unsigned seconds) {
    while (seconds) {
        const int i = running();
        if (i < 0) break;
        auto& entry = queue_[i];
        const unsigned used = std::min(seconds, entry.duration() - entry.elapsed);
        entry.elapsed += used;
        seconds -= used;
        if (entry.done()) {
            // Keep the same title focused when a new one sorts before it.
            if (page_ == Page::Installed && rows() && entry.game < installed_game(row_)) ++row_;
            installed_[entry.game] = true;
            finished_[entry.game] = entry;
        }
    }
}

void Screens::open(Page page) {
    page_ = page;
    menu_ = false;
    row_ = page == Page::Home ? console_ : 0;
    details_ = -1;
    card_ = Card::None;
    menuRow_ = 0;
    for (int i = 0; i < 4; ++i)
        if (pages[i] == page) menuRow_ = i;
}

void Screens::filter() {
    row_ = matches_ = 0;
    const int start = all_ ? 0 : console_ * perConsole;
    const int end = all_ ? consoles_ * perConsole : start + perConsole;
    for (int i = start; i < end; ++i) {
        const auto title = std::string_view(samples[i].title);
        const auto upper = [](char ch) { return ch >= 'a' && ch <= 'z' ? char(ch - 'a' + 'A') : ch; };
        if (*query_ && std::search(title.begin(), title.end(), query_, query_ + std::strlen(query_),
                                  [&](char a, char b) { return upper(a) == b; }) == title.end()) continue;
        int j = matches_++;
        while (j && std::string_view(samples[results_[j - 1]].title) > title) {
            results_[j] = results_[j - 1];
            --j;
        }
        results_[j] = i;
    }
    if (reverse_) std::reverse(results_, results_ + matches_);
}

void Screens::library(bool all) {
    open(Page::Library);
    all_ = all;
    query_[0] = 0;
    filter();
}

bool Screens::submit_text(std::string_view text) {
    const bool host = card_ == Card::Server;
    if (!host && card_ != Card::Search) return false;
    if (host) {
        // Suggestions and pasted URLs can carry surrounding spaces.
        while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
        while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
        constexpr std::string_view scheme = "https://";
        if (text.size() >= scheme.size() &&
            std::equal(scheme.begin(), scheme.end(), text.begin(), [](char a, char b) {
                return a == (b >= 'A' && b <= 'Z' ? b + ('a' - 'A') : b);
            })) text.remove_prefix(scheme.size());
        if (text.ends_with('/')) text.remove_suffix(1);
        if (text.size() > ServerAddress::capacity || text.find_first_of("/@?#") != text.npos) {
            editor_.invalid = true;
            return false;
        }
    } else if (text.size() >= sizeof draft_) return false;
    for (char c : text) if (c < 32 || c > 126) return false;
    char* out = host ? editor_.draft.host : draft_;
    for (char c : text) {
        if (host && c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (!host && c >= 'a' && c <= 'z') c -= 'a' - 'A';
        *out++ = c;
    }
    *out = 0;
    press(Key::Options);
    return card_ == Card::None;
}

void Screens::search(Key key) {
    if (key == Key::Circle) {
        card_ = Card::None;
        return;
    }
    if (key == Key::Options) {
        if (page_ == Page::Home) library(true);
        std::memcpy(query_, draft_, sizeof query_);
        filter();
        card_ = Card::None;
        return;
    }
    edit_search(key, draft_, option_);
}

void Screens::action(Key key) {
    if (key == Key::Circle) card_ = Card::None;
    if (key == Key::Up && option_) --option_;
    if (key == Key::Down && option_ < (card_ == Card::Remove ? 1 : 2)) ++option_;
    if (key != Key::Cross) return;
    if (card_ == Card::Actions && option_ == 1) {
        details_ = queue_[row_].game;
        edit_ = queue_[row_];
        field_ = 0;
        card_ = Card::None;
        return;
    }
    if (card_ == Card::Actions && option_ == 2) {
        card_ = Card::Remove;
        option_ = 0;  // Cancel has focus first.
        return;
    }
    if (card_ == Card::Remove && option_ == 1) {
        for (int i = row_ + 1; i < count_; ++i) queue_[i - 1] = queue_[i];
        --count_;
        row_ = std::max(0, std::min(row_, count_ - 1));
    } else if (card_ == Card::Actions && !queue_[row_].done()) {
        queue_[row_].paused = !queue_[row_].paused;
    }
    card_ = Card::None;
}

bool Screens::take_check(ServerAddress& target) {
    if (check_.state != CheckState::Queued) return false;
    target = server_;
    check_.state = CheckState::Checking;
    return true;
}

void Screens::checked(CheckResult result) {
    if (check_.state == CheckState::Checking) check_ = result;
}

void Screens::edit_server(Key key) {
    int& at = editor_.key;
    if (key == Key::Circle) {
        card_ = Card::None;
        editor_ = {};
    } else if (key == Key::Options) {
        if (!ServerAddress::valid(editor_.draft.host)) {
            editor_.invalid = true;
            return;
        }
        server_ = editor_.draft;
        editor_ = {};
        check_ = {CheckState::Queued};
        card_ = Card::None;
    } else if (key == Key::Square) editor_.erase();
    else if (key == Key::Cross) editor_.type();
    else if (key == Key::Left && at % 10) --at;
    else if (key == Key::Right && at % 10 != 9) ++at;
    else if (key == Key::Up && at >= 10) at -= 10;
    else if (key == Key::Down && at < 30) at += 10;
}

void Screens::press(Key key) {
    if (card_ == Card::Server) edit_server(key);
    else if (card_ == Card::Search) search(key);
    else if (card_ != Card::None) action(key);
    else if (key == Key::Options) {
        if (page_ == Page::Library && details_ < 0 && !menu_)
            for (int i = 0; i < sampleCount; ++i)
                if (selected_[i]) add(i);
        open(Page::Downloads);
    } else if (menu_) {
        if (key == Key::Circle) {
            open(Page::Home);
        } else if (key == Key::Down && menuRow_ < 3) ++menuRow_;
        else if (key == Key::Up && menuRow_) --menuRow_;
        else if (key == Key::Right || key == Key::Cross) open(pages[menuRow_]);
    } else if (details_ >= 0) {
        if (key == Key::Circle) details_ = -1;
        else if (queued(details_) < 0 && !installed_[details_]) {
            if (key == Key::Down && field_ < 2) ++field_;
            if (key == Key::Up && field_) --field_;
            if (key == Key::Cross || (key == Key::Square && field_)) {
                if (field_ == 1) edit_.update = !edit_.update;
                else if (field_ == 2) edit_.extra = !edit_.extra;
                else {
                    add(details_);
                    details_ = -1;
                }
            }
        }
    } else if (key == Key::Circle) {
        if (page_ == Page::Library) open(Page::Home);
        else menu_ = true;
    } else if (key == Key::Triangle && (page_ == Page::Home || page_ == Page::Library)) {
        card_ = Card::Search;
        option_ = 0;
        std::memset(draft_, 0, sizeof draft_);
    } else if (page_ == Page::Home) {
        if (key == Key::Left && row_ == 0) menu_ = true;
        else if (key == Key::Left) --row_;
        if (key == Key::Right && row_ + 1 < consoles_) ++row_;
        console_ = row_;
        if (key == Key::Cross) library(false);
    } else if (page_ == Page::Library) {
        const int cols = list_ ? 1 : 5;
        if (key == Key::View) list_ = !list_;
        if (key == Key::Sort) {
            reverse_ = !reverse_;
            std::reverse(results_, results_ + matches_);
            if (matches_) row_ = matches_ - 1 - row_;
        }
        if (!matches_) return;
        if (key == Key::Left && row_ % cols) --row_;
        if (key == Key::Right && row_ % cols != cols - 1 && row_ + 1 < matches_) ++row_;
        if (key == Key::Up && row_ >= cols) row_ -= cols;
        if (key == Key::Down && (row_ / cols + 1) * cols < matches_) row_ = std::min(matches_ - 1, row_ + cols);
        const int page = list_ ? 8 : 10;
        if (key == Key::L1) row_ = std::max(0, row_ - page);
        if (key == Key::R1) row_ = std::min(matches_ - 1, row_ + page);
        if (key == Key::L2 || key == Key::R2) {
            const int step = key == Key::L2 ? -1 : 1;
            const char initial = samples[current()].title[0];
            int at = row_ + step;
            while (at >= 0 && at < matches_ && samples[game(at)].title[0] == initial) at += step;
            if (at >= 0 && at < matches_) row_ = at;
        }
        const int id = current();
        if (key == Key::Square && queued(id) < 0 && !installed_[id]) selected_[id] = !selected_[id];
        if (key == Key::Cross) {
            details_ = id;
            edit_ = for_game(id);
            field_ = 0;
        }
    } else {
        if (key == Key::Left) menu_ = true;
        if (key == Key::Up && row_) --row_;
        if (key == Key::Down && row_ + 1 < rows()) ++row_;
        if (page_ == Page::Settings && key == Key::Cross) {
            if (row_ == 0) {
                if (!checking()) {
                    editor_ = {};
                    editor_.draft = server_;
                    card_ = Card::Server;
                }
            } else if (row_ == 1) method_ = method_ == Method::Stream ? Method::SaveFirst : Method::Stream;
            else keep_ = !keep_;
        }
        if (page_ == Page::Downloads && count_) {
            if (key == Key::Triangle) {
                card_ = Card::Actions;
                option_ = 0;
            }
            if (key == Key::Cross && !queue_[row_].done()) queue_[row_].paused = !queue_[row_].paused;
            if (key == Key::Square) {
                const bool pause = running() >= 0;
                for (int i = 0; i < count_; ++i)
                    if (!queue_[i].done()) queue_[i].paused = pause;
            }
        }
        if (page_ == Page::Installed && rows() && key == Key::Cross) {
            details_ = installed_game(row_);
            edit_ = for_game(details_);
            field_ = 0;
        }
    }
}

}  // namespace rb::preview
