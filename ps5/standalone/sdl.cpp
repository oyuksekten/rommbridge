// SDL presentation for the offline, version check and read-only library builds.
#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include "canvas.hpp"
#include "sdl_memory.hpp"
#include "version.hpp"
#ifdef RB_PS_LIBRARY
#include "session.hpp"
#include "shared/ui/ps/tv_paint.hpp"
#endif
#if defined(RB_PS_VERSION_ONLY) || defined(RB_PS_LIBRARY)
#define RB_SDL_NETWORK
#endif
#ifdef RB_SDL_NETWORK
#include "heartbeat.hpp"
#include "system_keyboard.hpp"
#include <atomic>
#include <pthread.h>
#endif

#ifndef RB_SDL_PC
// As in SaveBridge test D, report USB keyboard support unavailable to SDL.
// System text dialogs work independently of USB input.
extern "C" int sceKeyboardInit() { return -1; }
extern "C" int sceKeyboardOpen(int, int, int, void*) { return -1; }
extern "C" int sceKeyboardReadState(int, void*) { return -1; }
extern "C" int sceKeyboardClose(int) { return -1; }
extern "C" int sceSystemServiceHideSplashScreen();
extern "C" int sceSystemServiceLoadExec(const char*, const char**);
extern "C" int sceSysmoduleLoadModule(uint16_t);
#endif

namespace {
using namespace rb::preview;
constexpr int width = 1920, height = 1080;
struct Surface {
    uint32_t* pixels;
    int stride;
    void clear(uint32_t color) { fill(0, 0, width, height, color); }
    void fill(int x, int y, int w, int h, uint32_t color) {
        if (x < 0 || y < 0 || w <= 0 || h <= 0 || x > width - w || y > height - h) return;
        for (int row = y; row < y + h; ++row) std::fill_n(pixels + row * stride + x, w, color);
    }
};

Key key(Uint8 b) {
    switch (b) {
        case SDL_CONTROLLER_BUTTON_A: return Key::Cross;
        case SDL_CONTROLLER_BUTTON_B: return Key::Circle;
        case SDL_CONTROLLER_BUTTON_X: return Key::Square;
        case SDL_CONTROLLER_BUTTON_Y: return Key::Triangle;
        case SDL_CONTROLLER_BUTTON_START: return Key::Options;
        case SDL_CONTROLLER_BUTTON_DPAD_UP: return Key::Up;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return Key::Down;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return Key::Left;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return Key::Right;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return Key::L1;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return Key::R1;
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return Key::Sort;
        case SDL_CONTROLLER_BUTTON_LEFTSTICK:
        case SDL_CONTROLLER_BUTTON_TOUCHPAD: return Key::View;
        default: return Key::Other;
    }
}

#ifdef RB_SDL_NETWORK
constexpr bool offline = false;
#else
constexpr bool offline = true;
#endif
struct App {
#ifdef RB_SDL_NETWORK
    // The native app lives until process exit. Only the frame loop mutates Screens.
    SystemKeyboard keyboard{};
    Uint32 resume_at = 0;
    bool settling = false;
    ServerAddress target{};
    CheckResult reply{};
#ifdef RB_PS_LIBRARY
    rb::tv::Browser browser{};
    rb::tv::Session session{};
    rb::tv::Request request{};
    rb::tv::Answer answer{};
    bool library_job = false;

