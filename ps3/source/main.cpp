// RomMBridge for PS3: starts the console's parts, reads the pad, shows App's View and runs App's threads.
#include "counting_http.hpp"
#include "covers.hpp"
#include "disk.hpp"
#include "files_ps3.hpp"
#include "input.hpp"
#include "keyboard.hpp"
#include "log.hpp"
#include "lookup.hpp"
#include "overlay.hpp"
#include "ps/gfx.hpp"
#include "rb/app.hpp"
#include "rb/fade.hpp"
#include "rb/logo_player.hpp"
#include "rb/name.hpp"
#include "request_log.hpp"
#include "rsxutil.h"
#include "shell.hpp"

#include <io/pad.h>
#include <lv2/system.h>
#include <malloc.h>
#include <mbedtls/x509_crt.h>
#include <net/net.h>
#include <net/netctl.h>
#include <ppu-lv2.h>
#include <sys/process.h>
#include <sys/systime.h>
#include <sys/thread.h>
#include <sysmodule/sysmodule.h>
#include <sysutil/sysutil.h>
#include <sysutil/video.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <optional>
#include <utility>

SYS_PROCESS_PARAM(1001, 0x100000);

namespace {

using rb::appName;
const std::string appFolder = "/dev_hdd0/game/" RB_APP_ID "/USRDIR";
const std::string rootsPath = appFolder + "/assets/roots.pem";
const std::string logoPath = appFolder + "/assets/logo.png";
const std::string logPath = std::string(rb::data_folder()) + "/app.log";
const std::string oldLogPath = std::string(rb::data_folder()) + "/app.old.log";  // of the run before
const std::string olderLogPath = std::string(rb::data_folder()) + "/app.old2.log";  // trace: and of the one before that

constexpr size_t MiB = 1024 * 1024;
constexpr int longestText = 200;           // of an address or a search
// The longest wait for the threads. A late flip can add 200 ms, the RSX's last work 100 ms and the log's last lines 250 ms, so that
// quitting stays under 3 seconds.
constexpr int64_t quitMilliseconds = 2400;
constexpr int64_t noticeMilliseconds = 6000;
// The longest wait for the logo's thread, whose drawing takes 1.2 s. After it the console holds that thread, and the app can't start.
constexpr int64_t logoMilliseconds = 5000;
// For the log's last lines before the program is ended: after Quit Game, and after a failure, when nobody waits.
constexpr int64_t quitWriteMilliseconds = 250;
constexpr int64_t failureWriteMilliseconds = 3000;
static_assert(flipMilliseconds == FLIP_LIMIT_MS);

int64_t now() { return static_cast<int64_t>(disk::milliseconds()); }

Log* theLog = nullptr;  // for what takes only a plain function

long long free_kilobytes() {
    struct {
        u32 total, available;
    } info = {};
    lv2syscall1(352, reinterpret_cast<u64>(&info));  // sys_memory_get_user_memory_size
    return info.available / 1024;
}

// ---- The console's events. They come during sysUtilCheckCallback, on the thread that calls it: the logo's while that plays, else
// the main thread.

ps3::Keyboard keyboard;
Overlay overlay;
std::atomic<bool> exitAsked{false};
int64_t exitAskedAt = 0;  // written before exitAsked

void system_event(u64 status, u64, void*) {
    switch (status) {
        case SYSUTIL_EXIT_GAME:
            if (!exitAsked) exitAskedAt = now();
            exitAsked = true;
            theLog->event("quit asked:", 1);
            break;
        case SYSUTIL_MENU_OPEN:
        case SYSUTIL_MENU_CLOSE:
            overlay.menu(status == SYSUTIL_MENU_OPEN, now());
            theLog->event("PS menu open:", status == SYSUTIL_MENU_OPEN);
            break;
        case SYSUTIL_DRAW_BEGIN:
        case SYSUTIL_DRAW_END:
            overlay.system_draws(status == SYSUTIL_DRAW_BEGIN, now());
            theLog->event("system draws:", status == SYSUTIL_DRAW_BEGIN);
            break;
        default:
            try {
                keyboard.on_sysutil(status);
            } catch (const std::exception&) {
                // No memory for the text. It may not throw through the console's code, and the keyboard closes without a text.
            }
    }
}

// ---- The screen. SDL's software renderer draws in main memory, and each new frame is copied to the RSX's.

class Screen {
public:
    explicit Screen(Log& log) : log_(log) {}
    // shown: called when the ground is on the screen, before the fonts are read.
    bool start(const std::function<void()>& shown = [] {}) {
        if (SDL_Init(SDL_INIT_EVENTS) != 0) return false;
        void* host = memalign(MiB, HOST_SIZE);
        if (!host) return false;
        init_screen_step = [](const char* what) { theLog->step(what); };  // trace
        init_screen_value = [](const char* what, int value) { theLog->add(what, value); };  // trace
        // The CPU draws every pixel, so 720p: the PS3 or the TV makes it larger.
        if (const int made = init_screen_at(host, HOST_SIZE, VIDEO_RESOLUTION_720); made != 1) {
            // Without the RSX there will never be a picture. Going on would only look like a hang.
            if (made == 0) log_.event("FAIL the RSX hasn't answered, waited ms:", RSX_LIMIT_MS);
            else log_.event("FAIL the RSX hasn't started, error:", made);
            return false;
        }
        log_.step("start, next is the first picture:");
        setRenderTarget(curr_fb);
        started_ = true;
        canvas_ = SDL_CreateRGBSurfaceWithFormat(0, static_cast<int>(display_width), static_cast<int>(display_height), 32,
                                                 SDL_PIXELFORMAT_ARGB8888);
        renderer_ = canvas_ ? SDL_CreateSoftwareRenderer(canvas_) : nullptr;
        if (!renderer_) return false;
        const float scale = std::min(static_cast<float>(display_width) / 1280.0f, static_cast<float>(display_height) / 720.0f);
        ps::gfx::initialize(renderer_, scale);
        ps::gfx::set_menu_label("START");
        SDL_SetRenderDrawColor(renderer_, 0x11, 0x15, 0x1B, 255);  // SaveBridge's ground colour
        SDL_RenderClear(renderer_);
        show(now());
        shown();
        log_.step("start, next are the fonts:");
        return ps::gfx::fonts_start((appFolder + "/fonts/IBMPlexSans-Regular.ttf").c_str(),
                                    (appFolder + "/fonts/IBMPlexSans-SemiBold.ttf").c_str());
    }
    // Call it before drawing.
    void drawing() {
        if (fromLogo_) fade_.keep(canvas(), canvas_pixels());
        pictures_.drawing();
    }
    // Shows what was drawn. Waits for the screen's next picture. time: when this frame began.
    void show(int64_t time) {
        SDL_RenderPresent(renderer_);
        if (std::exchange(fromLogo_, false)) fade_in();
        pictures_.drawn();
        next_picture(time);
    }
    // Shows the canvas as it is, without SDL. For the start-up logo, on its thread, and the fade after it.
    bool show_canvas() {
        pictures_.drawn();
        next_picture(now());
        return !late_;
    }
    uint32_t* canvas() { return static_cast<uint32_t*>(canvas_->pixels); }
    size_t row_pixels() const { return static_cast<size_t>(canvas_->pitch) / 4; }
    // The canvas has the logo's last picture: the next drawing fades in from it.
    void fade_from_logo() { fromLogo_ = true; }
    // The last whole picture again: what the system draws over the app needs that. Also after a drawing was given up halfway.
    void show_again(int64_t time) { next_picture(time); }
    // The last flip hadn't come when a frame waited for it.
    bool flip_is_late() const { return late_; }
    void stop() {
        if (!started_ || late_) return;
        gcmSetWaitFlip(context);
        // Not without a limit, in case the RSX never answers.
        finish_rsx(100);
    }

private:
    friend class ::Pictures;  // calls the next three

