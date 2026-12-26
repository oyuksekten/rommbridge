// Only for the PS3: a PSP has other texts, and little memory.
#ifndef RB_PSP
#include "job_time.hpp"

#include "text.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr uint64_t surelyMeasured = 10;  // seconds that a step takes at least until its speed counts
constexpr uint64_t longestGap = 5;       // seconds between two looks. After more of them the clock was set, or nobody looked
constexpr uint64_t longestTime = 100 * 60 * 60;  // seconds. More only means that the speed says nothing

struct Bytes {
    uint64_t download = 0, check = 0, unpack = 0;
};

Bytes all_of(const Placement& placed) {
    Bytes all;
    for (const auto& [file, place] : placed.files) {
        all.download += file.size;
        all.check += file.size;
        if (is_unpacked(place)) all.unpack += file.size;
    }
    return all;
}
bool sizes_known(const Placement& placed) {
    return !placed.files.empty() && std::ranges::none_of(placed.files, [](const auto& file) { return file.first.size == 0; });
}

// What of it is left to do.
Bytes rest_of(const Item& item) {
    if (item.state == State::Ready) return {};
    Bytes rest = all_of(item.place);
    if (item.state == State::Unpacking) {
        const double done = item.unpackWork == 0 ? 0 : static_cast<double>(std::min(item.checked, item.unpackWork)) / static_cast<double>(item.unpackWork);
        return {.unpack = static_cast<uint64_t>(static_cast<double>(rest.unpack) * (1 - done))};
    }
    rest.download = rest.check = 0;
    const auto& files = item.place.files;
    const auto have = [&](size_t i) { return i < item.fileDone.size() ? std::min(item.fileDone[i], files[i].first.size) : 0; };
    // A whole file has been checked too, except perhaps the current one. When that isn't known, it is the last whole one.
    size_t unsure = item.file >= 0 ? static_cast<size_t>(item.file) : 0;
    if (item.file < 0)
        for (size_t i = 0; i < files.size(); ++i)
            if (have(i) == files[i].first.size) unsure = i;
    for (size_t i = 0; i < files.size(); ++i) {
        const uint64_t size = files[i].first.size;
        rest.download += size - have(i);
        if (have(i) == size && i != unsure) continue;
        rest.check += item.state == State::Checking && i == unsure ? size - std::min(item.checked, size) : size;
    }
    return rest;
}

// No value when there is something to do at an unknown speed.
std::optional<uint64_t> seconds(uint64_t bytes, uint64_t speed) {
    if (bytes == 0) return 0;
    if (speed == 0) return {};
    return bytes / speed;
}
std::optional<JobSeconds> seconds(const Bytes& bytes, const Speeds& speeds) {
    const auto download = seconds(bytes.download, speeds.download), check = seconds(bytes.check, speeds.check),
               unpack = seconds(bytes.unpack, speeds.unpack);
    if (!download || !check || !unpack) return {};
    return JobSeconds{*download, *check, *unpack};
}

bool on_its_way(const Item& item) {
    return item.state == State::Downloading || item.state == State::Checking || item.state == State::Unpacking;
}

}  // namespace

std::string speeds_text(const Speeds& speeds) {
    return "download " + std::to_string(speeds.download) + "\ncheck " + std::to_string(speeds.check) + "\nunpack " +
           std::to_string(speeds.unpack) + "\n";
}

Speeds read_speeds(std::string_view text) {
    Speeds speeds;
    std::string_view rest = text;
    for (uint64_t* speed : {&speeds.download, &speeds.check, &speeds.unpack}) {
        const auto [line, after] = split(rest, '\n');
        const auto value = number<uint64_t>(split(line, ' ').second.value_or(""));
        if (!value || !after) return {};
        *speed = *value;
        rest = *after;
    }
    return speeds_text(speeds) == text ? speeds : Speeds{};
}

std::optional<JobSeconds> expected(const Placement& placed, const Speeds& speeds) {
    if (!sizes_known(placed)) return {};
    const auto time = seconds(all_of(placed), speeds);
    return time && time->all() < longestTime ? time : std::nullopt;
}

