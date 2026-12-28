#ifdef RB_PSP
#include "updater.hpp"

#include "psp_text.hpp"
#include "rb/console.hpp"
#include "rb/name.hpp"
#include "text.hpp"

#include <algorithm>
#include <mutex>
#include <utility>

namespace rb {
namespace {

using Verdict = updates::Check;
using updates::Offer;

constexpr uint64_t askedSeconds = 30, quietSeconds = 10;  // so long an answer may take in all. quiet: that nobody asked for
constexpr char noMemory[] = "Not enough memory. Try again.", changed[] = "The update has changed on the server. Check again.",
               usbText[] = "Turn off the USB connection first.",
               usbUnknown[] = "The PSP doesn't say whether USB is on. Until it does, the app can't update itself.",
               badAnswer[] = "The update server's answer can't be used. Try again later.", batteryText[] = "Battery is low. Connect the charger.";

updates::Feed feed_of(const Updates& setting, std::string version) {
    return {.base = setting.url, .channel = setting.channel, .key = setting.key, .current = std::move(version)};
}
std::string on_stick(std::string text) { return about_drive(std::move(text), games_drive()); }

}  // namespace

Updater::Updater(Files& files, Updates setting, std::string version, std::function<uint64_t()> seconds, Log log)
    : feed_(feed_of(setting, std::move(version))), setting_(std::move(setting)), on_(feed_.on() && !setting_.place.folder.empty()),
      seconds_(std::move(seconds)), log_(std::move(log)), files_(files, setting_.place, [this] { return may_write(); }) {}

Updater::State Updater::state() const {
    const std::lock_guard<Lock> guard(lock_);
    State state = state_;
    state.percent = percent_;
    return state;
}
void Updater::set(Stage stage, std::string message, bool warns) {
    const std::lock_guard<Lock> guard(lock_);
    state_.stage = stage;
    state_.message = std::move(message);
    state_.warns = warns;
}
bool Updater::step(const char* name, bool canStop) {
    log("update, next step, 1 can still be stopped:", canStop);
    percent_ = 0;
    const std::lock_guard<Lock> guard(lock_);
    if (!canStop && leaves_) return false;
    state_.step = name;
    state_.canStop = canStop;
    return true;
}

// ---- The rule for the memory stick

bool Updater::writes() const {
    const std::lock_guard<Lock> guard(lock_);
    return writes_now();
}
bool Updater::begin_walk() {
    const std::lock_guard<Lock> guard(lock_);
    if (walks_ == 0 && writes_now()) return false;
    ++walks_;
    return true;
}
void Updater::end_walk() {
    const std::lock_guard<Lock> guard(lock_);
    --walks_;
}
// For Downloads, once writes() says yes: from then on no new walk begins.
bool Updater::may_begin() {
    const std::lock_guard<Lock> guard(lock_);
    return walks_ == 0 && !leaves_;
}
std::string Updater::start_waits() const {
    const std::lock_guard<Lock> guard(lock_);
    const bool waits = repairs_ || state_.stage == Stage::Unfinished || (state_.stage == Stage::Working && !state_.canStop);
    return waits ? "The update has to finish first." : "";
}
std::string Updater::begin_start() {
    // First, so that the step that can't be stopped doesn't begin in between.
    {
        const std::lock_guard<Lock> guard(lock_);
        leaves_ = true;
    }
    std::string why = start_waits();
    if (!why.empty()) leaves_ = false;
    return why;
}

std::string Updater::why_not() const {
    if (setting_.batteryLow && setting_.batteryLow()) return batteryText;
    return usb_text();
}
std::string Updater::usb_text() const {
    const UsbNow now = setting_.usb ? setting_.usb() : UsbNow::Off;
    return now == UsbNow::Off ? "" : now == UsbNow::On ? usbText : usbUnknown;
}
bool Updater::may_write() {
    if (setting_.usb && setting_.usb() != UsbNow::Off) usbCame_ = true;
    return !usbCame_;
}

// ---- What the player wants

void Updater::check(bool quiet) {
    if (!on_) return;
    const std::lock_guard<Lock> guard(lock_);
    if (state_.stage == Stage::Checking && !quiet) {
        quiet_ = false;
        checkAgain_ = stopCheck_;
    }
    if (state_.stage != Stage::Idle) return;
    stopCheck_ = checkAgain_ = false;
    quiet_ = quiet;
    state_.stage = Stage::Checking;
    state_.message.clear();
    state_.warns = false;
}
void Updater::install() {
    const std::lock_guard<Lock> guard(lock_);
    if (state_.stage != Stage::Available) return;
    cancel_ = quiet_ = false;
    percent_ = 0;
    state_.stage = Stage::Working;
    state_.step = "Starting";
    state_.canStop = true;
    state_.message.clear();
    state_.warns = false;
}
void Updater::cancel() { cancel_ = true; }
void Updater::stop_check() {
    const std::lock_guard<Lock> guard(lock_);
    if (state_.stage != Stage::Checking || quiet_) return;
    stopCheck_ = true;
    checkAgain_ = false;
}

// ---- The server

Verdict Updater::fetch(Http& http, const std::function<bool()>& go, Offer& offer, std::string& problem) {
    // A server that sends a little all the time would else never end it.
    uint64_t start = seconds_();
    askedAgain_ = false;
    const auto in_time = [&] {
        if (askedAgain_.exchange(false)) start = seconds_();
        return go() && seconds_() - start < (quiet_ ? quietSeconds : askedSeconds);
    };
    Reply reply;
    const Net net = http.send({.method = "GET", .url = feed_.endpoint(), .body = "", .bearer = "", .maxBytes = updates::maxFeedBytes, .keepGoing = in_time}, reply);
    log("updates asked for, 0 is an answer:", static_cast<int>(net));
    if (net == Net::NoMemory) problem = noMemory;
    else if (net == Net::BadCertificate) problem = "The update server's certificate isn't right. Check the PSP's date and time.";
    else if (net == Net::Offline || net == Net::Stopped) problem = "The update server doesn't answer. Try again later.";
    else if (net != Net::Ok || reply.status != 200) problem = badAnswer;
    if (!problem.empty()) return Verdict::Invalid;
    const Verdict verdict = review(feed_, reply.body, offer);
    log("updates, 0 is a wrong answer, 1 nothing newer, 2 a new version:", static_cast<int>(verdict));
    if (verdict == Verdict::Invalid) problem = "The update server's answer can't be trusted. Nothing was changed.";
    return verdict;
}

bool Updater::ask_server(Http& http) {
    {
        const std::lock_guard<Lock> guard(lock_);
        if (state_.stage != Stage::Checking) return false;
        if (stopCheck_ && !checkAgain_) {
            state_.stage = Stage::Idle;
            return true;
        }
        stopCheck_ = checkAgain_ = false;
    }
    Verdict verdict = Verdict::Invalid;
    Offer offer;
    std::string problem;
    try {
        verdict = fetch(http, [&] { return !stopCheck_; }, offer, problem);
    } catch (const std::exception&) {
        problem = noMemory;
    }
    const std::lock_guard<Lock> guard(lock_);
    if (state_.stage != Stage::Checking) return true;  // a repair has come in between
    if (stopCheck_) {
        if (!checkAgain_) state_.stage = Stage::Idle;
        return true;
    }
    state_.stage = verdict == Verdict::Available ? Stage::Available : Stage::Idle;
    state_.newest = verdict == Verdict::Current;
    if (verdict == Verdict::Invalid && !quiet_) {
        state_.message = std::move(problem);
        state_.warns = true;
    }
    if (verdict != Verdict::Available) return true;
    state_.version = offer.version;
    state_.notes = clean(offer.notes);
    state_.size = offer.size;
    offer_ = std::move(offer);
    return true;
}

// ---- The files

void Updater::tidy() {
    if (!on_ || setting_.place.fromSpare) return;  // its repair can take long, and the Jobs thread mustn't wait for that
    {
        // An update that is on its way has files of its own, and the program that has just come hasn't started yet.
        const std::lock_guard<Lock> guard(lock_);
        if (state_.stage == Stage::Working || state_.stage == Stage::Unfinished || state_.stage == Stage::Installed) return;
    }
    const std::lock_guard<Lock> files(filesLock_);
    usbCame_ = false;
    if (!tidied_) tidied_ = files_.tidy();
}

bool Updater::work(Http& http, const std::atomic<bool>& hold, const std::function<std::string()>& why) {
    if (!on_) return false;
    const std::lock_guard<Lock> files(filesLock_);
    try {
        next_step(http, hold, why);
    } catch (const std::exception&) {
        // Out of memory: the next round does it.
    }
    const std::lock_guard<Lock> guard(lock_);
    return state_.stage == Stage::Unfinished || state_.stage == Stage::Working;  // Working: it waits for a walk
}
void Updater::next_step(Http& http, const std::atomic<bool>& hold, const std::function<std::string()>& why) {
    usbCame_ = false;
    if (!looked_ && !hold) {
        const UpdateFiles::Found found = files_.restore([&] { return !hold; }, [this] {
            {
                const std::lock_guard<Lock> guard(lock_);
                repairs_ = !leaves_;
            }
            return may_begin();
        });
        looked_ = found != UpdateFiles::Found::Unknown;
        if (looked_) {
            const std::lock_guard<Lock> guard(lock_);
            repairs_ = false;
        }
        if (setting_.place.fromSpare && (found == UpdateFiles::Found::Program || found == UpdateFiles::Found::Restored)) {
            const std::lock_guard<Lock> guard(lock_);
            state_.fromSpare = true;
        }
        if (found == UpdateFiles::Found::Restored) {
            log("the app's program was missing and is back:", 1);
            set(Stage::Installed, "An update was cut off, and is repaired now.", false);
        }
    }
    Stage stage = Stage::Idle;
    {
        const std::lock_guard<Lock> guard(lock_);
        stage = state_.stage;
    }
    if (stage == Stage::Working && !may_begin()) {
        if (hold || cancel_) end(UpdateEnd::Stopped, why);
    } else if (stage == Stage::Working) {
        tidied_ = true;  // from here on the files are the update's own
        run(http, hold, why);
    } else if (stage == Stage::Unfinished && !hold) {
        end(files_.finish(offer_), why);
    }
}

void Updater::run(Http& http, const std::atomic<bool>& hold, const std::function<std::string()>& why) {
    bool swaps = false;
    try {
        const auto go = [&] { return !hold && !cancel_ && !leaves_ && may_write(); };
        const auto progress = [this](int percent) { percent_ = percent; };
        Offer offer;
        {
            const std::lock_guard<Lock> guard(lock_);
            offer = offer_;
        }
        if (std::string problem = why_not(); !problem.empty()) return set(Stage::Available, std::move(problem), true);
        step("Checking", true);
        Offer now;
        std::string problem;
        const Verdict verdict = fetch(http, go, now, problem);
        if (!go()) return end(UpdateEnd::Stopped, why);
        if (verdict == Verdict::Invalid) return set(Stage::Available, std::move(problem), true);
        if (verdict != Verdict::Available || now != offer) return set(Stage::Idle, changed, true);

        step("Downloading", true);
        UpdateEnd result = files_.load(http, feed_, offer, go, progress);
        if (result == UpdateEnd::Done) {
            step("Keeping the old version", true);
            result = files_.keep_old(go, progress);
        }
        if (result == UpdateEnd::Done && !(go() && step("Installing", false))) result = UpdateEnd::Stopped;
        if (result == UpdateEnd::Done) {
            swaps = true;
            result = files_.swap(offer);
        }
        end(result, why);
    } catch (const std::exception&) {
        // Out of memory. The next round looks what is there.
        const std::lock_guard<Lock> guard(lock_);
        state_.stage = swaps ? Stage::Unfinished : Stage::Available;
        state_.message = noMemory;
        state_.warns = true;
    }
}

void Updater::end(UpdateEnd result, const std::function<std::string()>& why) {
    if (result != UpdateEnd::Unfinished || lastEnd_ != result) log("update ended, 0 is good, 8 isn't finished:", static_cast<int>(result));
    lastEnd_ = result;
    // Whatever didn't work, it was because of this.
    if (result != UpdateEnd::Done && usbCame_ && !cancel_) {
        std::string text = usb_text();
        if (text.empty()) text = usbText;  // it is off again just now
        if (result == UpdateEnd::Unfinished) return set(Stage::Unfinished, "The update isn't finished. " + (text == usbText ? "Turn off the USB connection." : text), true);
        return set(Stage::Available, "The update was stopped. " + text, true);
    }
    switch (result) {
        case UpdateEnd::Done: return set(Stage::Installed, "", false);
        case UpdateEnd::Stopped: {
            const std::string reason = cancel_ ? "" : why();
            return set(Stage::Available, "The update was stopped." + (reason.empty() ? "" : " " + reason), !reason.empty());
        }
        case UpdateEnd::Offline: return set(Stage::Available, "The download was cut off. Try again.", true);
        case UpdateEnd::BadCertificate: return set(Stage::Available, "The update server's certificate isn't right. Check the PSP's date and time.", true);
        case UpdateEnd::BadAnswer: return set(Stage::Available, badAnswer, true);
        case UpdateEnd::BadReply: return set(Stage::Available, "The update's file isn't right. Nothing was changed. Try again later.", true);
        case UpdateEnd::NoRoom: return set(Stage::Available, on_stick("There isn't enough room on the memory stick. Nothing was changed."), true);
        case UpdateEnd::SpareTaken:
            return set(Stage::Available, "The old version can't be kept: rename or move the folder " + setting_.place.spare.substr(setting_.place.spare.rfind('/') + 1) + ".", true);
        case UpdateEnd::Drive: return set(Stage::Available, on_stick("The memory stick can't be read or written. Nothing was changed."), true);
        case UpdateEnd::Unfinished:
            return set(Stage::Unfinished, on_stick("The update isn't finished. Leave the memory stick in and ") + appName + " open.", true);
    }
}

}  // namespace rb
#endif