    size_t canvas_pixels() const { return row_pixels() * static_cast<size_t>(canvas_->h); }
    void fade_in() {
        const int frames = fade_.run(canvas(), [] { return static_cast<int64_t>(sysGetSystemTime()); }, [this] {
            sysUtilCheckCallback();
            return !exitAsked && !overlay.open() && show_canvas();
        });
        log_.event("logo, pictures of the fade:", frames);
    }

    bool wait() { return waitflip() != 0; }
    void copy(Copy what) {
        look_.reset();
        copyMicroseconds_ = 0;
        std::optional<Pixels>& put = put_.at(curr_fb);
        if (renews_ && put) look_ = look_at(pixels_of(color_buffer[curr_fb], color_pitch), *put);
        if (what == Copy::None) return;
        const u64 start = sysGetSystemTime();
        if (what == Copy::Canvas) {
            copy_canvas();
            put = pixels_of(canvas_->pixels, static_cast<size_t>(canvas_->pitch));
        } else {
            std::memcpy(color_buffer[curr_fb], color_buffer[curr_fb ^ 1], static_cast<size_t>(display_height) * color_pitch);
            put = put_.at(curr_fb ^ 1);
        }
        copyMicroseconds_ = static_cast<int64_t>(sysGetSystemTime() - start);
    }
    void flip() { ::flip(); }

