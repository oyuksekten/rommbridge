// RomMBridge for PSP: starts the console's parts, reads the buttons, shows App's View and runs App's threads. What it decides
// is in the files beside it, which the PC tests cover.
#include "../../ps3/source/request_log.hpp"
#include "choice.hpp"
#include "disk.hpp"
#include "ending.hpp"
#include "files_psp.hpp"
#include "input.hpp"
#include "log.hpp"
#include "net_psp.hpp"
#include "notices.hpp"
#include "osk_text.hpp"
#include "pilot.hpp"
#include "rb/romm.hpp"
#include "rb/worker_loop.hpp"
#include "rb_updates.hpp"
#include "screen_psp.hpp"
#include "shell.hpp"
#include "start_logo.hpp"
#include "start_psp.hpp"
#include "update_mark.hpp"
#include "usb.hpp"
#include "window_psp.hpp"

#include <psp/dns.hpp>

#include <kubridge.h>
#include <malloc.h>
#include <mbedtls/x509_crt.h>
#include <pspctrl.h>
#include <pspdisplay.h>
#include <pspkernel.h>
#include <psppower.h>
#include <pspusb.h>
#include <psputility.h>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

PSP_MODULE_INFO("RomMBridge", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_MAIN_THREAD_STACK_SIZE_KB(256);
// The heap takes everything except this much, which the threads' stacks and the network need.
PSP_HEAP_SIZE_KB(-1);
PSP_HEAP_THRESHOLD_SIZE_KB(4096);

namespace {

using rb::appName;

constexpr size_t KiB = 1024;
// How long the end waits for the threads: one can be in a slow write to the stick, or in the lookup of an address.
constexpr int64_t longestQuit = 20'000;
constexpr int64_t failureShown = 8'000;  // milliseconds for the text that a game did not start
constexpr int64_t viewEvery = 100, powerEvery = 100, reportEvery = 60'000;  // milliseconds

int64_t now() {
    static const uint64_t start = sceKernelGetSystemTimeWide();
    return static_cast<int64_t>((sceKernelGetSystemTimeWide() - start) / 1000);
}

// ---- The PSP's events, which come on a thread of their own

std::atomic<bool> exitAsked{false};
int exit_asked(int, int, void*) {
    exitAsked = true;
    return 0;
}
std::atomic<uint32_t> powerEvents{0};
int power_changed(int, int events, void*) {
    powerEvents |= static_cast<uint32_t>(events);
    return 0;
}

// What the PSP said to each of the two. Below 0 it is an error's number.
struct Callbacks {
    int exit = -1, power = -1;
    std::atomic<bool> known{false};
};
int callback_thread(SceSize, void* argument) {
    Callbacks& callbacks = **static_cast<Callbacks**>(argument);
    const SceUID exit = sceKernelCreateCallback("rb-exit", exit_asked, nullptr);
    callbacks.exit = exit < 0 ? exit : sceKernelRegisterExitCallback(exit);
    const SceUID power = sceKernelCreateCallback("rb-power", power_changed, nullptr);
    callbacks.power = power < 0 ? power : scePowerRegisterCallback(-1, power);  // -1: any free place, and its number comes back
    callbacks.known = true;
    for (;;) sceKernelSleepThreadCB();
}
// Returns when both are known: main locks the power switch only when somebody hears of it.
const Callbacks& register_callbacks() {
    static Callbacks callbacks;  // the thread stays until the end
    Callbacks* const argument = &callbacks;
    const SceUID thread = sceKernelCreateThread("rb-callbacks", callback_thread, 0x11, 0x1000, THREAD_ATTR_USER, nullptr);
    const int started = thread < 0 ? thread : sceKernelStartThread(thread, sizeof argument, const_cast<Callbacks**>(&argument));
    if (started < 0) {
        callbacks.exit = callbacks.power = started;
        return callbacks;
    }
    while (!callbacks.known) sceKernelDelayThread(1000);
    return callbacks;
}

// ---- Memory

// What the heap can grow to isn't told anywhere, so it is measured once, while there is only one thread.
class Heap {
public:
    void measure() {
        size_t low = 0, high = 64 << 20;
        while (high - low > 16 * KiB) {
            const size_t middle = (low + high) / 2;
            void* volatile block = std::malloc(middle);  // or the compiler leaves it out
            (block ? low : high) = middle;
            std::free(block);
        }
        total_ = static_cast<size_t>(mallinfo().uordblks) + low;
    }
    // Not all of it is one block.
    size_t free() const {
        const struct mallinfo now = mallinfo();
        const size_t arena = static_cast<size_t>(now.arena);
        return static_cast<size_t>(now.fordblks) + (total_ > arena ? total_ - arena : 0);
    }

private:
    size_t total_ = 0;
};

// ---- Threads. Made as pthreads, because only those have a place of their own for what a thrown exception needs.

class Thread {
public:
    // `run` has to stay until the thread has ended. priority: a higher number comes later.
    bool start(const std::function<void()>& run, int priority, size_t stack) {
        run_ = &run;
        priority_ = priority;
        ended_ = false;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, stack);
        started_ = pthread_create(&thread_, &attributes, main, this) == 0;
        pthread_attr_destroy(&attributes);
        if (!started_) ended_ = true;
        return started_;
    }
    bool ended() const { return ended_; }
    void join() {
        if (std::exchange(started_, false)) pthread_join(thread_, nullptr);
    }

private:
    static void* main(void* self) {
        Thread& thread = *static_cast<Thread*>(self);
        sceKernelChangeThreadPriority(sceKernelGetThreadId(), thread.priority_);
        (*thread.run_)();
        thread.ended_ = true;
        return nullptr;
    }

    const std::function<void()>* run_ = nullptr;
    int priority_ = 0;
    pthread_t thread_ = {};
    bool started_ = false;
    std::atomic<bool> ended_{true};
};
// The main thread has 32. Below the network's (42 and 48), which have to empty the radio. The workers share errno, and with one
// priority none of them gets in between another's call and its look at that.
constexpr int workerPriority = 50, logPriority = 60;
constexpr size_t workerStack = 256 * KiB, logStack = 64 * KiB;
// Before the main thread, as its pictures are due at a time. It mostly waits for the screen.
constexpr int logoPriority = 28;
constexpr size_t logoStack = 64 * KiB;

// ---- Small things

std::string small_file(const std::string& path, size_t most) {
    disk::Info info;
    int file = -1;
    if (disk::info(path, info) != disk::Error::None || info.bytes > most) return {};
    if (disk::open(path, disk::Mode::Read, file) != disk::Error::None) return {};
    std::string content(static_cast<size_t>(info.bytes), '\0');
    size_t got = 0;
    if (!disk::read(file, 0, content.data(), content.size(), got)) got = 0;
    disk::close(file);
    content.resize(got);
    return content;
}

bool circle_is_ok() {
    int cross = 1;
    return sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_BUTTON_SWAP, &cross) >= 0 && cross == 0;
}

