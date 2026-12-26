// Compile the real SDL event and painting code with a software display.
#define RB_SDL_PC
#include "ps5/standalone/sdl.cpp"
#include <cassert>
#include <cstdio>

#ifdef RB_PS_LIBRARY
#include "ps_session_fixture.hpp"
#include <cstdarg>
// Inject storage failures only in the simulated title mount.
static bool short_read = false;
static int addressError = 0;
static bool denyRead = false;
extern "C" int __real_open(const char*, int, ...);
extern "C" int __wrap_open(const char* path, int flags, ...) {
    if (!(flags & O_CREAT)) return __real_open(path, flags);
    if (addressError && std::string_view(path).starts_with("/tmp/download0/")) {
        errno = addressError;
        return -1;
    }
    va_list args;
    va_start(args, flags);
    const int mode = va_arg(args, int);
    va_end(args);
    return __real_open(path, flags, mode);
}
extern "C" FILE* __real_fopen(const char*, const char*);
extern "C" FILE* __wrap_fopen(const char* path, const char* mode) {
    if (std::strcmp(path, "/dev/urandom") == 0) {
        if (fixture.randomFails) return nullptr;
        if (short_read) return __real_fopen("/dev/null", mode);
    }
    if (denyRead && std::string_view(path).starts_with("/tmp/download0/")) {
        errno = EACCES;
        return nullptr;
    }
    return __real_fopen(path, mode);
}
#endif
#ifdef RB_SDL_NETWORK
#include "ps_server_keys.hpp"
static bool available = false;
static wchar_t* input = nullptr;
static SceImeDialogStatus dialog{};
static SceImeDialogResult result{};
static int profile = 5;
int sceUserServiceGetForegroundUser(int* id) { *id = profile; return profile < 0 ? -1 : 0; }
int sceImeDialogInit(const SceImeDialogParam* p, void*) {
    assert(!input && p->userId == 5);
    assert(p->type == SceImeDialogParam::SCE_IME_TYPE_DEFAULT);
    if (!available) return -1;
    input = p->inputTextBuffer;
    dialog = SCE_IME_DIALOG_STATUS_RUNNING;
    return 0;
}
SceImeDialogStatus sceImeDialogGetStatus() { return dialog; }
int sceImeDialogGetResult(SceImeDialogResult* out) { *out = result; return 0; }
int sceImeDialogTerm() {
    assert(input);
    input[0] = 0; // The caller must own a copy before closing the dialog.
    input = nullptr;
    dialog = SCE_IME_DIALOG_STATUS_NONE;
    return 0;
}
#endif
#ifdef RB_PS_VERSION_ONLY
static std::atomic<int> calls{0};
static std::atomic<bool> respond{false};
rb::preview::CheckResult rb::preview::heartbeat(const ServerAddress& target) {
    assert(std::string_view(target.host) == "romm.example.org");
    const int n = ++calls;
    while (!respond.load()) SDL_Delay(1);
    if (n == 1) return {CheckState::Failed};
    return {CheckState::Ready, "5.5.2"};
}
#endif

