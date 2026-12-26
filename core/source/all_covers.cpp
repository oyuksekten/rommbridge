#include "all_covers.hpp"

#ifdef RB_PSP
#include <algorithm>
#include <utility>

namespace rb {

size_t AllCovers::left_of(const Count& one) const {
    if (one.left) return *one.left;
    const size_t done = one.saved + one.came + std::max(one.knownWithout, one.without), left = one.games - std::min(one.games, done);
    // What was saved can be of games that are gone, but these covers are missing.
    return &one - consoles_.data() == static_cast<std::ptrdiff_t>(at_) ? std::max(left, covers_.size()) : left;
}
size_t AllCovers::left() const {
    size_t all = 0;
    for (const Count& one : consoles_) all += left_of(one);
    return all;
}
size_t AllCovers::total() const {
    size_t all = 0;
    for (const Count& one : consoles_) all += one.games;
    return all;
}
size_t AllCovers::not_saved() const {
    size_t all = 0;
    for (const Count& one : consoles_) all += one.games - std::min(one.games, one.saved);
    return all;
}
std::map<int, size_t> AllCovers::without() const {
    std::map<int, size_t> all;
    // What an earlier run has found counts until all of the console was looked through again.
    for (const Count& one : consoles_)
        if (const size_t games = one.left ? one.without : std::max(one.knownWithout, one.without); games > 0) all[one.platform] = games;
    return all;
}

void AllCovers::start(std::vector<Console> consoles) {
    stop();
    for (const Console& one : consoles) consoles_.push_back({.platform = one.platform, .games = one.games, .knownWithout = one.without});
    stage_ = consoles_.empty() ? Stage::Counted : Stage::Counting;
}

void AllCovers::stop() {
    end(Stage::Off);
    consoles_.clear();
    at_ = 0;
    first_ = 0;
    lastPage_ = false;
    covers_.clear();
    came_ = 0;
    skips_ = false;
}

void AllCovers::end(Stage stage) {
    stage_ = stage;
    ++run_;
    failedInARow_ = failedRounds_ = 0;
    pauseUntil_ = 0;
}

void AllCovers::go() {
    if (stage_ != Stage::Counted) return;
    at_ = 0;
    stage_ = consoles_.empty() ? Stage::Done : Stage::Loading;
}

void AllCovers::network_back() {
    if (stage_ == Stage::NoServer) stage_ = Stage::Loading;
    failedInARow_ = failedRounds_ = 0;
    pauseUntil_ = 0;
}

// ---- Counting

std::optional<int> AllCovers::to_count(uint64_t now) const {
    if (stage_ != Stage::Counting || now < pauseUntil_) return {};
    return consoles_[at_].platform;
}

void AllCovers::counted(size_t saved) {
    if (stage_ != Stage::Counting) return;
    failedRounds_ = 0;
    consoles_[at_].saved = saved;
    if (++at_ < consoles_.size()) return;
    at_ = 0;
    stage_ = Stage::Counted;
}

void AllCovers::count_failed(uint64_t now) {
    if (stage_ == Stage::Counting) round_failed(Failure::Saving, now);
}

// ---- Pages

std::optional<AllCovers::Page> AllCovers::wanted_page(uint64_t now) const {
    if (stage_ != Stage::Loading || !covers_.empty() || now < pauseUntil_) return {};
    return Page{consoles_[at_].platform, first_};
}

void AllCovers::page_came(int total, std::vector<std::string> missing, size_t without, size_t came) {
    for (std::string& name : missing) covers_.push_back({std::move(name)});
    step_came();
    Count& console = consoles_[at_];
    const size_t before = std::max(console.knownWithout, console.without);
    console.games = static_cast<size_t>(std::max(total, 0));
    console.without += without;
    console.came += came;
    const size_t found = std::max(console.knownWithout, console.without) - before;
    came_ += came + found;
    skips_ = covers_.empty() && came + found == 0;
    first_ += perPage;
    lastPage_ = first_ >= total;
    if (lastPage_) console.left = covers_.size();
    if (covers_.empty() && lastPage_) next_console();
}

void AllCovers::next_console() {
    first_ = 0;
    lastPage_ = false;
    if (++at_ == consoles_.size()) end(Stage::Done);
}

void AllCovers::step_came() { failedInARow_ = failedRounds_ = 0; }
void AllCovers::page_failed(Failure failure, uint64_t now) { round_failed(failure, now); }

// ---- Covers

const std::string* AllCovers::wanted_cover(uint64_t now) const {
    return stage_ != Stage::Loading || covers_.empty() || now < pauseUntil_ ? nullptr : &covers_.front().name;
}

void AllCovers::cover_done(bool came) {
    failedInARow_ = failedRounds_ = 0;
    Count& console = consoles_[at_];
    ++(came ? console.came : console.without);
    ++came_;
    covers_.pop_front();
    if (console.left) console.left = covers_.size();
    if (covers_.empty() && lastPage_) next_console();
}

void AllCovers::cover_failed(Failure failure, uint64_t now) {
    if (failure == Failure::Own && ++covers_.front().tries >= tries) {
        const int inARow = failedInARow_, failed = failedRounds_;
        cover_done(true);  // for now
        failedInARow_ = inARow;  // nothing has come
        failedRounds_ = failed;
        return;
    }
    std::rotate(covers_.begin(), covers_.begin() + 1, covers_.end());  // the others first
    ++failedInARow_;
    if (failure == Failure::Saving || failedInARow_ >= std::min<int>(tries, static_cast<int>(covers_.size()))) round_failed(failure, now);
}

void AllCovers::round_failed(Failure failure, uint64_t now) {
    failure_ = failure;
    failedInARow_ = 0;
    pauseUntil_ = now + pauses[failedRounds_];
    if (++failedRounds_ == rounds) end(failure == Failure::Saving ? Stage::NoSaving : Stage::NoServer);
}

}  // namespace rb
#endif
