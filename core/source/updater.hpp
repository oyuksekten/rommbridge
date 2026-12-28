// Finds, installs and finishes updates of the app on a PSP. The main thread says what it wants, Jobs asks the server, and Downloads
// installs between two rounds of the queue, so an update never runs together with a download or a delete.
#pragma once
#ifdef RB_PSP
#include "lock.hpp"
#include "update_files.hpp"

#include <atomic>
#include <functional>
#include <string>

namespace rb {

class Updater {
public:
    enum class Stage { Idle, Checking, Available, Working, Unfinished, Installed };
    struct State {
        Stage stage = Stage::Idle;
        std::string version = {}, notes = {};  // of the update
        uint64_t size = 0;
        std::string message = {};  // how the last try ended, for the player
        bool warns = false;        // that is a problem
        bool newest = false;       // the server has said so
        std::string step = {};     // while Working
        int percent = 0;
        bool canStop = false;      // while Working
        bool fromSpare = false;    // this is the version from before an update, and the app's folder has the newer one
        bool operator==(const State&) const = default;
    };
    using Log = std::function<void(const char* what, long long value)>;

    Updater(Files&, Updates, std::string version, std::function<uint64_t()> seconds, Log);
    // Without the setting of the build, or without a place for it: nothing below does anything.
    bool on() const { return on_; }
    bool ready() const { return lock_.ready() && filesLock_.ready(); }
    std::string program() const { return files_.place().program(); }
    std::string channel() const { return feed_.channel; }
    State state() const;

    // For the main thread. quiet: nobody waits for the answer, so a failure isn't told.
    void check(bool quiet);
    void install();
    void cancel();
    // Ends a check that the player asked for, with Stop or by leaving the page.
    void stop_check();
    // The thread's request was interrupted for something else and is made again now, see GivesWay: its time begins again too.
    void asked_again() {
        const std::lock_guard<Lock> guard(lock_);
        if (state_.stage == Stage::Checking) askedAgain_ = true;  // an update asks on another thread
    }
    // Why an update can't begin now, apart from the queue. Empty when it can.
    std::string why_not() const;

    // The rule for the memory stick, for any thread: while an update or a repair is on its way, nobody looks through the stick, and it doesn't
    // begin while somebody does. No game starts from the step on that can't be stopped until it is done. A game that starts ends the
    // steps before that one. None of these wait: a walk that may not begin is for later.
    bool writes() const;
    // False: not now. Else end_walk belongs to it. Within another walk it always may.
    bool begin_walk();
    void end_walk();
    // Why no game can start now, for the player. Empty when one can.
    std::string start_waits() const;
    // The same, and when it is empty no update begins or finishes any more, unless end_start says that the app goes on.
    std::string begin_start();
    void end_start() { leaves_ = false; }

    // For Jobs. True when it has asked the server.
    bool ask_server(Http&);
    // For Jobs, from time to time, once the app has run for a while: deletes what an update has left.
    void tidy();
    // For Downloads, before each round of the queue. hold: an update has to end soon, because of `why`. True when the queue has to
    // wait. Doesn't throw.
    bool work(Http&, const std::atomic<bool>& hold, const std::function<std::string()>& why);

private:
    void set(Stage, std::string message, bool warns);
    // False when it can't be stopped and a game starts: then it doesn't begin.
    bool step(const char* name, bool canStop);
    bool may_begin();
    bool writes_now() const { return state_.stage == Stage::Working || state_.stage == Stage::Unfinished || repairs_; }  // needs lock_ held
    updates::Check fetch(Http&, const std::function<bool()>& go, updates::Offer&, std::string& problem);
    void next_step(Http&, const std::atomic<bool>& hold, const std::function<std::string()>& why);
    void run(Http&, const std::atomic<bool>& hold, const std::function<std::string()>& why);
    // Why a PC may have the stick, for the player. Empty when it hasn't.
    std::string usb_text() const;
    // For the files: false when a PC may have it. That is remembered until the next round.
    bool may_write();
    void end(UpdateEnd, const std::function<std::string()>& why);
    void log(const char* what, long long value) const {
        if (log_) log_(what, value);
    }

    const updates::Feed feed_;
    const Updates setting_;
    const bool on_;
    const std::function<uint64_t()> seconds_;
    const Log log_;
    std::atomic<bool> cancel_{false}, quiet_{false};
    std::atomic<bool> stopCheck_{false};  // see stop_check
    std::atomic<bool> askedAgain_{false}, usbCame_{false};
    std::atomic<int> percent_{0};

    Lock filesLock_;     // while a thread works with the files. Taken before lock_
    UpdateFiles files_;
    bool looked_ = false, tidied_ = false;  // these with filesLock_
    UpdateEnd lastEnd_ = UpdateEnd::Done;

    mutable Lock lock_;
    State state_;
    bool checkAgain_ = false;  // wanted after the one that is being stopped
    updates::Offer offer_;
    int walks_ = 0;                    // inside each other
    bool repairs_ = false;             // the app's folder has no program that starts, and gets one
    std::atomic<bool> leaves_{false};  // a game starts. Set with lock_ held
};

}  // namespace rb
#endif