#ifdef RB_TV_SERVICE
#include "tv_service_ui.hpp"
#else
int main() {
    using namespace rb::sdl_memory;
    assert(!zeroed(SIZE_MAX, 2));
    assert(!allocate(limit + 1));
    void* blocks[4]{};
    for (auto& block : blocks) {
        block = allocate(limit);
        assert(block && owner(block));
    }
    assert(!allocate(limit));
    std::memset(blocks[0], 42, 32);
    assert(!resize(blocks[0], limit + 1));
    assert(static_cast<unsigned char*>(blocks[0])[0] == 42);
    for (auto block : blocks) release(block);
    auto* clean = zeroed(1, limit);
    assert(clean && !static_cast<unsigned char*>(clean)[0]);
    release(clean);
    assert(install());
    assert(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) == 0);
    auto* surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_ABGR8888);
    auto* renderer = SDL_CreateSoftwareRenderer(surface);
    assert(renderer);
    auto* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, width, height);
    assert(texture);
    assert(slots[0].used && slots[1].used);
    Navigation held;
    held.button(Key::R1, 0);
    assert(held.repeat(399) == Key::Other && held.repeat(400) == Key::R1);
    assert(held.repeat(489) == Key::Other && held.repeat(490) == Key::R1);
    for (auto k : {Key::Cross, Key::Square, Key::Options, Key::Sort, Key::R2}) {
        held.button(k, 0);
        assert(held.repeat(1000) == Key::Other);
    }
    assert(held.axis(SDL_CONTROLLER_AXIS_LEFTX, 22000, 0) == Key::Right);
    assert(held.axis(SDL_CONTROLLER_AXIS_LEFTY, 22500, 5) == Key::Other);
    assert(held.axis(SDL_CONTROLLER_AXIS_LEFTY, 0, 10) == Key::Other);
    assert(held.axis(SDL_CONTROLLER_AXIS_LEFTX, 0, 20) == Key::Other);
    assert(held.repeat(800) == Key::Other);
    static App app;
    app.id = 7;
    auto press = [&](Uint8 button, int id = 7) {
        SDL_Event event{};
        event.type = SDL_CONTROLLERBUTTONDOWN;
        event.cbutton.which = id;
        event.cbutton.button = button;
        return app.event(event);
    };
    auto save = [&](const char* path) {
        assert(app.paint(texture));
        assert(!SDL_RenderCopy(renderer, texture, nullptr, nullptr));
        SDL_RenderPresent(renderer);
        auto* file = std::fopen(path, "wb");
        assert(file && std::fwrite(surface->pixels, surface->pitch, height, file) == height);
        std::fclose(file);
    };
    constexpr auto circle = SDL_CONTROLLER_BUTTON_B;
    constexpr auto square = SDL_CONTROLLER_BUTTON_X;
#ifdef RB_SDL_NETWORK
    auto finish = [&](const wchar_t* value, bool cancel = false) {
        assert(app.dialog_active() && input);
        app.tick(app.seconds);
        assert(app.dialog_active());
        std::wcscpy(input, value);
        result.outcome = cancel ? SceImeDialogResult::SCE_IME_DIALOG_END_STATUS_USER_CANCELED
                                : SceImeDialogResult::SCE_IME_DIALOG_END_STATUS_OK;
        dialog = SCE_IME_DIALOG_STATUS_FINISHED;
        app.tick(app.seconds);
        assert(!app.dialog_active() && !input);
        press(circle);
        assert(!app.confirming);
        app.resume_at = SDL_GetTicks();
    };
#ifndef RB_PS_LIBRARY
    available = true;
    press(SDL_CONTROLLER_BUTTON_Y);
    finish(L"Test", true);
    press(SDL_CONTROLLER_BUTTON_Y);
    finish(L"Test\u00e9");
    assert(app.keyboard.correction);
    press(SDL_CONTROLLER_BUTTON_A);
    assert(input && std::wstring_view(input) == L"Test\u00e9");
    finish(L"Test", true);
    assert(app.screens.page() == Page::Home && app.screens.card() == Card::None);
    press(SDL_CONTROLLER_BUTTON_Y);
    finish(L"Game 2");
    assert(app.screens.page() == Page::Library && std::string_view(app.screens.query()) == "GAME 2");
    press(SDL_CONTROLLER_BUTTON_Y);
    assert(std::wstring_view(input) == L"GAME 2");
    finish(L"different", true);
    assert(std::string_view(app.screens.query()) == "GAME 2");
    press(circle);
    available = false;
