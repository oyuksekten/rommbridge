#include "all_covers.hpp"

#ifdef RB_PSP
#include <algorithm>
#include <utility>

namespace rb {

size_t AllCovers::left() const {
    size_t all = 0;
    for (size_t i = at_; i < consoles_.size(); ++i) all += i == at_ ? std::max(consoles_[i].games, covers_.size()) : consoles_[i].games;
    return all;
}

void AllCovers::start(std::vector<Console> consoles) {
    stop();
    consoles_ = std::move(consoles);
    stage_ = consoles_.empty() ? Stage::Counted : Stage::Counting;
}

void AllCovers::stop() {
    end(Stage::Off);
    consoles_.clear();
    at_ = 0;
    first_ = 0;
    lastPage_ = false;
    covers_.clear();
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
    Console& console = consoles_[at_];
    console.games -= std::min(console.games, saved);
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

void AllCovers::page_came(int total, std::vector<std::string> missing, size_t without) {
    step_came();
    Console& console = consoles_[at_];
    console.games -= std::min(console.games, without);
    for (std::string& name : missing) covers_.push_back({std::move(name)});
    first_ += perPage;
    lastPage_ = first_ >= total;
    if (lastPage_) console.games = covers_.size();  // the count was only about right
    if (covers_.empty() && lastPage_) next_console();
}

void AllCovers::next_console() {
    consoles_[at_].games = 0;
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

void AllCovers::cover_done() {
    failedInARow_ = failedRounds_ = 0;
    size_t& games = consoles_[at_].games;
    games -= std::min<size_t>(games, 1);
    covers_.pop_front();
    if (covers_.empty() && lastPage_) next_console();
}

void AllCovers::cover_failed(Failure failure, uint64_t now) {
    if (failure == Failure::Own && ++covers_.front().tries >= tries) {
        const int inARow = failedInARow_, failed = failedRounds_;
        cover_done();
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