    void next_picture(int64_t time) {
        renews_ = overlay.renews(time) || pictures_.owes();
        const bool isNew = pictures_.fresh();  // before the flip; it can be a drawing that an earlier frame couldn't show
        late_ = !pictures_.flip(renews_, *this);
        if (late_) lateFlips_.add();
        const int64_t flipped = now();
        const auto tell = [this](const char* what, long long value) { log_.event(what, value); };
        lateFlips_.tell(flipped, tell);
        if (late_) return;
        watch_.flipped({flipped, isNew, look_, copyMicroseconds_}, overlay, renews_, tell);
    }
    static Pixels pixels_of(const void* picture, size_t pitch) {
        Pixels pixels;
        for (size_t i = 0; i < pixels.size(); ++i)
            pixels[i] = reinterpret_cast<const volatile u32*>(static_cast<const char*>(picture) + pixel_y(i, display_height) * pitch)[
                pixel_x(i, display_width)];
        return pixels;
    }
    void copy_canvas() {
        const size_t line = static_cast<size_t>(display_width) * 4;
        for (u32 y = 0; y < display_height; ++y)
            std::memcpy(reinterpret_cast<char*>(color_buffer[curr_fb]) + static_cast<size_t>(y) * color_pitch,
                        static_cast<const char*>(canvas_->pixels) + static_cast<size_t>(y) * static_cast<size_t>(canvas_->pitch),
                        line);
    }

    SDL_Surface* canvas_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    bool started_ = false;
    Pictures pictures_;
    bool late_ = false;
    Fade fade_;
    bool fromLogo_ = false;

