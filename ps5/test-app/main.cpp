// The console test app on the PS5: shows whether the helper runs, and the last button. It reads the helper's key, and writes only lines
// into its log.
#include <SDL2/SDL.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

#include "../shared.hpp"
#include "first_steps.hpp"
#include "ps/gfx.hpp"
#include "rb/hello_client.hpp"
#include "rb/name.hpp"

extern "C" {
int sceSystemServiceLoadExec(const char* path, const char** args);
extern const unsigned char rb_regular[], rb_regular_end[], rb_semibold[], rb_semibold_end[];
}

namespace {

using namespace std::chrono_literals;

constexpr sb::gfx::Color ground{0x10141AFF}, card{0x1E2630FF}, white{0xFFFFFFFF}, soft{0xA8B4C0FF};

std::string uptime(uint64_t seconds) {
    char text[48];
    std::snprintf(text, sizeof text, "%llu h %02llu min %02llu s", static_cast<unsigned long long>(seconds / 3600),
                  static_cast<unsigned long long>(seconds / 60 % 60), static_cast<unsigned long long>(seconds % 60));
    return text;
}

// Asks the helper in a thread of its own, so that the picture never waits for it.
class Helper {
public:
    ~Helper() {
        stop_ = true;
        thread_.join();
    }
    std::string text() {
        const std::lock_guard guard(mutex_);
        return text_;
    }

private:
    void ask() {
        const auto http = rb::curl_http("", &stop_);
        bool answered = false;
        while (!stop_) {
            const auto next = std::chrono::steady_clock::now() + 1s;
            const std::string key = rb::read_secret(rb::ps5::keyPath);
            const auto hello = key.empty() ? std::nullopt : rb::ask_hello(*http, rb::ps5::helloPort, key, 1s);
            const std::string text = hello ? hello->version + ", " + uptime(hello->seconds) : "no answer";
            if (hello && !answered) rb::ps5::say("the helper answered");
            answered = answered || hello;
            {
                const std::lock_guard guard(mutex_);
                text_ = text;
            }
            while (!stop_ && std::chrono::steady_clock::now() < next) std::this_thread::sleep_for(50ms);
        }
    }

    std::atomic<bool> stop_{false};
    std::mutex mutex_;
    std::string text_ = "asking...";
    std::thread thread_{[this] { ask(); }};
};

// As the controller has them. SDL gives them an Xbox controller's names.
const char* name_of(SDL_GameControllerButton button) {
    switch (button) {
        case SDL_CONTROLLER_BUTTON_A: return "Cross";
        case SDL_CONTROLLER_BUTTON_B: return "Circle";
        case SDL_CONTROLLER_BUTTON_X: return "Square";
        case SDL_CONTROLLER_BUTTON_Y: return "Triangle";
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return "L1";
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return "R1";
        case SDL_CONTROLLER_BUTTON_LEFTSTICK: return "L3";
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return "R3";
        case SDL_CONTROLLER_BUTTON_START: return "Options";
        case SDL_CONTROLLER_BUTTON_DPAD_UP: return "Up";
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return "Down";
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return "Left";
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return "Right";
        default: return "another one";
    }
}

// SDL gives L2 and R2 as axes, from 0 to 32767, with many events for each press.
class Trigger {
public:
    // True once for each press.
    bool pressed(int value) {
        const bool before = down_;
        if (value > 24'000) down_ = true;
        if (value < 8'000) down_ = false;
        return down_ && !before;
    }

private:
    bool down_ = false;
};

void draw(SDL_Renderer* renderer, const std::string& helper, const std::string& button) {
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    sb::gfx::fill(0, 0, sb::gfx::SCREEN_W, sb::gfx::SCREEN_H, ground);
    sb::gfx::text(64, 56, 34, sb::gfx::NO_WRAP, white, std::string(rb::appName) + " test");
    ps::gfx::fill_round(64, 140, 1152, 180, 14, card);
    sb::gfx::text(96, 172, 26, sb::gfx::NO_WRAP, white, "Helper: " + helper);
    sb::gfx::text(96, 240, 26, sb::gfx::NO_WRAP, white, button);
    sb::gfx::text(64, 648, 20, sb::gfx::NO_WRAP, soft, "Circle: close");
    ps::gfx::present(renderer);
}

// Until Circle, or until the console wants it to end.
void show(SDL_Renderer* renderer) {
    Helper helper;
    SDL_GameController* pad = nullptr;
    std::string button = "Last button: none yet";
    Trigger left, right;
    bool first = true;
    for (bool on = true; on;) {
        for (SDL_Event event{}; SDL_PollEvent(&event);) {
            if (event.type == SDL_QUIT) on = false;
            if (event.type == SDL_CONTROLLERDEVICEADDED && !pad) pad = SDL_GameControllerOpen(event.cdevice.which);
            if (event.type == SDL_CONTROLLERDEVICEREMOVED && pad &&
                event.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad))) {
                SDL_GameControllerClose(pad);
                pad = nullptr;
            }
            if (event.type == SDL_CONTROLLERAXISMOTION) {
                const auto axis = event.caxis.axis;
                if (axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT && left.pressed(event.caxis.value)) button = "Last button: L2";
                if (axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT && right.pressed(event.caxis.value)) button = "Last button: R2";
            }
            if (event.type == SDL_CONTROLLERBUTTONDOWN) {
                const auto pressed = static_cast<SDL_GameControllerButton>(event.cbutton.button);
                button = std::string("Last button: ") + name_of(pressed);
                if (pressed == SDL_CONTROLLER_BUTTON_B) on = false;
            }
        }
        draw(renderer, helper.text(), button);
        if (first) rb::ps5::say("the picture is there");
        first = false;
    }
    if (pad) SDL_GameControllerClose(pad);
}

int run() {
    rb::ps5::say("SDL_Init...");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        rb::ps5::say(SDL_GetError());
        return 1;
    }
    SDL_DisplayMode mode{};
    SDL_GetCurrentDisplayMode(0, &mode);
    SDL_Window* const window =
        SDL_CreateWindow(rb::appName, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, mode.w, mode.h, 0);
    SDL_Renderer* const renderer = window ? SDL_CreateRenderer(window, -1, 0) : nullptr;
    int width = 0, height = 0;
    const bool good = renderer && SDL_GetRendererOutputSize(renderer, &width, &height) == 0;
    rb::ps5::say(good ? "the window is open" : SDL_GetError());
    if (good) {
        ps::gfx::initialize(renderer, static_cast<float>(height) / sb::gfx::SCREEN_H);
        ps::gfx::fonts_start({rb_regular, rb_regular_end}, {rb_semibold, rb_semibold_end});
        show(renderer);
        ps::gfx::fonts_stop();
    }
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    return good ? 0 : 1;
}

}  // namespace

int main(int, char**) {
    const int result = rb::ps5::first_steps() ? run() : 1;
    rb::ps5::say(result == 0 ? "closed" : "ended without its picture");
    // A full-screen app has to tell the console that it ends.
    sceSystemServiceLoadExec("exit", nullptr);
    return result;
}
