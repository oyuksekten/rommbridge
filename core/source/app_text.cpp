#include "app_text.hpp"

#include "rb/name.hpp"
#include "rb/url.hpp"

#include <algorithm>

namespace rb {
namespace {

std::string count_text(size_t count, const char* one, const char* more) {
    return std::to_string(count) + " " + (count == 1 ? one : more);
}

void add_part(std::string& line, const std::string& part) { line += (line.empty() ? "" : ", ") + part; }

// Only origins, which always have a port.
bool is_ip_address(std::string_view origin) {
    const size_t start = origin.find("://");
    if (start == origin.npos) return false;
    const std::string_view host = origin.substr(start + 3, origin.rfind(':') - start - 3);
    return host.starts_with('[') || host.find_first_not_of("0123456789.") == host.npos;
}

std::string time_left(uint64_t seconds) {
    const uint64_t minutes = seconds / 60;
    if (minutes == 0) return "less than a minute left";
    if (minutes < 60) return std::to_string(minutes) + " min left";
    return std::to_string(minutes / 60) + " h " + std::to_string(minutes % 60) + " min left";
}

std::string percent_text(uint64_t done, uint64_t total) { return std::to_string(percent(done, total)) + "%"; }

constexpr const char* units[] = {" B", " KB", " MB", " GB"};

size_t unit_of(uint64_t bytes) {
    size_t unit = 0;
    for (double size = static_cast<double>(bytes); unit < 3 && size >= 1024; ++unit) size /= 1024;
    return unit;
}

// Without the unit's name.
std::string number_in(size_t unit, uint64_t bytes) {
    // One decimal below 10, unless it is a zero.
    const uint64_t half = unit == 0 ? 0 : uint64_t{1} << (10 * unit - 1);
    const uint64_t whole = bytes >> (10 * unit), rest = bytes - (whole << (10 * unit));
    const uint64_t tenths = whole * 10 + ((rest * 10 + half) >> (10 * unit));
    if (tenths < 100 && tenths % 10 != 0) return decimals(tenths, 1);
    return std::to_string(rounded(bytes, 1, 10 * unit));
}

// "1.1 of 2.9 GB", both in the unit of the total.
std::string part_text(uint64_t bytes, uint64_t total) { return number_in(unit_of(total), bytes) + " of " + size_text(total); }

// "16 min" or "1 h 5 min".
std::string minutes_text(uint64_t minutes) {
    const uint64_t hours = minutes / 60, rest = minutes % 60;
    if (hours == 0) return std::to_string(rest) + " min";
    return std::to_string(hours) + " h" + (rest > 0 ? " " + std::to_string(rest) + " min" : "");
}

// The file that is being checked, or null.
const RomFile* checked_file(const Item& item) {
    const bool known = item.state == State::Checking && item.file >= 0 && item.file < static_cast<int>(item.place.files.size());
    return known ? &item.place.files[static_cast<size_t>(item.file)].first : nullptr;
}

}  // namespace

int percent(uint64_t done, uint64_t total) {
    if (total == 0) return 0;
    return std::min(100, static_cast<int>(static_cast<double>(done) * 100 / static_cast<double>(total)));
}

std::string progress_size(const Item& item) {
    if (item.total == 0) return "";
    const bool part = item.state == State::Downloading || (item.done > 0 && item.done < item.total);
    if (!part) return size_text(item.total);
    return part_text(item.done, item.total);
}

std::string size_text(uint64_t bytes) { return number_in(unit_of(bytes), bytes) + units[unit_of(bytes)]; }

std::string number_text(size_t number) {
    std::string text = std::to_string(number);
    for (size_t at = text.size(); at > 3;) text.insert(at -= 3, ",");
    return text;
}
std::string games_text(size_t count) { return number_text(count) + (count == 1 ? " game" : " games"); }

std::string consoles_text(size_t count) { return count_text(count, "console", "consoles"); }

std::string selection_text(size_t count, uint64_t bytes, std::optional<uint64_t> freeBytes) {
    std::string line;
    if (count > 0) line = games_text(count) + ", " + size_text(bytes);
    if (freeBytes) add_part(line, size_text(*freeBytes) + " free");
    return line;
}

std::string sort_text(Sort sort) {
    switch (sort) {
        case Sort::NameUp: break;
        case Sort::NameDown: return "Name Z-A";
        case Sort::Added: return "Newest added";
        case Sort::Largest: return "Largest first";
        case Sort::Released: return "Release date";
        case Sort::Rated: return "Best rated";
    }
    return "Name A-Z";
}

std::string shown_address(std::string_view url) {
    const size_t start = url.find("://");
    if (start == url.npos) return std::string(url);
    const std::string_view port = url.starts_with("https:") ? ":443" : ":80";
    const size_t end = std::min(url.find('/', start + 3), url.size());
    std::string_view server = url.substr(0, end);
    if (server.ends_with(port)) server.remove_suffix(port.size());
    return std::string(server) + std::string(url.substr(end));
}

std::string shown_server(std::string_view origin) {
    const std::string address = shown_address(origin);
    const size_t start = address.find("://");
    return start == address.npos ? address : address.substr(start + 3);
}

std::string certificate_text(std::string_view origin) {
    std::string text(badCertificate);
    if (is_ip_address(origin))
        text += ". Also use the server's name instead of its number: the " RB_DEVICE " can't check certificates for IP addresses.";
    return text;
}

std::string problem_text(Api api, std::string_view origin) {
    switch (api) {
        case Api::Offline: return "The server can't be reached. Check the network and the server.";
        case Api::BadCertificate: return certificate_text(origin);
        case Api::Busy: return "The server is busy. Try again in a moment.";
        case Api::NoMemory: return outOfMemory;
        default: return "The server's answer couldn't be read.";
    }
}

std::string new_server_problem(Api api, bool noName, std::string_view origin, const std::string& version) {
    // With a name server of the player's own it can still be a name of their network.
    if (api == Api::Offline && noName && !may_be_a_home_name(origin)) return "This address doesn't exist. Check the spelling.";
    if (api == Api::TooOld) return "This server has RomM " + version + ". " + appName + " needs RomM 5.5.2 or newer.";
    if (api == Api::BadReply || api == Api::SignedOut) return "There is no RomM server at this address.";
    return problem_text(api, origin);
}

bool unfinished(const Item& item) { return item.state != State::Ready && item.state != State::NeedsAttention; }

size_t to_go(const std::vector<Item>& items) {
    return static_cast<size_t>(
        std::ranges::count_if(items, [](const Item& item) { return unfinished(item) && item.state != State::Paused; }));
}

std::string item_name(const Item& item) { return item.rom.name + (is_licence_only(item) ? " (licence)" : ""); }

std::string queue_text(const std::vector<Item>& items) {
    size_t ready = 0, attention = 0, paused = 0;
    for (const Item& item : items) {
        ready += item.state == State::Ready;
        attention += item.state == State::NeedsAttention;
        paused += item.state == State::Paused;
    }
    std::string line;
    if (ready > 0) add_part(line, std::to_string(ready) + " ready");
    if (attention > 0) add_part(line, count_text(attention, "needs attention", "need attention"));
    if (paused > 0) add_part(line, std::to_string(paused) + " paused");
    if (const size_t others = to_go(items); others > 0) add_part(line, std::to_string(others) + " to go");
    return line;
}

Row item_row(const Item& item, uint64_t bytesPerSecond, bool stalled) {
    Row row{item_name(item)};
    const std::string done = percent_text(item.done, item.total);
    const std::string size = progress_size(item);
    if (unfinished(item) && item.state != State::Paused && item.done > 0) row.percent = percent(item.done, item.total);
    // After the status. One of them ends with a full stop.
    const auto with_size = [&](std::string status) {
        if (!size.empty()) status += (status.ends_with('.') ? " " : ", ") + size;
        return status;
    };
    switch (item.state) {
        case State::Waiting:
            row.detail = with_size(item.reason.empty()             ? "Waiting"
                                   : item.reason == badCertificate ? certificate_text(item.origin)
                                                                   : item.reason);
            break;
        case State::Downloading:
            row.percent = percent(item.done, item.total);
            row.steady = true;
            row.detail = size.empty() ? done : size + ", " + done;
            if (stalled) {
                row.detail += ", Waiting for the server";
            } else if (bytesPerSecond > 0) {
                const uint64_t left = item.total > item.done ? item.total - item.done : 0;
                row.detail += ", " + size_text(bytesPerSecond) + "/s, " + time_left(left / bytesPerSecond);
            }
            break;
        case State::Checking: {
            const RomFile* file = checked_file(item);
            row.steady = true;
            if (!file) {
                row.detail = with_size("Checking");
                break;
            }
            row.percent = percent(item.checked, file->size);
            const bool last = static_cast<size_t>(item.file) + 1 == item.place.files.size();
            if (!last) row.before = item.place.files[static_cast<size_t>(item.file)].second.name;
            row.detail = "Checking, " + percent_text(item.checked, file->size);
            if (bytesPerSecond > 0) row.detail += ", " + time_left((file->size - std::min(item.checked, file->size)) / bytesPerSecond);
            break;
        }
        case State::Unpacking:
            row.steady = true;
            row.percent = percent(item.checked, item.unpackWork);
            row.detail = item_state(item);
            if (bytesPerSecond > 0)
                row.detail += ", " + time_left((item.unpackWork - std::min(item.checked, item.unpackWork)) / bytesPerSecond);
            break;
        case State::Paused:
            row.detail = with_size("Paused");
            if (item.done > 0) row.detail += ", " + done;
            break;
        case State::Ready:
            row.detail = with_size(is_licence_only(item) ? "Licence ready" : "Ready");
            if (item.sizeOnly) row.detail += ". RomM has no checksum, so only the size was checked.";
            row.note = item.place.whenReady;
            break;
        case State::NeedsAttention:
            row.detail = with_size(item.reason);
            row.note = "Try again, or remove it from the list.";
            break;
    }
    return row;
}

std::string duration_text(uint64_t seconds) {
    return seconds < 60 ? "less than a minute" : "about " + minutes_text((seconds + 30) / 60);
}

#ifndef RB_PSP
std::string expected_text(const JobSeconds& time) {
    if (time.all() < 60) return "Less than a minute";
    const uint64_t total = (time.all() + 30) / 60;
    struct Part {
        uint64_t seconds;
        const char* what;
        uint64_t minutes = seconds / 60;
    } parts[] = {{time.download, " to download"}, {time.check, " to check"}, {time.unpack, " to unpack"}};
    // What the whole has more goes to the parts that lost the most.
    for (uint64_t sum = parts[0].minutes + parts[1].minutes + parts[2].minutes; sum < total; ++sum)
        ++std::ranges::max_element(parts, {}, [](const Part& part) {
              return static_cast<int64_t>(part.seconds) - static_cast<int64_t>(part.minutes * 60);
          })->minutes;
    std::string text;
    for (const Part& part : parts)
        if (part.minutes > 0) add_part(text, (total < 60 ? std::to_string(part.minutes) : minutes_text(part.minutes)) + part.what);
    const bool several = text.contains(',');
    return "About " + minutes_text(total) + (several ? ": " + text : "");
}

Row timed_row(const Item& item, WholeJob& whole, const Speeds& speeds, uint64_t bytesPerSecond, bool stalled) {
    if (item.state != State::Downloading && item.state != State::Checking && item.state != State::Unpacking) {
        Row row = item_row(item, 0);
        // A game waits after each lost connection, and then goes on: its bar stays where it is.
        if (row.percent >= 0) row.percent = whole.percent(item, speeds);
        const bool waits = item.state == State::Waiting && item.reason.empty();
        if (const auto left = waits ? whole.left(item, speeds, 0) : std::nullopt) row.detail += ", " + duration_text(*left);
        return row;
    }
    Row row{item_name(item)};
    row.percent = whole.percent(item, speeds);
    row.steady = true;
    const auto left = stalled ? std::nullopt : whole.left(item, speeds, bytesPerSecond);
    if (left) row.detail = duration_text(*left) + " left";

    const auto& files = item.place.files;
    const size_t count = files.size(), at = static_cast<size_t>(std::max(item.file, 0));
    const bool known = item.file >= 0 && at < count;
    const uint64_t size = known ? files[at].first.size : 0;
    const uint64_t have = known && at < item.fileDone.size() ? item.fileDone[at] : 0;
    JobStep& step = row.step;
    if (known) step.file = files[at].second.name;
    const auto progress = [&](uint64_t done) {
        step.percent = percent(done, size);
        if (size > 0) step.detail = part_text(done, size);
        if (stalled) add_part(step.detail, "Waiting for the server");
        else if (bytesPerSecond > 0) add_part(step.detail, size_text(bytesPerSecond) + "/s");
    };
    switch (item.state) {
        case State::Checking:
            step.text = "Checking";
            progress(item.checked);
            break;
        case State::Unpacking:
            step.text = "Unpacking";
            step.percent = percent(item.checked, item.unpackWork);
            step.detail = std::to_string(step.percent) + "%";
            return row;  // the last step
        default:
            step.text = "Downloading";
            if (known && count > 1) step.text += ", file " + std::to_string(at + 1) + " of " + std::to_string(count);
            progress(have);
            break;
    }
    size_t more = 0;
    for (size_t i = 0; known && i < count; ++i)
        more += i != at && (i < item.fileDone.size() ? item.fileDone[i] : 0) < files[i].first.size;
    std::string then;
    if (more > 0) add_part(then, count_text(more, "more file", "more files"));
    if (known && (more > 0 || item.state == State::Downloading)) add_part(then, "check");
    if (std::ranges::any_of(files, [](const auto& file) { return is_unpacked(file.second); })) add_part(then, "unpack");
    if (!then.empty()) step.then = "Then: " + then;
    return row;
}
#endif

std::string item_state(const Item& item) {
    switch (item.state) {
        case State::Waiting: return "Waiting";
        case State::Downloading: return "Downloading, " + percent_text(item.done, item.total);
        case State::Checking: {
            const RomFile* file = checked_file(item);
            return file ? "Checking, " + percent_text(item.checked, file->size) : "Checking";
        }
        case State::Unpacking: return "Unpacking, " + percent_text(item.checked, item.unpackWork);
        case State::Paused: return item.done > 0 ? "Paused, " + percent_text(item.done, item.total) : "Paused";
        case State::NeedsAttention: return "Needs attention";
        case State::Ready: break;
    }
    return "";
}

std::vector<FileLine> file_lines(const Item& item) {
    constexpr int most = 4;
    const auto& files = item.place.files;
    const int count = static_cast<int>(files.size());
    if (!unfinished(item) || count < 2) return {};
    const auto size = [&](int file) { return files[static_cast<size_t>(file)].first.size; };
    const auto have = [&](int file) {
        return static_cast<size_t>(file) < item.fileDone.size() ? item.fileDone[static_cast<size_t>(file)] : 0;
    };
    // They come one after another, but one whose bytes were lost starts again before the others.
    const auto unfinished_from = [&](int file) {
        while (file < count && have(file) >= size(file)) ++file;
        return file;
    };
    const int current = item.file >= 0 ? item.file : unfinished_from(0);
    const bool started = item.file >= 0 || (current < count && have(current) > 0);
    const int next = unfinished_from(started ? current + 1 : current);

    const auto state = [&](int file) -> std::string {
        const std::string all = size_text(size(file));
        if (file == item.file && item.state == State::Checking)
            return all + ", checking, " + percent_text(item.checked, size(file));
        if (file == item.file && item.state == State::Unpacking) return all + ", unpacking";
        if (file < current || (have(file) > 0 && have(file) >= size(file))) return all + ", downloaded";
        if (file == item.file || have(file) > 0) return part_text(have(file), size(file));
        return all + (file == next ? ", next" : ", waiting");
    };
    const int shown = count > most ? most - 1 : count, first = std::clamp(current - 1, 0, count - shown);
    std::vector<FileLine> lines;
    for (int file = first; file < first + shown; ++file) lines.push_back({files[static_cast<size_t>(file)].second.name, state(file)});
    if (shown < count) lines.push_back({"and " + std::to_string(count - shown) + " more", ""});
    return lines;
}

std::vector<Row> summary_rows(const BatchPlan& plan, const std::vector<std::string>& queued) {
    std::vector<Row> rows;
    const auto heading = [&](const char* text, bool any) {
        if (any) rows.push_back({.text = text, .kind = RowKind::Heading});
    };
    heading("Already on this " RB_DEVICE ", will be skipped", !plan.existing.empty());
    for (const Rom& rom : plan.existing) rows.push_back({rom.name});
    heading("Not enough space", !plan.noSpace.empty());
    for (const Rom& rom : plan.noSpace) rows.push_back({rom.name});
    heading("Can't be downloaded", !plan.unsupported.empty());
    for (const auto& [rom, why] : plan.unsupported) rows.push_back({rom.name, why});
    heading("Same file name as another game", !plan.nameClash.empty());
    for (const std::string& name : plan.nameClash) rows.push_back({name});
    heading("Already in your downloads", !queued.empty());
    for (const std::string& name : queued) rows.push_back({name});
    heading(plan.noSpace.empty() ? "Will be downloaded" : "These fit", !plan.start.empty());
    for (const Item& item : plan.start)
        rows.push_back({item_name(item), item.replace ? "Replaces the one on this " RB_DEVICE : size_text(item.total)});
    return rows;
}

uint64_t rounded(uint64_t value, uint64_t times, size_t shift) {
    const uint64_t whole = value >> shift, rest = (value - (whole << shift)) * times;
    const uint64_t down = whole * times + (rest >> shift), left = rest - (rest >> shift << shift);
    const uint64_t half = shift == 0 ? 1 : uint64_t{1} << (shift - 1);
    return down + (left > half || (left == half && down % 2 != 0));
}

std::string decimals(uint64_t number, size_t places) {
    std::string text = std::to_string(number);
    if (text.size() <= places) text.insert(0, places + 1 - text.size(), '0');
    return text.insert(text.size() - places, ".");
}

}  // namespace rb