    // For the log
    Log& log_;
    OverlayWatch watch_;
    LateFlips lateFlips_;
    std::array<std::optional<Pixels>, 2> put_;  // what the app last put into each buffer
    // Of the flip that is being made:
    bool renews_ = false;
    std::optional<Look> look_;
    int64_t copyMicroseconds_ = 0;
};

// ---- The pad

struct PadState {
    uint32_t held = 0;
    bool reported = false;  // something new since the last call
};
PadState read_pads() {
    static uint32_t held[MAX_PORT_NUM];
    padInfo2 info = {};
    ioPadGetInfo2(&info);
    PadState all;
    for (size_t port = 0; port < MAX_PORT_NUM; ++port) {
        if (!(info.port_status[port] & 1)) {
            held[port] = 0;
            continue;
        }
        padData data = {};
        // Without anything new since the last call the length is 0.
        if (ioPadGetData(static_cast<u32>(port), &data) == 0 && data.len > 0) {
            all.reported = true;
            held[port] = (data.BTN_UP ? PadUp : 0u) | (data.BTN_DOWN ? PadDown : 0u) | (data.BTN_LEFT ? PadLeft : 0u) |
                         (data.BTN_RIGHT ? PadRight : 0u) | (data.BTN_CROSS ? PadCross : 0u) |
                         (data.BTN_CIRCLE ? PadCircle : 0u) | (data.BTN_SQUARE ? PadSquare : 0u) |
                         (data.BTN_TRIANGLE ? PadTriangle : 0u) | (data.BTN_START ? PadStart : 0u) |
                         (data.BTN_L1 ? PadL1 : 0u) | (data.BTN_R1 ? PadR1 : 0u) | (data.BTN_L2 ? PadL2 : 0u) |
                         (data.BTN_R2 ? PadR2 : 0u) | (data.BTN_SELECT ? PadSelect : 0u) |
                         (data.BTN_R3 ? PadR3 : 0u);
            if (data.len >= 8) held[port] |= stick_arrow(static_cast<int>(data.ANA_L_H), static_cast<int>(data.ANA_L_V));
        }
        all.held |= held[port];
    }
    return all;
}

bool circle_is_ok() {
    s32 cross = 1;
    return sysUtilGetSystemParamInt(SYSUTIL_SYSTEMPARAM_ID_ENTER_BUTTON_ASSIGN, &cross) == 0 && cross == 0;
}

// ---- Threads

class Thread {
public:
    // `run` has to stay until the thread has ended.
    bool start(const char* name, s32 priority, const std::function<void()>& run) {
        run_ = &run;
        ended_ = false;
        started_ = sysThreadCreate(&thread_, main, this, priority, MiB, THREAD_JOINABLE, const_cast<char*>(name)) == 0;
        if (!started_) ended_ = true;
        return started_;
    }
    bool ended() const { return ended_; }
    void join() {
        u64 result = 0;
        if (started_) sysThreadJoin(thread_, &result);
        started_ = false;
    }

private:
    static void main(void* self) {
        Thread& thread = *static_cast<Thread*>(self);
        (*thread.run_)();
        thread.ended_ = true;
        sysThreadExit(0);
    }

    const std::function<void()>* run_ = nullptr;
    sys_ppu_thread_t thread_ = 0;
    bool started_ = false;
    std::atomic<bool> ended_{true};
};

// Ends the program after a hang, with the log's last lines when the drive takes them in time: it can be what hangs.
[[noreturn]] void end_program(int64_t limit) {
    static Thread thread;  // it can still be running at the end
    static const std::function<void()> write = [] { theLog->write(); };
    static std::atomic<bool> ending{false};
    if (exitAsked) limit = std::min(limit, quitWriteMilliseconds);
    const int64_t start = now();
    // The main thread and the logo's can both come here.
    if (ending.exchange(true)) usleep(static_cast<useconds_t>(limit) * 1000);
    else if (thread.start("rb last lines", 1000, write))
        while (!thread.ended() && now() - start < limit) usleep(5000);
    sysProcessExit(0);
}

// ---- The logo while the app starts (rb/logo_player.hpp)

class StartLogo {
public:
    StartLogo(Screen& screen, Log& log) : screen_(screen), log_(log) {}
    ~StartLogo() { stop(); }