int WholeJob::percent(const Item& item, const Speeds& speeds) {
    if (item.state == State::Ready) return 100;
    const Bytes all = all_of(item.place), rest = rest_of(item);
    const bool known = seconds(all, speeds).has_value();
    const auto weight = [&](const Bytes& bytes) {
        const auto part = [&](uint64_t size, uint64_t speed) {
            return size == 0 ? 0 : static_cast<double>(size) / static_cast<double>(known ? speed : 1);
        };
        return part(bytes.download, speeds.download) + part(bytes.check, speeds.check) + part(bytes.unpack, speeds.unpack);
    };
    int& shown = shown_[item.id];
    const double whole = weight(all);
    if (whole > 0) shown = std::max(shown, std::min(99, static_cast<int>(100 * (whole - weight(rest)) / whole)));
    return shown;
}

std::optional<uint64_t> WholeJob::left(const Item& item, const Speeds& speeds, uint64_t speedNow) const {
    if (!sizes_known(item.place)) return {};
    Bytes rest = rest_of(item);
    Speeds now = speeds;
    if (speedNow > 0) {
        if (item.state == State::Downloading) now.download = speedNow;
        if (item.state == State::Checking) now.check = speedNow;
        if (item.state == State::Unpacking && item.unpackWork > 0) {
            rest.unpack = item.unpackWork - std::min(item.checked, item.unpackWork);
            now.unpack = speedNow;
        }
    }
    const auto time = seconds(rest, now);
    return time && time->all() < longestTime ? std::optional(time->all()) : std::nullopt;
}

void WholeJob::keep_only(const std::vector<Item>& items) {
    std::erase_if(shown_, [&](const auto& one) {
        const auto item = std::ranges::find(items, one.first, &Item::id);
        return item == items.end() || item->state == State::Ready;
    });
}

bool StepTimer::look(const std::vector<Item>& items, uint64_t second, Speeds& speeds) {
    const auto now = std::ranges::find_if(items, on_its_way);
    const bool running = now != items.end();
    const bool unpacking = running && now->state == State::Unpacking;
    const size_t file = running && now->file >= 0 ? static_cast<size_t>(now->file) : 0;
    const uint64_t bytes = !running                             ? 0
                           : now->state != State::Downloading   ? now->checked
                           : file < now->fileDone.size()        ? now->fileDone[file]
                                                                : 0;
    if (running && now->id == id_ && now->state == state_ && (unpacking || now->file == file_) && bytes >= last_ &&
        second >= seen_ && second - seen_ <= longestGap) {
        if (now->silent > 0) begun_ += second - seen_;  // the server's time, not the speed's
        seen_ = second;
        last_ = bytes;
        return false;
    }

    bool changed = false;
    if (!id_.empty() && seen_ >= begun_ + surelyMeasured && last_ > first_) {
        // Whether it was finished, and didn't fail or stop. After its download comes the check, after that the next step.
        const auto was = std::ranges::find(items, id_, &Item::id);
        const size_t at = static_cast<size_t>(std::max(file_, 0));
        const bool ready = was != items.end() && was->state == State::Ready, goesOn = was != items.end() && on_its_way(*was);
        const bool finished = ready || (state_ == State::Checking && goesOn) ||
                              (state_ == State::Downloading && goesOn && at < was->fileDone.size() && at < was->place.files.size() &&
                               was->fileDone[at] >= was->place.files[at].first.size);
        const auto speed = static_cast<uint64_t>(static_cast<double>(last_ - first_) * share_ / static_cast<double>(seen_ - begun_));
        if (finished && speed > 0) {
            (state_ == State::Downloading ? speeds.download : state_ == State::Checking ? speeds.check : speeds.unpack) = speed;
            changed = true;
        }
    }
    id_.clear();
    if (!running || now->file < 0 || (unpacking && now->unpackWork == 0)) return changed;
    state_ = now->state;
    file_ = now->file;
    begun_ = seen_ = second;
    first_ = last_ = bytes;
    share_ = unpacking ? static_cast<double>(all_of(now->place).unpack) / static_cast<double>(now->unpackWork) : 1;
    id_ = now->id;
    return changed;
}

}  // namespace rb
#endif