#endif
#endif
#ifdef RB_PS_LIBRARY
    save("library-start.rgba");
    struct stat info{};
    assert(lstat("/tmp/download0", &info) != 0 && errno == ENOENT);
    press(SDL_CONTROLLER_BUTTON_START);
    assert(std::string_view(app.preferences.status()).find("missing") != std::string_view::npos);
    assert(lstat("/tmp/download0", &info) != 0 && errno == ENOENT);
    assert(mkdir("/tmp/download0", 0700) == 0);
    addressError = EACCES;
    press(SDL_CONTROLLER_BUTTON_START);
    assert(std::string_view(app.preferences.status()).find("denied") != std::string_view::npos);
    addressError = 0;
    press(SDL_CONTROLLER_BUTTON_START);
    assert(std::string_view(app.preferences.status()).starts_with("Storage test passed"));
    assert(lstat("/tmp/download0/check-v1-00000005.txt", &info) != 0 && errno == ENOENT);
    assert(!fixture.sends && !*app.preferences.saved().host);
    save("library-storage.rgba");
    press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    press(SDL_CONTROLLER_BUTTON_Y);
    assert(!app.browser.active() && app.screens.row() == 0);
#else
    save("home.rgba");
    press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    press(SDL_CONTROLLER_BUTTON_A);
    assert(app.screens.page() == Page::Library && app.screens.console() == 1);
    save("library.rgba");
    press(SDL_CONTROLLER_BUTTON_LEFTSTICK);
    assert(app.screens.list());
    press(circle);
    press(circle);
    assert(app.screens.in_menu());
#endif
    press(circle);
    assert(app.confirming);
    save("close.rgba");
    assert(!press(square, 8) && app.confirming);
    SDL_Event focus{};
    focus.type = SDL_WINDOWEVENT;
    focus.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    app.event(focus);
    assert(!app.confirming && !press(square));
    focus.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    app.event(focus);
    press(circle);
    app.tick(8);
    assert(!app.confirming);
    press(circle);
    assert(!press(circle) && !app.confirming);
    press(circle);
    assert(press(square));
#ifndef RB_PS_LIBRARY
    for (int i = 0; i < 3; ++i) press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    press(SDL_CONTROLLER_BUTTON_A);
#endif
    assert(app.screens.page() == Page::Settings);
    press(SDL_CONTROLLER_BUTTON_A);