    // Without memory or a thread the app starts without a logo. Until ready or stop only the logo's thread uses the screen and
    // takes the console's events.
    void start() {
        // trace: the first events are those of the whole start until here. Taken on this thread, before the logo's is there, so that
        // the log can say on the drive that this call has returned.
        log_.step("start, next are the first events:");
        sysUtilCheckCallback();
        // Nothing has begun that has to be ended, and without the logo's thread nobody else would see it soon.
        if (exitAsked) {
            screen_.stop();
            end_program(quitWriteMilliseconds);
        }
        log_.step("start, next is the logo:");
        try {
            const int unit = startup::mark_unit(static_cast<int>(display_height));
            const size_t side = static_cast<size_t>(unit) * 28;
            if (side > display_width) return;
            uint32_t* const corner = screen_.canvas() + (display_height - side) / 2 * screen_.row_pixels() + (display_width - side) / 2;
            player_.emplace(LogoPlayer::Screen{
                .pixels = corner,
                .rowPixels = screen_.row_pixels(),
                .unit = unit,
                .show = [this] { return screen_.show_canvas(); },
                .quitAsked =
                    [] {
                        sysUtilCheckCallback();
                        return exitAsked ? std::optional<int64_t>(exitAskedAt * 1000) : std::nullopt;  // the same clock
                    },
                // A step of the start hangs, in the drive or the network.
                .giveUp =
                    [this] {
                        screen_.stop();
                        end_program(quitWriteMilliseconds);
                    },
                .quitLimit = quitMilliseconds * 1000,
                // The console holds the logo's thread. That one may be at the RSX's commands, so nothing more for the screen.
                .hangs =
                    [this] {
                        log_.event("FAIL the logo's thread hasn't ended, waited ms:", logoMilliseconds);
                        end_program(failureWriteMilliseconds);
                    },
                .endLimit = logoMilliseconds * 1000,
                .microseconds = [] { return static_cast<int64_t>(sysGetSystemTime()); },
                .sleep = [](int milliseconds) { usleep(static_cast<useconds_t>(milliseconds) * 1000); }});
            // Before the main thread, as its pictures are due at a time. It mostly waits for the TV.
            player_->start([this](const std::function<void()>& run) { return thread_.start("rb logo", 1000, run); });
        } catch (const std::exception&) {
            player_.reset();
        }
    }
    // The app is ready: the first page can be drawn after this.
    void ready() {
        if (!player_) return;
        player_->ready();
        thread_.join();
        log_.event("logo, pictures:", player_->frames());
        log_.event("logo, longest time between two in ms:", player_->longest_gap() / 1000);
        log_.event("logo, longest drawing in us:", player_->longest_drawing());
        log_.event("logo, app ready after ms:", player_->ready_after() / 1000);
        if (player_->frames() > 0) screen_.fade_from_logo();
        player_.reset();
    }
    void stop() {
        if (!player_) return;
        player_->stop();
        thread_.join();
        player_.reset();
    }

private:
    Screen& screen_;
    Log& log_;
    Thread thread_;
    std::optional<LogoPlayer> player_;
};

// ---- What has to be right before anything else. Each gives the problem, or nothing.

std::string certificates_problem() {
    mbedtls_x509_crt roots;
    mbedtls_x509_crt_init(&roots);
    const bool read = mbedtls_x509_crt_parse_file(&roots, rootsPath.c_str()) >= 0;
    mbedtls_x509_crt_free(&roots);
    return read ? ""
                : std::string(appName) +
                      " can't read its file assets/roots.pem. It needs that file to check that it is talking to your server. "
                      "Install " + appName + " again.";
}

// Of at most 64 KB. Empty when it can't be read.
std::string small_file(const std::string& path) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return {};
    std::string content(64 * 1024, '\0');
    content.resize(std::fread(content.data(), 1, content.size(), file));
    std::fclose(file);
    return content;
}

