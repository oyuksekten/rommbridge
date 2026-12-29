#include "psp_text.hpp"

#ifdef RB_PSP
#include "app_text.hpp"
#include "place_names.hpp"
#include "text.hpp"

#include <algorithm>
#include <utility>

namespace rb {
namespace {

std::string with_time(uint64_t seconds, const char* about) {
    if (seconds < 60) return "less than a minute";
    const uint64_t minutes = (seconds + 30) / 60, hours = minutes / 60;
    if (hours == 0) return about + std::to_string(minutes) + " min";
    return about + std::to_string(hours) + " h" + (minutes % 60 > 0 ? " " + std::to_string(minutes % 60) + " min" : "");
}

// Its percentage, and that a wait or a pause costs nothing of it.
std::string kept_text(const Item& item) {
    const bool internal = !item.place.files.empty() && item.place.files[0].second.folder.starts_with("ef0:");
    return std::to_string(percent(item.done, item.total)) + (internal ? "% is safe" : "% is safe on the stick");
}
std::string percent_text(const Item& item) { return std::to_string(percent(item.done, item.total)) + "%"; }

std::string attention_text(const Item& item) {
    std::string reason = item.reason;
    // "RomM" keeps its capital, and so does a word in capitals.
    if (reason.size() > 1 && !reason.starts_with("RomM") && lower(reason[1]) == reason[1]) reason[0] = lower(reason[0]);
    if (item.reason == notEnoughSpace) reason += ", needs " + size_text(bytes_needed(item));
    return "Needs attention: " + reason;
}

uint64_t left_of(const Item& item) { return item.total > item.done ? item.total - item.done : 0; }

}  // namespace

std::string about_time(uint64_t bytes, uint64_t bytesPerSecond) {
    return with_time(bytes / std::max<uint64_t>(bytesPerSecond, 1), "about ");
}

std::string folder_text(std::string_view path) {
    std::string text;
    for (const char c : path.substr(std::min(path.find('/'), path.size() - 1) + 1)) text += c == '/' ? " / " : std::string(1, c);
    return text;
}

std::string first_sentence(std::string_view text) {
    const std::string_view first = text.substr(0, text.find(". "));
    return std::string(first.substr(0, first.size() - (first.ends_with('.') ? 1 : 0)));
}

std::string name_with_console(const Item& item) {
    const bool retro = !zip_endings(item.rom.platformSlug).empty();
    return item_name(item) + (retro && !item.rom.console.empty() ? " (" + item.rom.console + ")" : "");
}

std::string state_text(const Item& item, bool next, const Progress& progress) {
    switch (item.state) {
        case State::Waiting:
            if (progress.held) return item.done > 0 ? "Stopped, " + kept_text(item) : next ? "Next" : "Waiting";
            if (!item.reason.empty()) return item.reason;
            if (item.done > 0) return "Waiting, " + kept_text(item);
            return next ? "Next" : "Waiting";
        case State::Downloading:
            if (progress.stalled) return percent_text(item) + ", waiting for the server";
            return percent_text(item) + (progress.speed > 0 ? ", " + with_time(left_of(item) / progress.speed, "") + " left" : "");
        case State::Checking:
        case State::Unpacking: return item_state(item);
        case State::Paused: return item.done > 0 ? "Paused, " + kept_text(item) : "Paused";
        case State::Ready:
            return (item.sizeOnly ? "Ready, only the size was checked. " : "Ready. ") + first_sentence(item.place.whenReady);
        case State::NeedsAttention: return attention_text(item);
    }
    return "";
}

std::string short_state(const Item& item) {
    switch (item.state) {
        case State::Downloading: return percent_text(item);
        case State::Checking: return "Checking";
        case State::Unpacking: return "Unpacking";
        case State::Paused: return "Paused";
        default: return item_state(item);
    }
}

std::vector<Row> download_rows(const std::vector<Item>& items, const Progress& progress) {
    std::vector<Row> rows;
    // The first one that waits is next. When it is here in part it says that, so the one after it is next then.
    const bool working = std::ranges::any_of(items, [](const Item& item) {
        return item.state == State::Downloading || item.state == State::Checking || item.state == State::Unpacking;
    });
    bool next = true, first = !working;
    for (const Item& item : items) {
        Row row = item_row(item, 0);  // for the percent
        row.text = name_with_console(item);
        row.before.clear();
        row.detail = progress_size(item);
        row.note = state_text(item, next && item.state == State::Waiting, progress);
        row.steady = false;
        if (item.state == State::Waiting) next = next && std::exchange(first, false) && item.done > 0;
        if (item.state == State::Ready) row.tone = Tone::Good;
        if (item.state == State::NeedsAttention) row.tone = Tone::Warning;
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string downloads_text(const std::vector<Item>& items, const Progress& progress) {
    const bool onItsWay = std::ranges::contains(items, State::Downloading, &Item::state);
    if (onItsWay && progress.speed > 0 && !progress.stalled) {
        uint64_t bytes = 0;
        for (const Item& item : items)
            if (unfinished(item) && item.state != State::Paused) bytes += left_of(item);
        return decimals(rounded(progress.speed, 100, 20), 2) + " MB/s, " + about_time(bytes, progress.speed) + " left";
    }
    std::string text = queue_text(items);
    const size_t left = to_go(items);
    if (left == 0) return text;
    // What is left comes first, and then only what isn't ready.
    std::vector<Item> others;
    std::ranges::copy_if(items, std::back_inserter(others), [](const Item& item) {
        return item.state == State::Paused || item.state == State::NeedsAttention;
    });
    text = queue_text(others);
    return std::to_string(left) + " left" + (text.empty() ? "" : ", " + text);
}

std::vector<Row> summary_rows_psp(const BatchPlan& plan, const std::vector<std::string>& queued, uint64_t bytesPerSecond) {
    std::vector<Row> rows;
    const auto heading = [&](std::string text, bool any) {
        if (any) rows.push_back({.text = std::move(text), .kind = RowKind::Heading});
    };
    const auto small = [](const Item& item) { return item.total < smallBytes; };
    if (!plan.start.empty())
        rows.push_back({.text = "Download " + games_text(plan.start.size()),
                        .detail = size_text(plan.bytes) + ", " + about_time(plan.bytes, bytesPerSecond),
                        .kind = RowKind::Button,
                        .icon = RowIcon::Download});
    const auto smallOnes = static_cast<size_t>(std::ranges::count_if(plan.start, small));
    const bool both = smallOnes > 0 && smallOnes < plan.start.size();
    std::string first = std::to_string(smallOnes) + (smallOnes == 1 ? " small game first, then:" : " small games first, then:");
    heading(both ? std::move(first) : "Will be downloaded", !plan.start.empty());
    for (const Item& item : plan.start)
        if (!both || !small(item)) rows.push_back({item_name(item), size_text(item.total)});
    // The rest is as on the PS3.
    BatchPlan others;
    others.existing = plan.existing;
    others.unsupported = plan.unsupported;
    others.nameClash = plan.nameClash;
    std::ranges::move(summary_rows(others, queued), std::back_inserter(rows));
    return rows;
}

std::string not_selected_text(size_t consoles, size_t unread) {
    std::string text;
    if (consoles == 1) text = "1 game is left out: this PSP can't use its console.";
    if (consoles > 1) text = std::to_string(consoles) + " games are left out: this PSP can't use their consoles.";
    if (unread > 0) text += (text.empty() ? "" : " ") + games_text(unread) + " couldn't be read.";
    return text;
}
std::string left_out_text(const std::vector<std::string>& unread, const std::vector<std::string>& gone, const std::string& more) {
    if (!more.empty()) {
        const std::string others = left_out_text(unread, gone);
        return others + (others.empty() ? "" : " ") + more;
    }
    const size_t all = unread.size() + gone.size();
    if (all == 0) return "";
    if (all == 1) return unread.empty() ? "Left out, no longer on the server: " + gone[0] : "Left out, couldn't be checked: " + unread[0];
    const std::string left = std::to_string(all) + " games are left out: ";
    if (gone.empty()) return left + "they couldn't be checked.";
    if (unread.empty()) return left + "they are no longer on the server.";
    return left + std::to_string(unread.size()) + " couldn't be checked, " + std::to_string(gone.size()) + (gone.size() == 1 ? " is" : " are") +
           " no longer on the server.";
}

std::vector<Row> left_out_rows(const std::vector<std::string>& unread, const std::vector<std::string>& gone) {
    std::vector<Row> rows;
    for (const auto& [text, names] : {std::pair("Couldn't be checked, try again later", &unread), std::pair("No longer on the server", &gone)}) {
        if (!names->empty()) rows.push_back({.text = text, .kind = RowKind::Heading});
        for (const std::string& name : *names) rows.push_back({name});
    }
    return rows;
}

std::string names_text(const std::vector<std::string>& names, size_t longest) {
    std::string text;
    size_t shown = 0;
    for (const std::string& name : names) {
        if (shown > 0 && text.size() + 2 + name.size() > longest) break;
        text += (shown > 0 ? ", " : "") + name;
        ++shown;
    }
    return shown < names.size() ? text + " and " + std::to_string(names.size() - shown) + " more" : text;
}

}  // namespace rb
#endif