#ifdef RB_PS_LIBRARY
    fixture.platform = "ps5";
    auto drain = [&](unsigned now) {
        app.tick(now);
        for (int i = 0; i < 5000 && (app.screens.checking() || app.browser.busy() || app.art_job); ++i) {
            SDL_Delay(1);
            app.tick(now);
        }
        assert(!app.screens.checking() && !app.browser.busy() && !app.art_job && !check::failed);
    };
    press(circle);
    available = true;
    press(SDL_CONTROLLER_BUTTON_A);
    finish(L"bad/path");
    assert(app.keyboard.correction && !fixture.sends);
    press(SDL_CONTROLLER_BUTTON_A);
    assert(input && std::wstring_view(input) == L"bad/path");
    const auto url = base() + "/ ";
    finish(std::wstring(url.begin(), url.end()).c_str());
    drain(9);
    assert(app.screens.can_pair() && fixture.sends == 1 && !app.browser.active());

    profile = -1;
    assert(!rb::tv::Preferences{}.remember(app.screens.server()));
    profile = 5;
    for (int error : {ENOENT, EACCES, EROFS}) {
        addressError = error;
        press(square);
        assert(!*app.preferences.saved().host);
        std::string_view message(app.preferences.status());
        assert(message.find(error == ENOENT ? "missing" : error == EACCES ? "denied" : "read-only") != message.npos);
    }
    addressError = 0;
    denyRead = true;
    press(square);
    assert(!*app.preferences.saved().host && std::string_view(app.preferences.status()).find("reopen") != std::string_view::npos);
    denyRead = false;
    press(square);
    assert(std::string_view(app.preferences.saved().host) == host());
    save("library-ready.rgba");
    assert(lstat("/tmp/download0/server-v1-00000005.txt", &info) == 0 && S_ISREG(info.st_mode));
    press(SDL_CONTROLLER_BUTTON_START);
    assert(std::string_view(app.preferences.saved().host) == host());
    assert((info.st_mode & 077) == 0);
    profile = 6;
    assert(!app.preferences.remember({}));
    rb::tv::Preferences second;
    assert(!*second.saved().host);
    ServerAddress other{};
    std::strcpy(other.host, "second.example");
    assert(second.remember(other));
    profile = 5;
    {
        static App reopened;
        assert(std::string_view(reopened.screens.server().host) == host());
        assert(!reopened.screens.can_pair() && !reopened.screens.checking() && fixture.sends == 1);
        assert(reopened.preferences.remember({}));
        assert(!*rb::tv::Preferences{}.saved().host);
        profile = 6;
        assert(std::string_view(rb::tv::Preferences{}.saved().host) == "second.example");
        profile = 5;
    }

    constexpr auto cross = SDL_CONTROLLER_BUTTON_A;
    constexpr auto triangle = SDL_CONTROLLER_BUTTON_Y;
    const auto& v = app.browser.view();
    fixture.randomFails = true;
    press(triangle);
    drain(9);
    assert(v.kind == rb::Kind::Rows && !v.message.empty() && fixture.sends == 1);
    press(circle);
    assert(!app.browser.active());
    fixture.randomFails = false;
    short_read = true;
    press(triangle);
    drain(9);
    assert(v.kind == rb::Kind::Rows && !v.message.empty() && fixture.sends == 1);
    press(circle);
    short_read = false;
    press(triangle);
    press(circle);
    drain(9);
    assert(!app.browser.active() && fixture.sends == 1);
    press(triangle);
    drain(10);
    assert(v.kind == rb::Kind::Pairing && fixture.sends == 2);
    save("library-pair.rgba");
    drain(15);
    assert(v.kind == rb::Kind::Pairing);
    drain(20);
    assert(v.kind == rb::Kind::Home && v.tiles.size() == 2 && v.qr.empty());
    press(SDL_CONTROLLER_BUTTON_LEFTSTICK);
    assert(v.kind == rb::Kind::Card);
    save("library-settings.rgba");
    press(circle);
    press(square);
    drain(20);
    assert(v.kind == rb::Kind::Home && v.tiles.size() == 2 && fixture.url.ends_with("/platforms"));
    save("library-shelves.rgba");
    const auto beforeHome = fixture.sends;
    press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    press(cross);
    assert(v.kind == rb::Kind::Downloads && !v.total);
    press(circle);
    press(SDL_CONTROLLER_BUTTON_DPAD_UP);
    assert(v.kind == rb::Kind::Home && fixture.sends == beforeHome);
    save("library-recent-focus.rgba");
    press(cross);
    drain(20);
    assert(v.kind == rb::Kind::Library && std::string_view(v.title) == "Recently added");
    assert(fixture.url.find("order_by=created_at&order_dir=desc") != std::string::npos);
    assert(fixture.url.find("platform_ids=") != fixture.url.rfind("platform_ids="));
    save("library-recent.rgba");
    press(circle);
    assert(v.kind == rb::Kind::Home && v.homeRow == rb::tv::Panel::HomeRow::Recent);
    press(SDL_CONTROLLER_BUTTON_DPAD_UP);
    press(SDL_CONTROLLER_BUTTON_A);
    drain(21);
    assert(v.kind == rb::Kind::Library && v.total == 10 && v.order == 0);
    save("library-games.rgba");
    SDL_Event stick{};
    stick.type = SDL_CONTROLLERAXISMOTION;
    stick.caxis.which = 7;
    stick.caxis.axis = SDL_CONTROLLER_AXIS_LEFTY;
    stick.caxis.value = 24000;
    app.event(stick);
    assert(v.cursor == 1);
    stick.caxis.value = 0;
    app.event(stick);
    press(SDL_CONTROLLER_BUTTON_DPAD_UP);
    assert(v.cursor == 0);
    press(square);
    press(SDL_CONTROLLER_BUTTON_START);
    assert(v.kind == rb::Kind::Downloads && v.total == 1);
    save("library-selected.rgba");
    press(cross);
    drain(21);
    assert(std::string_view(v.message).starts_with("1 of 1"));
    save("library-checked.rgba");
    press(square);
    press(circle);
    assert(!v.selected && v.kind == rb::Kind::Library);
    press(SDL_CONTROLLER_BUTTON_LEFTSTICK);
    assert(v.grid);
    const unsigned char png[] = {
        137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,4,0,0,0,181,28,12,2,
        0,0,0,11,73,68,65,84,120,218,99,252,255,31,0,3,3,2,0,239,162,165,91,0,0,0,0,73,69,78,68,174,66,96,130
    };
    fixture.substitute(200, std::string(reinterpret_cast<const char*>(png), sizeof png));
    drain(21);
    const auto* first = rb::art::cache.find(v.cells[0].id);
    assert(first && first->width == 192);
    const auto* invalid = rb::art::cache.find(v.cells[1].id);
    assert(invalid && !invalid->width);
    const auto loaded = fixture.sends;
    drain(21);
    assert(loaded == fixture.sends);
    save("library-grid.rgba");
    press(SDL_CONTROLLER_BUTTON_RIGHTSTICK);
    press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    assert(v.sorting == 1);
    save("library-sort.rgba");
    press(circle);
    press(SDL_CONTROLLER_BUTTON_LEFTSTICK);
    available = true;
    press(SDL_CONTROLLER_BUTTON_Y);
    finish(L"A&B + 2");
    drain(22);
    assert(fixture.url.ends_with("search_term=A%26B%20%2B%202"));
    press(SDL_CONTROLLER_BUTTON_Y);
    assert(std::wstring_view(input) == L"A&B + 2");
    finish(L"Amber");
    drain(23);
    assert(v.total == 1 && std::string_view(v.cells[0].name) == "Amber Sky");
    press(SDL_CONTROLLER_BUTTON_Y);
    finish(L"other", true);
    assert(!app.browser.busy() && !v.keyboard && v.total == 1);
    press(SDL_CONTROLLER_BUTTON_A);
    drain(24);
    assert(v.kind == rb::Kind::Game);
    press(triangle);
    assert(v.favorite && v.favorites == 1);
    save("library-files.rgba");
    press(circle);
    press(circle);
    press(cross);
    fixture.substitute(200, R"({"total":2,"items":[
        {"id":400,"platform_id":44,"platform_slug":"ps4","missing_from_fs":false,
         "name":"Alpine Lake and the Lost Expedition - The Complete Collection Volume Two - Winter Edition",
         "files":[{"file_name":"lake.pkg","missing_from_fs":false,"file_size_bytes":1048576}]},
        {"id":401,"platform_id":44,"platform_slug":"ps4","missing_from_fs":false,
         "name":"Alpine Lake and the Lost Expedition - The Complete Collection Volume Two - Summer Edition",
         "files":[{"file_name":"guide.pdf","missing_from_fs":false,"file_size_bytes":123}]}
    ]})");
    drain(24);
    assert(v.cells.size() == 2);
    save("library-long.rgba");
    press(cross);
    fixture.substitute(200, R"({"id":400,"platform_id":44,"platform_slug":"ps4","missing_from_fs":false,
        "name":"Alpine Lake and the Lost Expedition - The Complete Collection Volume Two - Winter Edition",
        "summary":"Follow the old mountain railway to a frozen lake. Repair the weather stations and bring the expedition home before the pass closes for winter.",
        "files":[{"file_name":"Alpine_Lake_and_the_Lost_Expedition_Complete_Collection_Volume_Two_Winter_Edition_Extra_Long_File_Name.pkg",
                  "missing_from_fs":false,"file_size_bytes":1048576}]})");
    drain(24);
    assert(v.kind == rb::Kind::Game);
    assert(v.gameId == 400 && std::string_view(v.console) == "PS4");
    assert(std::string_view(v.summary).starts_with("Follow the old mountain railway"));
    assert(std::string_view(v.rows[0].detail) == "Missing file ID");
    save("library-long-files.rgba");
    press(circle);
    press(circle);
    press(circle);
    press(square);
    drain(25);
    assert(!app.browser.active() && fixture.revoked == 1 && app.screens.can_pair());
    press(triangle);
    drain(26);
    assert(v.kind == rb::Kind::Pairing);
    const int before = fixture.sends;
    press(circle);
    drain(41);
    assert(!app.browser.active() && v.qr.empty() && fixture.sends == before);
    press(triangle);
    drain(42);
    assert(v.kind == rb::Kind::Pairing);
    drain(642);
    assert(v.qr.empty() && !v.message.empty());
    press(circle);
    assert(!app.browser.active());