class Program {
public:
    explicit Program(Log& log) : log_(log) {}
    // What to start in place of the app, if anything.
    std::optional<rb::Ps3Start> run() {
        log_.step("start, next are SDL and the memory for the screen:");
        ps3::Keyboard::set_log([](const char* line) { theLog->add(line); });
        const bool screen = screen_.start([this] { logo_.start(); });
        log_.add("free memory in KB:", free_kilobytes());
        if (screen) {
            log_.step("start, next is the files' module:");
            sysModuleLoad(SYSMODULE_FS);
            log_.step("start, next is the network:");
            const int net = netInitialize();
            log_.step("start, next is the network's state:");
            const int control = netCtlInit();
            log_.add("network start:", net != 0 ? net : control);
            log_.step("start, next are the app's files:");
            shell_.set_logo(small_file(logoPath));
            start_app();
            log_.add("started, free memory in KB:", free_kilobytes());
            log_.step("start, next is the end of the logo:");
            logo_.ready();
            while (!exitAsked) frame();
            quit();
            netCtlTerm();
            netDeinitialize();
        } else {
            logo_.stop();
            log_.event("FAIL the screen or a font:", 0);
            screen_.stop();
            end_program(failureWriteMilliseconds);
        }
        screen_.stop();
        // trace: the next run can come right after this one, and the console may still be busy with what this one leaves.
        log_.event("quit, all is closed, after ms:", now() - exitAskedAt);
        log_.write();
        return std::move(start_);
    }

private:
    void start_app() {
        log_.step("start, next are the certificates:");
        problem_ = certificates_problem();
        std::array<uint8_t, 16> random = {};
        if (problem_.empty() && sysGetRandomNumber(random.data(), random.size()) != 0)
            problem_ = "The PS3 gave no random numbers. Restart the PS3 and try again.";
        if (!problem_.empty()) return;
        log_.step("start, next are the account and the queue:");
        app_ = std::make_unique<rb::App>(rb::Outside{
            .files = files_,
            .http = [this, next = size_t{0}]() mutable -> std::unique_ptr<rb::Http> {
                const size_t thread = next++;
                auto http = rb::curl_http(rootsPath, &stopping_, &activities_.at(thread));
                if (thread != static_cast<size_t>(rb::Worker::Downloads)) return http;
                return std::make_unique<CountingHttp>(std::move(http), downloaded_);
            },
            .seconds =
                [] {
                    u64 seconds = 0, nanoseconds = 0;
                    sysGetCurrentTime(&seconds, &nanoseconds);
                    return static_cast<uint64_t>(seconds);
                },
            .wait = [](int seconds) { sleep(static_cast<unsigned>(seconds)); },
            .random = random,
            .log = [this](const char* what, long long value) { log_.add(what, value); },
            .smallCover = [this](std::string_view file) { return decoder_.small_cover(file); },
            .startsGames = true});
        log_.step("start, next are the threads:");
        if (!decoder_.ready() || !start_threads())
            problem_ = std::string("The PS3 has no room left to run ") + appName + ". Close " + appName + " and start it again.";
    }

    // The main thread has priority 1001, and a higher number comes later: the screen goes first.
    bool start_threads() {
        const auto worker = [this](rb::Worker which, useconds_t pause) {
            return [this, which, pause] {
                work_until_stopped([&] { return app_->work(which); }, [&] { return stopping_.load(); },
                                   [&] {
                                       // In short steps, so that quitting doesn't wait for it.
                                       for (useconds_t slept = 0; slept < pause && !stopping_; slept += 100000) usleep(100000);
                                   });
            };
        };
        runs_ = {worker(rb::Worker::Jobs, 100000), worker(rb::Worker::Covers, 100000), worker(rb::Worker::Downloads, 1000000),
                 [this] {
                     while (!stopping_) {
                         bool more = false;
                         try {
                             more = decoder_.work();
                         } catch (const std::exception&) {
                             // The memory is short. The shell asks for the picture again.
                         }
                         log_.write();
                         if (!more) usleep(50000);
                     }
                     log_.write();
                 }};
        return threads_[0].start("rb jobs", 1050, runs_[0]) && threads_[1].start("rb covers", 1100, runs_[1]) &&
               threads_[2].start("rb downloads", 1050, runs_[2]) && threads_[3].start("rb pictures", 1200, runs_[3]);
    }

    void frame() {
        const int64_t time = now();
        sysUtilCheckCallback();
        try {
            update(time);
        } catch (const std::exception&) {
            // The memory is short: this frame is left out, and with it perhaps a key. The next one draws all again.
            changed_ = true;
            skipped_.add();
            screen_.show_again(time);
        }
        look_at_requests(time);
        skipped_.tell(time, [this](int count) { return log_.add("short memory, skipped frames:", count); });
        report(time);
    }

