// The last steps of the app: their order, and a game's start that works, fails or never answers.
#include "check.hpp"
#include "ending.hpp"

#include <algorithm>
#include <semaphore>
#include <thread>
#include <vector>

using rb::GameStart;
using Strings = std::vector<std::string>;

namespace {

GameStart a_disc() {
    return {.kind = rb::StartKind::Disc, .apitype = 0x123, .file = "ms0:/ISO/Alpha.iso", .key = "umdemu", .arguments = "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN",
            .driver = rb::infernoDriver, .disc = "ms0:/ISO/Alpha.iso", .discType = rb::gameDisc, .game = "Alpha"};
}

struct Ending {
    Strings done;
    bool ended = true;  // the thread of the start
    std::function<bool(const GameStart&)> start = [this](const GameStart&) {
        done.push_back("start");
        return ended;
    };
    LastSteps steps() {
        const auto step = [this](const char* name) { return [this, name] { done.push_back(name); }; };
        return {.letGo = step("let go"), .screenOn = step("screen"), .closeFiles = step("close"), .unlock = step("unlock"), .writeLog = step("log"), .sync = step("sync"),
                .start = [this](const GameStart& game) { return start(game); },
                .sayFailed = [this](const char* text) { done.push_back(text == std::string(didNotStart) ? "say" : text == std::string(startHangs) ? "say hold" : text == std::string(appDidNotStart) ? "say app" : text); },
                .exit = step("exit")};
    }
};

struct Ark {
    Strings done, lines;
    int answer = -1, error = 0;
    bool answers = true;
    int waited = 0;
    GameStarter starter{{.discType = [this](int type) { done.push_back("type " + std::to_string(type)); },
                         .driver = [this](int driver) { done.push_back("driver " + std::to_string(driver)); },
                         .disc = [this](const char* path) { done.push_back("disc " + std::string(path)); },
                         .load =
                             [this](const GameStart& game) {
                                 done.push_back("load " + game.file);
                                 return answer;
                             },
                         .run =
                             [this](const std::function<void()>& run, int milliseconds) {
                                 waited = milliseconds;
                                 if (answers) run();
                                 return GameStarter::Run{error, answers};
                             },
                         .log = [this](const char* line) { lines.push_back(line); }}};
};

}  // namespace

TEST(the_player_leaves) {
    for (const bool ended : {true, false}) {
        Ending app;
        end_app(app.steps(), ended, nullptr);
        CHECK(app.done == (ended ? Strings{"let go", "screen", "unlock", "log", "exit"} : Strings{"screen", "unlock", "log", "exit"}));
    }
}

// Whatever happens in the start, the app ends.
TEST(a_game_starts_last) {
    Ending app;
    const GameStart game = a_disc();
    end_app(app.steps(), true, &game);
    CHECK((app.done == Strings{"let go", "screen", "close", "log", "sync", "unlock", "start", "log", "say", "exit"}));
}

TEST(the_app_itself_after_an_update) {
    Ending app;
    const GameStart self{.kind = rb::StartKind::Self, .apitype = 0x141, .file = "ms0:/PSP/GAME/ROMMBRIDGE/EBOOT.PBP", .key = "game", .game = "RomMBridge"};
    end_app(app.steps(), true, &self);
    CHECK((app.done == Strings{"let go", "screen", "close", "log", "sync", "unlock", "start", "log", "say app", "exit"}));
}

// Its thread can hold the stick's driver, so nothing may ask for the stick any more. The end itself can hang too: the text comes first.
TEST(a_start_that_still_runs) {
    Ending app;
    app.ended = false;
    const GameStart game = a_disc();
    end_app(app.steps(), true, &game);
    CHECK((app.done == Strings{"let go", "screen", "close", "log", "sync", "unlock", "start", "say hold", "exit"}));
}

// The same with a thread that really is still in the PSP's call.
TEST(a_thread_that_hangs) {
    std::binary_semaphore inside{0}, letGo{0};
    std::thread thread;
    Strings lines;
    GameStarter starter({.discType = [](int) {}, .driver = [](int) {}, .disc = [](const char*) {},
                         .load =
                             [&](const GameStart&) {
                                 inside.release();
                                 letGo.acquire();
                                 return -1;
                             },
                         .run =
                             [&](const std::function<void()>& run, int) {
                                 thread = std::thread(run);
                                 inside.acquire();
                                 return GameStarter::Run{static_cast<int>(0x800201A8), false};
                             },
                         .log = [&](const char* line) { lines.push_back(line); }});
    Ending app;
    app.start = [&](const GameStart& game) { return starter.start(game); };
    const GameStart game = a_disc();
    end_app(app.steps(), true, &game);
    CHECK((app.done == Strings{"let go", "screen", "close", "log", "sync", "unlock", "say hold", "exit"}));
    CHECK((lines == Strings{"FAIL the game didn't start: no answer, its thread: 0x800201a8"}));
    letGo.release();
    thread.join();
}

TEST(no_game_starts_over_a_thread_that_still_runs) {
    Ending app;
    const GameStart game = a_disc();
    end_app(app.steps(), false, &game);
    CHECK((app.done == Strings{"screen", "unlock", "log", "say", "exit"}));
}

TEST(the_psp_refuses) {
    Ark ark;
    ark.answer = static_cast<int>(0x80020148);
    const GameStart game = a_disc();
    CHECK(ark.starter.start(game));
    CHECK((ark.done == Strings{"type 16", "driver 3", "disc ms0:/ISO/Alpha.iso", "load ms0:/ISO/Alpha.iso", "driver 0", "disc "}));
    CHECK((ark.lines == Strings{"FAIL the game didn't start: the PSP refused it, 0x80020148"}));
}

TEST(no_disc_for_the_others) {
    Ark ark;
    ark.starter.start({.kind = rb::StartKind::GbAdhoc, .apitype = 0x141, .file = "ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP", .key = "game"});
    CHECK((ark.done == Strings{"driver 0", "disc ", "load ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP", "driver 0", "disc "}));
}

TEST(no_answer) {
    Ark ark;
    ark.answers = false;
    ark.error = static_cast<int>(0x800201A8);
    const GameStart game = a_disc();
    CHECK(!ark.starter.start(game));
    CHECK(ark.waited == 30'000 && (ark.done == Strings{"driver 0", "disc "}));
    CHECK((ark.lines == Strings{"FAIL the game didn't start: no answer, its thread: 0x800201a8"}));
}

TEST(the_log_has_no_name) {
    const std::string line = GameStarter::line(a_disc());
    CHECK(line == "starting a game: kind 1, apitype 0x123, driver 3, bytes of arguments 33");
    CHECK(!line.contains("Alpha") && !line.contains("ms0") && !line.contains("ISO"));
}

TEST_MAIN