#elif defined(RB_PS_VERSION_ONLY)
    assert(app.screens.card() == Card::Server);
    rb::preview::enter_address(app.screens, "romm.example.org");
    assert(!calls);
    press(SDL_CONTROLLER_BUTTON_START);
    app.tick(9);
    assert(app.screens.checking());
    save("checking.rgba");
    press(SDL_CONTROLLER_BUTTON_A);
    assert(app.screens.card() == Card::None);
    press(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    assert(app.screens.row() == 1);
    press(SDL_CONTROLLER_BUTTON_DPAD_UP);
    respond = true;
    auto wait = [&] {
        for (int i = 0; i < 2000 && app.screens.checking(); ++i) {
            SDL_Delay(1);
            app.tick(9);
        }
        assert(!app.screens.checking() && !app.screens.can_pair());
    };
    wait();
    assert(calls == 1 && app.screens.check().state == CheckState::Failed);
    save("failed.rgba");
    available = true;
    press(SDL_CONTROLLER_BUTTON_A);
    assert(std::wstring_view(input) == L"romm.example.org");
    finish(L"other.example.org", true);
    assert(calls == 1 && std::string_view(app.screens.server().host) == "romm.example.org");
    for (auto bad : {L"http://example.org", L"https://example.org/path", L"https://user@example.org",
                     L"https://https://example.org", L"https://example.org?test", L"https://example.org:65536"}) {
        press(SDL_CONTROLLER_BUTTON_A);
        finish(bad);
        assert(app.screens.card() == Card::Server && !app.screens.checking() && calls == 1);
        assert(app.keyboard.correction);
        press(SDL_CONTROLLER_BUTTON_START);
        assert(!app.screens.checking());
        press(SDL_CONTROLLER_BUTTON_A);
        assert(input && std::wstring_view(input) == bad);
        finish(bad, true);
        assert(!app.keyboard.correction && app.screens.card() == Card::None);
    }
    press(SDL_CONTROLLER_BUTTON_A);
    finish(L"host\u00e9");
    assert(app.screens.card() == Card::Server && calls == 1);
    press(circle);
    press(SDL_CONTROLLER_BUTTON_A);
    finish(L"romm.example.org:65536");
    assert(app.keyboard.correction);
    save("keyboard-correction.rgba");
    available = false;
    press(SDL_CONTROLLER_BUTTON_A);
    assert(app.keyboard.correction && !app.dialog_active());
    available = true;
    press(SDL_CONTROLLER_BUTTON_A);
    assert(input && std::wstring_view(input) == L"romm.example.org:65536");
    finish(L"  HtTpS://RomM.Example.ORG/  ");
    assert(!app.keyboard.correction && !app.keyboard.text[0]);
    app.tick(9);
    wait();
    assert(calls == 2 && app.screens.check().state == CheckState::Ready);
    save("ready.rgba");
    press(SDL_CONTROLLER_BUTTON_Y);
    app.tick(10);
    assert(calls == 2 && !app.screens.can_pair());
#else
    assert(app.screens.card() == Card::None);
#endif
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(surface);
    SDL_Quit();
    for (auto& slot : slots) assert(!slot.used);
    std::puts("SDL screens, navigation, focus, cancellation and explicit close passed.");
}
#endif