    void update(int64_t time) {
        const bool listening = !overlay.open() && !keyboard.is_open();
        const PadState pads = read_pads();
        // What is held as the first page appears was pressed before anybody saw it.
        if (!pageSeen_) buttons_.ignore_held();
        pageSeen_ = pageShown_;
        const std::vector<rb::Key> keys = buttons_.press(pads.held, time, listening, pads.reported);

        rb::View view;
        if (problem_.empty()) {
            watch_network(time);
            for (const rb::Key key : keys) app_->key(key, buttons_.repeated(key));
            app_->tick();
            if (std::optional<rb::Ps3Start> start = app_->take_start(); start && !exitAsked) {
                start_ = std::move(start);
                exitAskedAt = time;
                exitAsked = true;
                log_.event("quit, to start a game, 1 with webMAN:", start_->program.empty());
            }
            view = app_->view();
            if (use_keyboard(view, time)) view = app_->view();
        } else {
            view.title = appName;
            view.message = problem_;
        }
        if (time >= noticeUntil_) notice_.clear();

        changed_ |= shell_.update(std::move(view), notice_, time);
        if (changed_ && overlay.may_draw(time, keyboard.is_open())) {
            screen_.drawing();
            shell_.draw();
            changed_ = false;
            const int64_t took = now() - time;
            slowestFrame_ = std::max(slowestFrame_, took);
            allFrames_ += took;
            ++drawn_;
            screen_.show(time);
            if (!std::exchange(pageShown_, true)) {
                log_.event("start, the first page is shown, its frame took ms:", now() - time);
                log_.started();
            }
        } else {
            screen_.show_again(time);
        }
    }

    // True when that changed the View.
    bool use_keyboard(const rb::View& view, int64_t time) {
        if (!keyboard.is_open()) {
            if (!view.keyboard) return false;
            request_.opened(*view.keyboard);
            if (keyboard.open(view.keyboard->title, view.keyboard->text, longestText)) return false;
            return keyboard_failed(time);
        }
        const bool wanted = request_.wanted(view.keyboard);
        if (!wanted) keyboard.close();
        switch (keyboard.poll()) {
            case ps::Typed::Open: return false;
            case ps::Typed::Entered:
                if (wanted) app_->text(keyboard.text());
                return wanted;
            case ps::Typed::Cancelled:
                if (wanted) app_->cancel_text();
                return wanted;
            case ps::Typed::Failed: break;
        }
        return wanted && keyboard_failed(time);
    }
    bool keyboard_failed(int64_t time) {
        app_->cancel_text();
        notice_ = std::string("The PS3's keyboard didn't open. Close ") + appName + " and start it again.";
        noticeUntil_ = time + noticeMilliseconds;
        return true;
    }

    void watch_network(int64_t time) {
        if (time < nextNetworkLook_) return;
        nextNetworkLook_ = time + 1000;
        s32 state = 0;
        const s32 error = netCtlGetState(&state);
        if (const s32 told = error != 0 ? error : state; told != networkState_) {
            networkState_ = told;
            log_.event("network state, 3 is ready:", told);
        }
        if (network_.is_back(error == 0 && state == NET_CTL_STATE_IPObtained)) app_->network_back();
    }

    void look_at_requests(int64_t time) {
        requests_.look(time, [this](const char* what, long long value) { log_.event(what, value); });
    }

    void report(int64_t time) {
        if (time < nextReport_) return;
        nextReport_ = time + 60000;
        const auto [atomic, flush] = files_.slowest();
        log_.add("slowest small write in ms:", static_cast<long long>(atomic));
        log_.add("slowest flush in ms:", static_cast<long long>(flush));
        log_.add("slowest frame in ms:", slowestFrame_);
        // Together these two say whether drawing slows a download down.
        if (const uint32_t bytes = downloaded_.exchange(0); bytes > 0) log_.add("downloaded in this minute, KB:", bytes >> 10);
        log_.add("frames drawn:", drawn_);
        if (drawn_ > 0) log_.add("average frame in ms:", allFrames_ / drawn_);  // of those that were drawn
        log_.add("free memory in KB:", free_kilobytes());
        slowestFrame_ = allFrames_ = drawn_ = 0;
    }

