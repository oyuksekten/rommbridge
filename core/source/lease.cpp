#include "rb/queue.hpp"

#include "text.hpp"

#include <algorithm>
#include <exception>
#include <utility>

namespace rb {
namespace {

const std::string leasePath = std::string(dataFolder) + "/queue.lease";
const std::string askPath = std::string(dataFolder) + "/queue.ask";

constexpr uint64_t staleSeconds = 10;
// The clock can jump between two looks, so one look counts for at most maxStep seconds, and a time written in the file is
// believed only once the owner has also been silent for longer than one such step.
constexpr uint64_t maxStep = 3, silentSeconds = 6;
// How often the owner renews. Others then see the same content for less than that, and with a jump forward in between it
// counts for less than renewSeconds + maxStep. After that jump the owner renews at once, and also after one back to before its
// last renewal. A smaller one back can make the renewal late by less than renewSeconds, but then the time in the file isn't
// old, so others wait for staleSeconds.
constexpr uint64_t renewSeconds = 3;
static_assert(renewSeconds + maxStep <= silentSeconds, "a jump forward could cost a living owner its lease");
// How long the owner goes on when it can't renew. Shorter than staleSeconds, so nobody else has it yet.
constexpr uint64_t unsureSeconds = 8;

uint64_t distance(uint64_t a, uint64_t b) { return a > b ? a - b : b - a; }

struct Record {
    std::string_view owner;
    uint64_t time, count;
    bool held;
};
std::optional<Record> parse(std::string_view text) {
    if (!text.ends_with('\n')) return {};
    const auto [owner, rest] = split(text.substr(0, text.size() - 1), '\t');
    const auto [time, others] = split(rest.value_or(""), '\t');
    const auto [count, state] = split(others.value_or(""), '\t');
    const auto t = number<uint64_t>(time), c = number<uint64_t>(count);
    if (owner.empty() || !t || !c || (state != "held" && state != "free")) return {};
    return Record{owner, *t, *c, state == "held"};
}

FileResult read_line(Files& files, const std::string& path, std::string& text) {
    char buffer[256];
    size_t got = 0;
    const FileResult result = files.read(path, 0, buffer, sizeof(buffer), got);
    text.assign(buffer, got);
    return result;
}

}  // namespace

Lease::Lease(Files& files, std::string owner, std::function<uint64_t()> seconds)
    : files_(files), owner_(std::move(owner)), seconds_(std::move(seconds)) {}

bool Lease::Watch::stale(const std::string& content, std::optional<uint64_t> written, uint64_t now) {
    unchanged = content == text ? unchanged + std::min(distance(now, last), maxStep) : 0;
    text = content;
    last = now;
    const bool old = written && now >= *written && now - *written >= staleSeconds;
    return unchanged >= (old ? silentSeconds : staleSeconds);
}

// The count makes each one different, also when the clock stands still.
std::string Lease::line(bool held) {
    return owner_ + "\t" + std::to_string(now()) + "\t" + std::to_string(++count_) + (held ? "\theld\n" : "\tfree\n");
}

bool Lease::take() {
    held_ = failed_ = false;
    // A file that is damaged or can't be read counts as another owner's, until it has been silent for long enough.
    const auto taken = [&](const std::string& path, Watch& watch, bool& present) {
        std::string text;
        present = read_line(files_, path, text) != FileResult::Missing;
        const auto record = parse(text);
        if (record) count_ = std::max(count_, record->count);
        if (!present || (record && (!record->held || record->owner == owner_))) return false;
        return !watch.stale(text, record ? std::optional(record->time) : std::nullopt, now());
    };
    bool leaseThere = false, askThere = false;
    const bool held = taken(leasePath, lease_, leaseThere), wanted = taken(askPath, ask_, askThere);
    if (held || wanted) {
        if (asking_) ask();
        return false;
    }
    const uint64_t begun = now();
    const std::string mine = line(true);
    std::string stored;
    failed_ = !files_.write_atomic(leasePath, mine) || read_line(files_, leasePath, stored) != FileResult::Ok;
    if (failed_ || stored != mine) return false;
    if (askThere) files_.remove(askPath);
    asking_ = false;
    held_ = true;
    renewed_ = begun;
    return true;
}

bool Lease::keep() {
    const uint64_t time = now();
    if (!held_ || time == tried_ || (time >= renewed_ && time - renewed_ < renewSeconds)) return held_;
    tried_ = time;
    return renew();
}

bool Lease::renew() {
    if (!held_) return false;
    try {
        std::string text;
        const FileResult result = read_line(files_, leasePath, text);
        const auto record = parse(text);
        if (record && record->owner != owner_) return held_ = false;
        const uint64_t begun = now();
        if (result != FileResult::Failed && files_.write_atomic(leasePath, line(true))) {
            renewed_ = begun;
            return true;
        }
    } catch (const std::exception&) {
        // The memory is short: the same as a drive that can't be written.
    }
    return held_ = distance(now(), renewed_) < unsureSeconds;
}

void Lease::ask() {
    asking_ = true;
    files_.write_atomic(askPath, line(true));
}

bool Lease::asked() const {
    try {
        std::string text;
        if (read_line(files_, askPath, text) != FileResult::Ok) return false;
        const auto record = parse(text);
        return record && record->owner != owner_;
    } catch (const std::exception&) {
        return false;  // asked again a second later
    }
}

void Lease::give() {
    if (!held_) return;
    held_ = false;
    failed_ = true;
    try {
        std::string text;
        const FileResult result = read_line(files_, leasePath, text);
        const auto record = parse(text);
        const bool ours = record && record->owner == owner_;
        failed_ = ours ? !files_.write_atomic(leasePath, line(false)) : result == FileResult::Failed;
    } catch (const std::exception&) {
        // Then the other owner takes it after some seconds of silence.
    }
}

}  // namespace rb