// The build's setting, see docs/updates.md.
constexpr bool hasUpdates = sizeof RB_UPDATE_KEY > 1;
UsbAnswers ask_usb() {
    if constexpr (!hasUpdates) return {};
    else return {sceUsbGetState(), sceUsbGetDrvState(PSP_USBBUS_DRIVERNAME), sceUsbGetDrvState("USBStor_Driver")};
}
// Has to be in the program, whether the compiler sees a use for it or not. psp/build.sh looks for it.
[[gnu::used]] constexpr auto updateMark = update_mark<[] {
    return std::array<std::string_view, 4>{rb::appVersion, RB_UPDATE_URL, RB_UPDATE_CHANNEL, RB_UPDATE_KEY};
}>();

void full_speed() { scePowerSetClockFrequency(333, 333, 166); }

class Program {
public:
    // place: where updates go, when there are any.
    Program(std::string folder, std::optional<rb::UpdatePlace> place, const Callbacks& callbacks)
        : folder_(std::move(folder)), place_(std::move(place)), callbacks_(callbacks) {}

    void run() {
        heap_.measure();
        log_.add("---- start, PSP model, 0 is 1000, 1 is 2000, 2 is 3000, 4 is Go:", kuKernelGetModel());
        log_.add(ark_is_here() ? "Play is on, ARK's version:" : "Play is off, it needs ARK's version 4 or 5, and this is:", ark_version());
        if (callbacks_.exit < 0) log_.add("FAIL the callback for the end:", callbacks_.exit);
        if (callbacks_.power < 0) log_.add("FAIL the callback for power, so the switch isn't locked:", callbacks_.power);
        note_memory();
        full_speed();
        log_.step("start, next is the screen:");
        bool screen = display_.start();
        // Until ready or stop only the logo's thread uses the picture and the screen.
        if (screen) logo_.start(display_.picture());
        log_.step("start, next are the fonts:");
        screen = screen && shell_start();
        if (screen) {
            if (!logo_.plays()) {
                log_.add("no memory or no thread for the logo");
                show_message("Starting.", true);
            }
            start_app();
            note_memory();
            log_.step("start, next is the end of the logo:");
            logo_.ready();
            log_.write();
            while (!exitAsked && !game_is_wanted()) frame();
        } else {
            logo_.stop();
            log_.add("FAIL the picture or a font");
            log_.write();
        }
        quit();
    }

private:
    bool shell_start() {
        shell_.emplace(display_.picture(), decoder_, [this](const std::string& name) { return app_->cover(name); });
        shell_->set_logo(small_file(folder_ + "/assets/logo.png", 64 * KiB));
        return shell_->start(small_file(folder_ + "/fonts/IBMPlexSans-Regular.ttf", 512 * KiB),
                             small_file(folder_ + "/fonts/IBMPlexSans-SemiBold.ttf", 512 * KiB));
    }