    // The console waits for this after Quit Game, so it ends soon after quitMilliseconds whatever the threads are doing.
    void quit() {
        const int64_t start = exitAskedAt;
        keyboard.abort();
        stopping_ = true;
        stopLookups = true;
        if (app_) app_->stop();
        const auto all_ended = [this] { return std::ranges::all_of(threads_, &Thread::ended); };
        while (!all_ended() && now() - start < quitMilliseconds) {
            sysUtilCheckCallback();
            look_at_requests(now());
            // After a late flip only the threads count: another wait for it could take longer than what is left.
            if (screen_.flip_is_late()) usleep(10000);
            else screen_.show_again(now());
        }
        const bool ended = all_ended();
        look_at_requests(now());
        // Only when no thread can hang in the drive: this one would wait for it too, and quitting wouldn't end. So the
        // log can miss its last lines, and never says that the pictures thread hasn't ended.
        const std::array<bool, 3> workersEnded = {threads_[0].ended(), threads_[1].ended(), threads_[2].ended()};
        if (threads_.back().ended() && only_the_network_holds(activities_, workersEnded)) {
            for (size_t i = 0; i < activities_.size(); ++i) {
                if (workersEnded[i]) continue;
                char what[80];
                std::snprintf(what, sizeof what, "%s has not ended, %s, after ms:", RequestLog::threads[i], step_name(activities_[i]));
                log_.event(what, now() - start);
            }
            if (!ended) log_.write();  // before the rest, in case that hangs after all
            // The disconnect that Jobs would have finished, had it ended in time or had there been memory for its thread.
            if (app_) app_->work(rb::Worker::Jobs);
            log_.add(ended ? "quit after ms:" : "quit without all threads after ms:", now() - start);
            log_.write();
        }
        if (!ended) {
            screen_.stop();
            sysProcessExit(0);
        }
        for (Thread& thread : threads_) thread.join();
        shell_.forget_pictures();
        app_.reset();
    }

    Log& log_;
    std::array<rb::Activity, 3> activities_;  // in the order of rb::Worker
    RequestLog requests_{activities_};
    std::atomic<uint32_t> downloaded_{0};  // bytes since the last report
    Screen screen_{log_};
    StartLogo logo_{screen_, log_};
    Ps3Files files_;
    std::atomic<bool> stopping_{false};
    std::unique_ptr<rb::App> app_;
    std::string problem_;
    std::optional<rb::Ps3Start> start_;
    CoverDecoder decoder_{[this](const Cover& cover) { return cover.icon ? app_->icon(cover.name) : app_->cover(cover.name); }};
    const bool circleIsOk_ = circle_is_ok();
    Shell shell_{decoder_, circleIsOk_};
    Buttons buttons_{circleIsOk_};
    KeyboardRequest request_;
    NetworkWatch network_;
    SkippedFrames skipped_;
    std::array<std::function<void()>, 4> runs_;
    std::array<Thread, 4> threads_;
    std::string notice_;
    s32 networkState_ = -1;  // the last one in the log
    int64_t noticeUntil_ = 0, nextNetworkLook_ = 0, nextReport_ = now() + 60000, slowestFrame_ = 0;
    int64_t allFrames_ = 0, drawn_ = 0;  // milliseconds, and how many
    bool changed_ = true;
    bool pageShown_ = false, pageSeen_ = false;  // the first page; seen: the buttons were read since then
};

}  // namespace

#ifndef RB_SPEED_TEST  // speed_ps3.cpp includes this file and has its own
int main() {
    disk::make_folder(std::string(rb::data_folder()));  // the log is in it
    static Log log(logPath, oldLogPath, olderLogPath);  // end_program can leave a thread at it
    theLog = &log;
    log.add("start, ms since the PS3 was turned on:", log.began());  // trace: with the log before, the time since the run before
    log.step("start, next are the console's events:");
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, system_event, nullptr);
    log.step("start, next are the pads:");
    ioPadInit(7);
    log.step("start, next are the program's parts:");
    const std::optional<rb::Ps3Start> start = Program(log).run();
    if (start && !start->program.empty()) {
        // As RetroArch starts one of its cores. The program itself becomes argv[0]. Comes back only when it can't be started.
        const char* arguments[] = {start->argument.c_str(), nullptr};
        sysProcessExitSpawn2(start->program.c_str(), arguments, nullptr, nullptr, 0, 1000, SYS_PROCESS_SPAWN_STACK_SIZE_1M);
        log.event("FAIL the emulator didn't start:", 0);
        log.write();
    }
    return 0;
}
#endif