    // Diagnostic checkpoints are local to this preview. Never display the server reply
    // until the user chooses to show it. The clock still expires a pending code.
    enum class Step { None, Device, Request, Show, Failed };
    Step step = Step::None;
    rb::tv::Panel prompt{};
    void checkpoint(Step next) {
        step = next;
        dirty = true;
        if (next == Step::None) return;
        prompt.title = "Pair with RomM";
        prompt.keys.count = 0;
        prompt.hint(rb::Key::Back, "Cancel");
        if (next == Step::Failed) {
            prompt.message = "Random bytes unavailable. Pairing stopped. Press Circle.";
            return;
        }
        prompt.hint(rb::Key::Ok, "Continue");
        if (next == Step::Device) prompt.message = "1 of 3   Create a temporary device ID on this PS5.";
        if (next == Step::Request) prompt.message = "2 of 3   Ask RomM for a pairing code.";
        if (next == Step::Show) prompt.message = "3 of 3   Show the private QR code. Do not share it.";
    }
    void step_input(Key k) {
        if (k == Key::Circle) {
            checkpoint(Step::None);
            browser.press(k);
        } else if (k == Key::Cross) {
            // Start remains queued here, so no worker can be using the session.
            if (step == Step::Device) checkpoint(session.prepare_device() ? Step::Request : Step::Failed);
            else if (step == Step::Request || step == Step::Show) checkpoint(Step::None);
        }
    }
#endif
    std::atomic<bool> completed{false};
    static void* check_server(void* arg) noexcept {
        auto& app = *static_cast<App*>(arg);
#ifdef RB_PS_LIBRARY
        if (app.library_job) app.answer = app.session.perform(app.request);
        else
#endif
            app.reply = heartbeat(app.target);
        app.completed.store(true, std::memory_order_release);
        return nullptr;
    }
    void update_network([[maybe_unused]] unsigned now) {
        if (completed.exchange(false, std::memory_order_acquire)) {
#ifdef RB_PS_LIBRARY
            if (library_job) {
                browser.accept(answer, now);
                if (request.action == rb::tv::Action::Start && browser.view().kind == rb::Kind::Pairing)
                    checkpoint(Step::Show);
                answer = {};
            } else
#endif
                screens.checked(reply);
            dirty = true;
        }
#ifdef RB_PS_LIBRARY
        if (browser.tick(now, step != Step::Show)) dirty = true;
        if (step == Step::Show && browser.view().kind != rb::Kind::Pairing) checkpoint(Step::None);
        if (step != Step::None) return;
        if (browser.active()) {
            if (!browser.take(request, now)) return;
            library_job = true;
        } else {
            if (!screens.take_check(target)) return;
            library_job = false;
        }
#else
        if (!screens.take_check(target)) return;
#endif
        pthread_t thread{};
        if (pthread_create(&thread, nullptr, check_server, this) == 0) pthread_detach(thread);
#ifdef RB_PS_LIBRARY
        else if (library_job) browser.worker_failed();
#endif
        else screens.checked({CheckState::Unavailable});
        dirty = true;
    }
#endif
#ifdef RB_PS_LIBRARY
    Screens screens{true, true};
#else
    Screens screens{true, false};
#endif
    SDL_GameController* pad = nullptr;
    SDL_JoystickID id = -1;
    bool focused = true, confirming = false, dirty = true;
    bool triggers[2]{};
    unsigned seconds = 0, until = 0;
    const char* last = "None yet";

    void cancel() {
        confirming = false;
        dirty = true;
        triggers[0] = triggers[1] = false;
    }
    void tick(unsigned now) {
#ifdef RB_SDL_NETWORK
        bool dismissed =
#ifdef RB_PS_LIBRARY
            browser.active() ? keyboard.poll(browser) :
#endif
            keyboard.poll(screens);
        if (dismissed) {
            dirty = true;
            settling = true;
            resume_at = SDL_GetTicks() + 250;
        }
        update_network(now);
#endif
        if (now == seconds) return;
        screens.advance(now - seconds);
        seconds = now;
        if (confirming) dirty = true;
        if (confirming && seconds >= until) cancel();
#ifdef RB_PS_LIBRARY
        if (browser.active()) return;
#endif
        if (screens.page() == Page::Settings || screens.running() >= 0) dirty = true;
    }
    bool event(const SDL_Event& e) {
        if (e.type == SDL_QUIT) return true;
        if (e.type == SDL_WINDOWEVENT) {
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) { focused = false; cancel(); }
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) { focused = true; cancel(); }
        }
        if (e.type == SDL_CONTROLLERDEVICEADDED && !pad) {
            pad = SDL_GameControllerOpen(e.cdevice.which);
            if (pad) id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad));
        }
        if (e.type == SDL_CONTROLLERDEVICEREMOVED && e.cdevice.which == id) {
            cancel();
            if (pad) SDL_GameControllerClose(pad);
            pad = nullptr;
            id = -1;
        }
        if (!focused || id < 0) return false;
#ifdef RB_SDL_NETWORK
        if (keyboard.active) return false;
        if (settling && !SDL_TICKS_PASSED(SDL_GetTicks(), resume_at)) return false;
        settling = false;
#endif
        Key k = Key::Other;
        if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.which == id) {
            k = key(e.cbutton.button);
            last = SDL_GameControllerGetStringForButton(static_cast<SDL_GameControllerButton>(e.cbutton.button));
            if (!last) last = "Unknown";
        } else if (e.type == SDL_CONTROLLERAXISMOTION && e.caxis.which == id &&
                   (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT)) {
            const int i = e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT;
            if (e.caxis.value < 8000) triggers[i] = false;
            if (triggers[i] || e.caxis.value < 16000) return false;
            triggers[i] = true;
            k = i ? Key::R2 : Key::L2;
            last = i ? "R2" : "L2";
        } else return false;
        dirty = true;
#ifdef RB_SDL_NETWORK
        if (keyboard.handle(k)) return false;
#endif
        if (confirming) {
            cancel();
            return k == Key::Square;
        }
#ifdef RB_PS_LIBRARY
        if (browser.active()) {
            if (step != Step::None) {
                step_input(k);
                return false;
            }
            const bool editing = browser.view().keyboard.has_value();
            browser.press(k);
            if (!editing && browser.view().keyboard && use_system_keyboard())
                keyboard.open(false, browser.draft());
            return false;
        }
        if (k == Key::Triangle && browser.start(screens)) {
            checkpoint(Step::Device);
            return false;
        }
