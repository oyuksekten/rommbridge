// Offline controller diagnostic. No browser, background worker, file access or network.
#include "pad.hpp"
#include "canvas.hpp"
#include "demo_renderer.hpp"
#include "version.hpp"

extern "C" {
uint64_t sceKernelGetProcessTime(void);
int sceSystemServiceLoadExec(const char*, const char**);
}

namespace {
using namespace rb::preview;
constexpr uint64_t second = 1'000'000;
enum class Phase { BeforeOpen, Active, Released, Confirm, Closing };
constinit Pad pad;
Phase phase = Phase::BeforeOpen;
uint64_t deadline = 0;
const char* notice = nullptr;
unsigned redraw = 3;
bool userInitialized = false, initialized = false;

void change(Phase next, uint64_t until = 0, const char* message = nullptr) {
    phase = next;
    deadline = until;
    notice = message;
    redraw = 3;
}

void update(uint64_t now) {
    if (!deadline && phase == Phase::BeforeOpen) deadline = now + 12 * second;
    if (deadline && now >= deadline) {
        if (phase == Phase::Closing) change(Phase::Active, 0, "Still running. Input will resume.");
        else change(Phase::Active);
    }
    if (phase != Phase::Active && phase != Phase::Confirm) return;
    if (!initialized) {
        if (!userInitialized) userInitialized = sceUserServiceInitialize(nullptr) >= 0;
        if (!userInitialized || scePadInit() < 0) {
            change(Phase::Released, now + 5 * second, "Controller setup failed. Waiting to retry.");
            return;
        }
        initialized = true;
    }
    const auto previous = pad.state();
    const auto* button = pad.poll(now);
    if (pad.state() != previous || (pad.interrupted() && pad.state() == Pad::State::Ready)) redraw = 3;
    if (pad.state() != Pad::State::Ready || pad.interrupted()) {
        if (phase == Phase::Confirm) change(Phase::Active);
        return;
    }
    if (!button) return;
    if (phase == Phase::Confirm) {
        // Two distinct button presses. Cancel on any other key, timeout or lost focus.
        if (button->key != Key::Options) return change(Phase::Active);
        if (!pad.release()) return change(Phase::Active, 0, "Controller release failed. Close cancelled.");
        change(Phase::Closing, now + 5 * second);
        // A failed request must not strand the user in a sleep loop or retry on its own.
        if (sceSystemServiceLoadExec("exit", nullptr) < 0)
            change(Phase::Released, now + second, "Close request failed. Restoring input.");
    } else if (button->key == Key::Cross) {
        if (pad.release()) change(Phase::Released, now + 12 * second);
        else change(Phase::Active, 0, "Controller release failed. Input remains active.");
    } else if (button->key == Key::Square) {
        change(Phase::Confirm, now + 8 * second);
    } else if (notice) change(Phase::Active);
}

struct Frame {
    ps5::demo::Canvas& target;
    void clear(uint32_t color) { target.clear(static_cast<ps5::demo::Color>(color)); }
    void fill(int x, int y, int w, int h, uint32_t color) {
        target.rectangle(x, y, w, h, static_cast<ps5::demo::Color>(color));
    }
};

const char* connection() {
    switch (pad.state()) {
        case Pad::State::Opening: return "Waiting for controller";
        case Pad::State::Ready: return "Controller active";
        case Pad::State::System: return "System has input";
        case Pad::State::Disconnected: return "Controller disconnected";
        case Pad::State::ReadError: return "Controller read failed";
        case Pad::State::CloseError: return "Controller release failed";
        default: return "No open controller";
    }
}

void draw(ps5::demo::Canvas& target, unsigned left) {
    Canvas<Frame> canvas{{target}};
    using UI = TvControls<Canvas<Frame>>;
    UI ui(canvas);
    canvas.clear(UI::ground);
    canvas.fill(0, 0, 1920, 146, UI::side);
    canvas.logo(124, 35);
    ui.text(224, 43, "RomMBridge", Font::Brand, UI::white, UI::side);
    ui.end(1792, 55, "PS5    /    CONTROLLER TEST", Font::Small, UI::mint, UI::side);
    const bool active = phase == Phase::Active;
    const bool confirm = phase == Phase::Confirm;
    const char* title = active ? connection() : confirm ? "Close the test?" :
        phase == Phase::Closing ? "Close requested" : phase == Phase::BeforeOpen ?
        "Before controller setup" : "Controller released";
    ui.text(132, 236, title, Font::Title);
    const char* detail = active ? "Try the PS button again. Check whether the control center opens." :
        confirm ? "Options requests a system exit. Circle keeps the test open." :
        phase == Phase::Closing ? "Waiting for the system to close the test." :
        "Try the PS button while RomMBridge has no controller open.";
    ui.text(132, 322, detail, Font::Regular, UI::quiet);
    ui.round(132, 448, 1656, 262, 22, UI::panel);
    ui.text(182, 490, "System focus signals", Font::Small, UI::quiet, UI::panel);
    ui.text(182, 553, ui.format("%u", pad.handoffs()), Font::Title, UI::mint, UI::panel);
    canvas.fill(862, 500, 2, 153, UI::line);
    ui.text(934, 490, active ? "Controller connection" : confirm ? "Auto-cancel" :
            phase == Phase::Closing ? "Wait limit" : "Input resumes in", Font::Small, UI::quiet, UI::panel);
    ui.text(934, 553, active ? (pad.open() ? "Open" : "Closed") : ui.format("%u s", left),
            Font::Title, UI::white, UI::panel);
    if (notice) ui.text(132, 759, notice, Font::Regular, 0xFFC078);
    canvas.fill(132, 910, 1656, 2, UI::line);
    ui.text(132, 961, "Offline   /   " RB_VERSION, Font::Small, UI::quiet);
    if (active && pad.state() == Pad::State::Ready)
        ui.end(1788, 961, "Cross   Release for 12 s          Square   Close test", Font::Small, UI::white);
    if (confirm) ui.end(1788, 961, "Circle   Cancel          Options   Confirm close", Font::Small, UI::white);
}

void frame(ps5::demo::Canvas& target) noexcept {
    const auto now = sceKernelGetProcessTime();
    update(now);
    static unsigned previous = 0;
    const unsigned left = deadline > now ? static_cast<unsigned>((deadline - now + second - 1) / second) : 0;
    if (left != previous) redraw = 3;
    previous = left;
    if (!redraw) return;
    --redraw;
    draw(target, left);
}
}  // namespace

int main() {
    ps5::demo::run_frames(frame, "");
}