    // Before there is an app, and at the end.
    void show_message(const std::string& message, bool waiting) {
        rb::View view;
        view.title = appName;
        view.message = message;
        view.waiting = waiting;
        view.warns = !waiting;
        try {
            if (shell_->draw(view, around(now()), now())) display_.show();
        } catch (const std::bad_alloc&) {
        }
        sceDisplayWaitVblankStart();
    }

    // What has to be right before anything else.
    std::string problem() {
        if (std::string model = model_problem(kuKernelGetModel()); !model.empty()) return model;
        const std::string roots = folder_ + "/assets/roots.pem";
        const int64_t start = now();
        mbedtls_x509_crt certificates;
        mbedtls_x509_crt_init(&certificates);
        const bool read = mbedtls_x509_crt_parse_file(&certificates, roots.c_str()) >= 0;
        mbedtls_x509_crt_free(&certificates);
        log_.add("certificates read in ms:", now() - start);
        if (!read) return file_problem("assets/roots.pem");
        if (getentropy(random_.data(), random_.size()) != 0) return random_problem();
        if (!decoder_.ready()) return no_room();
        return {};
    }
    static std::string no_room() {
        return std::string("The PSP has no room left to run ") + appName + ". Close " + appName + " and start it again.";
    }

    void start_app() {
        log_.step("start, next are the certificates:");
        problem_ = problem();
        if (!problem_.empty()) return;
        log_.step("start, next is the network:");
        log_.add("network start, 0 is good:", net::start());
        psp::dns_set_stop(&stopping_);
        log_.step("start, next is the Wi-Fi connection:");
        choice_.find();
        pilot_.wifi().chosen(choice_.id() != 0);
        if (choice_.id() == 0) choose_network();
        lock_switch(true);  // it only tells the app now, which saves first
        log_.step("start, next are the account and the queue:");
        app_ = std::make_unique<rb::App>(rb::Outside{
            .files = files_,
            .http =
                [this, next = size_t{0}]() mutable {
                    return rb::curl_http(folder_ + "/assets/roots.pem", &stopping_, &activities_.at(next++), psp::dns_name_missing);
                },
            .seconds = [] { return static_cast<uint64_t>(time(nullptr)); },
            .wait = [](int seconds) { sceKernelDelayThread(static_cast<SceUInt>(seconds) * 1'000'000); },
            .random = random_,
            .log = [this](const char* what, long long value) { log_.add(what, value); },
            .networkName = [this] { return choice_.network(); },
            .chooseNetwork = [this] { choose_network(); },
            .covers = &coverCounts_,
            .packCover = [this](const std::string& file, bool& later) {
                return pack_cover(file, later, [this] { return heap_.free(); }, &coverCounts_);
            },
            .unpackCover = [this](const std::string& saved, bool& later) {
                return cover_to_show(saved, later, [this] { return heap_.free(); });
            },
            .freeMemory = [this] { return uint64_t{heap_.free()}; },
            .startsGames = ark_is_here(),
            .extraMemoryOff = extra_memory_is_off,
            .lookupsEnd = psp::dns_set_own_stop,
            .updates = !place_ ? rb::Updates{}
                               : rb::Updates{.url = RB_UPDATE_URL,
                                             .channel = RB_UPDATE_CHANNEL,
                                             .key = RB_UPDATE_KEY,
                                             .place = *place_,
                                             .batteryLow = [this] { return batteryLow_.load(); },
                                             .usb = [this] {
                                                 return usbLog_.note(ask_usb(), [this](const char* what, long long value) { log_.add(what, value); });
                                             }},
            .textLines = [this](std::string_view text, bool fact, size_t most) { return layout::text_lines(shell_->fonts(), text, fact, most); }});
        app_->rejoin_with([this] {
            log_.add("Wi-Fi: leaving and joining again");
            pilot_.wifi().rejoin([] { sceKernelDelayThread(100'000); });
        });
        pilot_.set_app(app_.get());
        log_.step("start, next are the threads:");
        if (!start_threads()) problem_ = no_room();
    }

    bool start_threads() {
        const auto until_stopped = [this](std::function<bool()> work, int pauses) {
            return [this, work = std::move(work), pauses] {
                rb::work_until_stopped(
                    [&] {
                        try {
                            return work();
                        } catch (const std::bad_alloc&) {
                            ++shortMemory_;
                        } catch (const std::exception&) {
                            ++threadErrors_;
                        }
                        return false;  // the next round tries again
                    },
                    [&] { return stopping_.load(); },
                    [&] {
                        for (int i = 0; i < pauses && !stopping_; ++i) sceKernelDelayThread(100'000);
                    });
            };
        };
        runs_ = {until_stopped([this] { return app_->work(rb::Worker::Jobs); }, 1),
                 until_stopped([this] { return covers_round(*app_, decoder_, stopping_); }, 1),
                 until_stopped([this] { return app_->work(rb::Worker::Downloads); }, 10),
                 until_stopped(
                     [this] {
                         log_.write();
                         return false;
                     },
                     10)};
        for (size_t i = 0; i < threads_.size(); ++i) {
            const bool worker = i < 3;
            if (!threads_[i].start(runs_[i], worker ? workerPriority : logPriority, worker ? workerStack : logStack)) return false;
        }
        return true;
    }

    // ---- The connection that the player has chosen

    void choose_network() {
        choosing_ = true;
        pilot_.wifi().make_way();
    }
    void connections_closed(int64_t time) {
        const bool joined = net::radio().link == Radio::Link::Up;
        pilot_.wifi().window_closed(joined);  // first, because the rest needs memory
        log_.add("Wi-Fi window closed, result:", display_.result());
        log_.add("Wi-Fi window closed, joined:", joined);
        choice_.choose(joined);
        pilot_.wifi().chosen(choice_.id() != 0);  // before the save, which needs more memory and the stick
        if (choice_.id() == 0 && !joined) notice_.say(wifi_notice(Joiner::Trouble::NothingChosen), time);
        if (display_.result() < 0) notice_.say("The PSP's Wi-Fi window didn't open. Try again in Settings.", time);
        choice_.save();
    }

    // ---- Each frame

    void frame() {
        bool failed = true;
        try {
            update(now());
            failed = false;
        } catch (const std::bad_alloc&) {
            // This frame is left out, and with it perhaps a key. The next one draws all again.
            ++shortMemory_;
            shell_->forget();
            logo_.no_fade();
        } catch (const std::exception&) {
            ++frameErrors_;
            shell_->forget();
        }
        if (screen_.is_off()) sceKernelDelayThread(50'000);  // there may be no pictures to wait for
        else if (failed || !display_.open()) sceDisplayWaitVblankStart();  // an open window has waited, but for a frame that failed
    }

    void update(int64_t time) {
        if (time >= nextPower_) {
            nextPower_ = time + powerEvery;
            fly(time);
        }
        const bool pressed = use_buttons(time);
        if (app_) app_->tick();
        if (pressed || time >= nextView_) {
            nextView_ = time + viewEvery;
            look_at_app();
        }
        if (!logo_.fades() && use_windows(time)) look_at_app();
        requests_.look(time, [this](const char* what, long long value) { log_.add(what, value); });
        watch_drive(time);
        report(time);

        if (screen_.is_off()) return;
        const int64_t start = now();
        const bool changed = shell_->draw(view_, around(time), time);
        if (changed) slowestDrawing_ = std::max(slowestDrawing_, now() - start);
        if (display_.open()) {
            if (!display_.draw_window()) window_gone(now());
        } else if (changed) {
            if (logo_.fade_in()) note_memory();  // the logo's is given back
            else display_.show();
        }
    }

    void look_at_app() {
        if (app_ && problem_.empty()) {
            view_ = app_->view();
            return;
        }
        view_ = {};
        view_.title = appName;
        view_.message = problem_;
        view_.warns = true;
    }

    layout::Around around(int64_t time) {
        return {.wifi = pilot_.wifi().shown(),
                .battery = battery_,
                .charger = charger_,
                .circleIsOk = circleIsOk_,
                .notice = notice_.at(time),
                .covered = display_.open()};
    }

    // True when App was given a key.
    bool use_buttons(int64_t time) {
        SceCtrlData pad = {};
        sceCtrlPeekBufferPositive(&pad, 1);
        const uint32_t held = (pad.Buttons & allButtons) | stick_.arrow(pad.Lx, pad.Ly, time);
        const bool count = logo_.buttons_count();
        const std::vector<Press> keys = buttons_.press(held, time, view_, count && !display_.open() && !choosing_);
        if (app_ && problem_.empty())
            for (const Press& press : keys) app_->key(press.key, press.repeated);
        if (buttons_.screen_on()) {
            screen_.keep_on();
        } else if (!screen_.is_off() && !screen_.turn_off()) {
            buttons_.screen_is_on();
            notice_.say("The screen can't be turned off here.", time);
        }
        return !keys.empty();
    }

    // Power, Wi-Fi and the queue, see pilot.hpp.
    void fly(int64_t time) {
        battery_ = scePowerIsBatteryExist() ? scePowerGetBatteryLifePercent() : -1;
        if (battery_ < 0 || battery_ > 100) battery_ = -1;
        charger_ = scePowerIsPowerOnline() != 0;
        batteryLow_ = battery_ >= 0 && battery_ < lowBattery && !charger_;
        pilot_.step({.now = time,
                     .lastButton = buttons_.last_used(),
                     .battery = battery_,
                     .charger = charger_,
                     .working = view_.working,
                     .powerEvents = powerEvents.exchange(0),
                     .radio = net::radio()});
        const Joiner& wifi = pilot_.wifi();
        if (wifi.online() != online_) {
            online_ = wifi.online();
            log_.add("Wi-Fi joined:", online_);
        }
        if (wifi.trouble() != trouble_) {
            trouble_ = wifi.trouble();
            log_.add("Wi-Fi trouble, 0 is none, 1 switch off, 2 nothing chosen, 3 failed:", static_cast<int>(trouble_));
            if (app_ && !choosing_ && trouble_ != Joiner::Trouble::None) notice_.say(wifi_notice(trouble_), time);
        }
    }

    // True when that may have changed the View.
    bool use_windows(int64_t time) {
        if (!app_ || !problem_.empty()) return false;
        if (display_.open()) {
            if (osk_ && !request_.wanted(view_.keyboard) && !std::exchange(givenUp_, true)) display_.close_window();
            return false;
        }
        // Not while the screen is off: a window can't be seen then, and the PSP shows it with its pictures.
        if (screen_.is_off()) return false;
        if (choosing_) {
            if (!pilot_.wifi().way_is_clear()) return false;
            const int started = net::start();
            const int code = started < 0 ? started : display_.open_connections();
            choosing_ = false;
            if (code >= 0) return false;
            log_.add("FAIL the Wi-Fi window:", code);
            pilot_.wifi().window_closed(false);
            notice_.say("The PSP's Wi-Fi window didn't open. Try again in Settings.", time);
            return false;
        }
        if (!view_.keyboard) return false;
        osk_ = std::make_unique<OskText>(*view_.keyboard);
        request_.opened(*view_.keyboard);
        givenUp_ = false;
        if (const int code = display_.open_keyboard(*osk_); code < 0) {
            log_.add("FAIL the keyboard:", code);
            osk_.reset();
            keyboard_failed(time);
            return true;
        }
        return false;
    }

    void window_gone(int64_t time) {
        shell_->forget();
        nextView_ = 0;
        const std::unique_ptr<OskText> osk = std::move(osk_);
        if (!osk) return connections_closed(time);
        if (!request_.wanted(app_->view().keyboard)) return;
        const int result = display_.result();
        switch (osk->answer(result)) {
            case ps::Typed::Entered: return app_->text(osk->text(result));
            case ps::Typed::Cancelled: return app_->cancel_text();
            default: log_.add("FAIL the keyboard ended with:", result); return keyboard_failed(time);
        }
    }
    void keyboard_failed(int64_t time) {
        app_->cancel_text();
        notice_.say(std::string("The PSP's keyboard didn't open. Close ") + appName + " and start it again.", time);
    }

    void watch_drive(int64_t time) {
        if (!drive_.due(time)) return;
        const bool there = files_.present();  // App hears it at once
        if (drive_.seen(there, !pilot_.hurry(), display_.open(), time, notice_)) log_.add("the games' drive is there:", there);
    }

    void note_memory() {
        log_.add("free memory in KB:", static_cast<long long>(heap_.free() / KiB));
        log_.add("free outside the heap in KB:", static_cast<long long>(sceKernelTotalFreeMemSize() / KiB));
    }
    void report(int64_t time) {
        if (time < nextReport_) return;
        nextReport_ = time + reportEvery;
        note_memory();
        log_.add("slowest drawing in ms:", std::exchange(slowestDrawing_, 0));
        log_.add("battery in percent, -1 is none:", battery_);
        note_errors();
    }
    // At most once a minute, and at the end. Without the errors' own texts, because those can have something from the server.
    void note_errors() {
        if (const int count = shortMemory_.exchange(0); count > 0) log_.add("too little memory, times:", count);
        if (const int count = threadErrors_.exchange(0); count > 0) log_.add("FAIL other errors in the threads, times:", count);
        if (const int count = std::exchange(frameErrors_, 0); count > 0) log_.add("FAIL other errors in a frame, times:", count);
        if (const std::string line = coverCounts_.take(); !line.empty()) log_.add(line);
    }

    // ---- Sleep, for pilot.hpp

    void lock_switch(bool on) {
        if (switchLocked_ == on || (on && callbacks_.power < 0)) return;
        const int code = on ? scePowerLock(0) : scePowerUnlock(0);
        if (code < 0) log_.add(on ? "FAIL locking the power switch:" : "FAIL unlocking the power switch:", code);
        else switchLocked_ = on;
    }
    bool join() {
        log_.add("Wi-Fi: joining");
        return net::join(choice_.id());
    }
    // The PSP's own window has the network while it is open.
    void leave() {
        if (!display_.connections_open()) net::leave();
    }
    void prepare_sleep() {
        log_.add("going to sleep, battery in percent:", battery_);
        log_.pause();
    }
    void awake() {
        log_.resume();
        log_.add("awake");
        full_speed();
        screen_.turn_on();
        buttons_.screen_is_on();
        shell_->forget();
        drive_.woke();
    }

    // ---- The end

    bool game_is_wanted() {
        if (app_) game_ = app_->take_start();
        return game_.has_value();
    }
    // Also when a game is to be started in place of the app: only the last step is another one then.
    void quit() {
        const int64_t start = now();
        log_.add(game_ ? "the end was asked for, to start a game" : "the end was asked for");
        const std::string message = game_ ? "Starting " + game_->game : "Closing.";
        screen_.turn_on();
        stopping_ = true;
        pilot_.close();
        if (app_) app_->stop();
        if (display_.open()) display_.close_window();
        const auto all_ended = [this] { return std::ranges::all_of(threads_, &Thread::ended); };
        while ((!all_ended() || display_.open()) && now() - start < longestQuit) {
            if (display_.open()) {
                display_.draw_window();
                if (!display_.open()) shell_->forget();
            } else {
                show_message(message, true);
            }
        }
        const bool ended = all_ended();
        log_.add(ended ? "ended after ms:" : "FAIL ended without all threads after ms:", now() - start);
        for (size_t i = 0; i < threads_.size(); ++i)
            if (!threads_[i].ended()) log_.add("still running, 0 jobs, 1 covers, 2 downloads, 3 log:", static_cast<long long>(i));
        note_errors();
        const std::array<bool, 3> workersEnded = {threads_[0].ended(), threads_[1].ended(), threads_[2].ended()};
        if (game_) log_.add(GameStarter::line(*game_));
        end_app({.letGo =
                     [this] {
                         for (Thread& thread : threads_) thread.join();
                         // What Jobs would have finished, if it couldn't be started.
                         if (app_) app_->work(rb::Worker::Jobs);
                         if (!game_) shell_.reset();  // else it can still have to say that the start failed
                         app_.reset();
                         psp::dns_set_stop(nullptr);
                         net::stop();
                         display_.stop();
                     },
                 .screenOn =
                     [this] {
                         for (int i = 0; i < 10 && screen_.is_off(); ++i) {
                             screen_.turn_on();
                             sceKernelDelayThread(20'000);
                         }
                     },
                 .closeFiles = [this] { files_.drop(); },
                 .unlock = [this] { lock_switch(false); },
                 // Only when no thread can hang in the stick: this one would wait for it too, and the app never end. So the log can miss
                 // these lines.
                 .writeLog =
                     [this, &workersEnded] {
                         if (threads_.back().ended() && only_the_network_holds(activities_, workersEnded)) log_.write();
                     },
                 .sync =
                     [this] {
                         const std::string own = rb::games_drive(), other = game_->from.path.substr(0, own.size());
                         disk::sync(own);
                         if (other != own) disk::sync(other);
                     },
                 .start = [this](const rb::GameStart& game) { return starter_.start(game); },
                 .sayFailed =
                     [this](const char* text) {
                         shell_->forget();
                         const int64_t from = now();
                         do show_message(text, false);  // once at least: it stays on the screen when the end hangs
                         while (now() - from < failureShown && !exitAsked);
                     },
                 .exit = [] { sceKernelExitGame(); }},
                ended, game_ ? &*game_ : nullptr);
    }

    const std::string folder_;
    const std::optional<rb::UpdatePlace> place_;
    UsbLog usbLog_;
    const Callbacks& callbacks_;
    Heap heap_;
    Log log_{rb::data_folder() + "/app.log", rb::data_folder() + "/app.old.log", now};
    std::array<rb::Activity, 3> activities_;  // in the order of rb::Worker
    RequestLog requests_{activities_};
    Display display_;
    Thread logoThread_;
    StartLogo logo_{{.show =
                         [this] {
                             display_.show();
                             sceDisplayWaitVblankStart();
                         },
                     .spawn = [this](const std::function<void()>& run) { return logoThread_.start(run, logoPriority, logoStack); },
                     .join = [this] { logoThread_.join(); },
                     .quits = [] { return exitAsked.load(); },
                     .end =
                         [] {
                             scePowerUnlock(0);
                             sceKernelExitGame();
                         },
                     .longestQuit = longestQuit * 1000,
                     .microseconds = [] { return static_cast<int64_t>(sceKernelGetSystemTimeWide()); },
                     .sleep = [](int milliseconds) { sceKernelDelayThread(static_cast<SceUInt>(milliseconds) * 1000); },
                     .log = [this](const char* what, long long value) { log_.add(what, value); }}};
    Screen screen_{[this](const std::string& line) { log_.add(line); }};
    PspFiles files_;
    std::atomic<bool> stopping_{false};
    std::atomic<int> shortMemory_{0}, threadErrors_{0};  // since the last report
    int frameErrors_ = 0;
    std::array<uint8_t, 16> random_ = {};
    rb::CoverCounts coverCounts_;
    std::unique_ptr<rb::App> app_;
    std::optional<rb::GameStart> game_;  // the app ends for it
    GameStarter starter_{start_calls([this](const char* line) { log_.add(line); })};
    std::string problem_;
    Decoder decoder_{[this](const std::string& name) { return app_->icon(name); }, [this] { return heap_.free(); }};
    const bool circleIsOk_ = circle_is_ok();
    std::optional<Shell> shell_;
    Buttons buttons_{circleIsOk_};
    Stick stick_;
    Pilot pilot_{{.join = [this] { return join(); },
                  .leave = [this] { leave(); },
                  .stayAwake = [] { scePowerTick(PSP_POWER_TICK_SUSPEND); },
                  .prepare = [this] { prepare_sleep(); },
                  .lockSwitch = [this](bool on) { lock_switch(on); },
                  .sleep = [] { scePowerRequestSuspend(); },
                  .awake = [this] { awake(); }}};
    std::array<std::function<void()>, 4> runs_;
    std::array<Thread, 4> threads_;
    rb::View view_;
    Notice notice_;
    DriveWatch drive_;

    Choice choice_{files_, rb::data_folder() + "/wifi.txt",
                   {.saved = net::saved, .joined = net::joined, .log = [this](const char* what, long long value) { log_.add(what, value); }}};
    bool choosing_ = false;    // the PSP's Wi-Fi window comes as soon as Wi-Fi was left
    bool online_ = false;      // these two as in the log
    Joiner::Trouble trouble_ = Joiner::Trouble::None;

    std::unique_ptr<OskText> osk_;  // while the keyboard is open
    KeyboardRequest request_;
    bool givenUp_ = false;  // App has gone on, so the keyboard was told to close

    bool switchLocked_ = false;
    int battery_ = -1;
    bool charger_ = false;
    std::atomic<bool> batteryLow_{false};  // for an update
    int64_t nextPower_ = 0, nextView_ = 0, nextReport_ = reportEvery, slowestDrawing_ = 0;
};

}  // namespace

int main(int argc, char* argv[]) {
    now();
    const Callbacks& callbacks = register_callbacks();
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    // "ms0:/PSP/GAME/ROMMBRIDGE/EBOOT.PBP", or ef0: on a PSP Go.
    const std::string self = argc > 0 && argv[0] ? argv[0] : "";
    const size_t slash = self.rfind('/');
    std::string folder = slash == self.npos ? "ms0:/PSP/GAME/ROMMBRIDGE" : self.substr(0, slash);
    std::optional<rb::UpdatePlace> place;
    if constexpr (hasUpdates) {
        PspFiles files;
        // The version from before an update is in a folder of its own, and uses what is in the app's.
        if ((place = rb::update_place(files, self))) folder = place->folder;
    }
    rb::set_data_folder(folder + "/data");
    disk::make_folder(rb::data_folder());

    // Never deleted: a thread that didn't end in time still uses it.
    (new Program(folder, place, callbacks))->run();
    return 0;
}