#endif
        if (k == Key::Circle && screens.in_menu() && screens.page() == Page::Home && !screens.menu_row()) {
            confirming = true;
            until = seconds + 8;
        } else {
            if (offline && screens.page() == Page::Settings && !screens.in_menu() && screens.row() == 0 && k == Key::Cross)
                return false;
            const bool opening = screens.card() == Card::None;
            screens.press(k);
#ifdef RB_SDL_NETWORK
            if (opening && use_system_keyboard())
                keyboard.open(screens);
#else
            (void)opening;
#endif
        }
        return false;
    }
    bool use_system_keyboard() const {
        return !pad || !SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    }
    bool dialog_active() const {
#ifdef RB_SDL_NETWORK
        return keyboard.active;
#else
        return false;
#endif
    }
    bool paint(SDL_Texture* texture) {
        if (dialog_active()) return true;
        if (!dirty) return true;
        void* pixels = nullptr;
        int pitch = 0;
        if (SDL_LockTexture(texture, nullptr, &pixels, &pitch)) return false;
        Canvas<Surface> canvas{{static_cast<uint32_t*>(pixels), pitch / 4}};
#ifdef RB_SDL_NETWORK
        if (keyboard.correction) {
            using UI = TvControls<Canvas<Surface>>;
            UI ui(canvas);
            canvas.clear(UI::ground);
            ui.round(390, 374, 1140, 332, 24, UI::panel);
            ui.center(960, 430, "Check your entry", Font::Brand, UI::white, UI::panel);
            ui.center(960, 515, keyboard.correction, Font::Regular, UI::quiet, UI::panel);
            ui.center(960, 606, "Cross to edit    /    Circle to cancel", Font::Regular, UI::mint, UI::panel);
        } else
#endif
#ifdef RB_PS_LIBRARY
        if (browser.active()) rb::tv::draw_library(canvas, step == Step::None ? browser.view() : prompt, browser);
        else
#endif
            draw(canvas, screens, {"PS5 SDL", RB_VERSION, last, seconds, true, confirming, offline});
        if (confirming) {
            using UI = TvControls<Canvas<Surface>>;
            UI ui(canvas);
            ui.round(519, 385, 882, 310, 24, UI::line);
            ui.round(523, 389, 874, 302, 20, UI::panel);
            ui.center(960, 440, "Close RomMBridge?", Font::Brand, UI::white, UI::panel);
            ui.center(960, 525, "Square to close    /    Circle to go back", Font::Regular, UI::mint, UI::panel);
            ui.center(960, 600, ui.format("Cancels in %u seconds", until - seconds), Font::Small, UI::quiet, UI::panel);
        }
        SDL_UnlockTexture(texture);
        dirty = false;
        return true;
    }
};

#ifndef RB_SDL_PC
extern "C" int sceKernelSendNotificationRequest(uint32_t, void*, size_t, int);
void failed(const char* step, const char* detail) {
    // Same notification layout as the pinned renderer. No user data or network addresses.
    struct Notice { uint8_t reserved[45]; char message[3075]; };
    static Notice notice{};
    std::snprintf(notice.message, sizeof notice.message, "RomMBridge: %s failed. %.128s", step, detail ? detail : "");
    sceKernelSendNotificationRequest(0, &notice, sizeof notice, 0);
}
void run() {
    if (!rb::sdl_memory::install()) return failed("SDL memory setup", "");
    if (sceSysmoduleLoadModule(0x0096) < 0) return failed("keyboard module", "");
    if (SDL_Init(SDL_INIT_VIDEO)) return failed("video", SDL_GetError());
    SDL_DisplayMode mode{};
    if (SDL_GetCurrentDisplayMode(0, &mode)) return failed("display mode", SDL_GetError());
    auto* window = SDL_CreateWindow("RomMBridge", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, mode.w, mode.h, 0);
    auto* renderer = window ? SDL_CreateRenderer(window, -1, 0) : nullptr;
    if (!renderer) return failed(window ? "renderer" : "window", SDL_GetError());
    auto* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, width, height);
    if (!texture) return failed("1080p texture", SDL_GetError());
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER)) return failed("controller", SDL_GetError());
    static App app;
    for (;;) {
        app.tick(SDL_GetTicks() / 1000);
        // SDL's PS5 event pump would consume and terminate our dialog.
        for (SDL_Event event{}; !app.dialog_active() && SDL_PollEvent(&event);) {
            if (app.event(event)) {
                if (sceSystemServiceLoadExec("exit", nullptr) >= 0) SDL_Delay(1000);
                app.cancel();
                app.last = "Close did not finish";
                break;
            }
        }
        if (!app.paint(texture)) return failed("drawing", SDL_GetError());
        if (SDL_RenderCopy(renderer, texture, nullptr, nullptr)) return failed("display copy", SDL_GetError());
        SDL_RenderPresent(renderer);
    }
}
#endif
}  // namespace

#ifndef RB_SDL_PC
int main() {
    sceSystemServiceHideSplashScreen();
    run();
    sceSystemServiceLoadExec("exit", nullptr);
    for (;;) SDL_Delay(1000);
}
#endif
