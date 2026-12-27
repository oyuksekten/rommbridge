// The PSP's own values, and that what the player reads is about a PSP.
#include "app_tools.hpp"
#include "../../core/source/app_text.hpp"
#include "rb/account.hpp"
#include "rb/batch.hpp"
#include "rb/console.hpp"
#include "rb/places.hpp"
#include "rb/romm.hpp"

namespace {

const std::string usual = "ms0:/PSP/GAME/ROMMBRIDGE/data", internal = "ef0:/PSP/GAME/ROMMBRIDGE/data";

// The data folder is one for the whole program, so a test that moves it puts it back.
struct OnInternalStorage {
    OnInternalStorage() { rb::set_data_folder(internal); }
    ~OnInternalStorage() { rb::set_data_folder(usual); }
};

bool about_a_psp(const std::string& text) { return !has(text, "PS3") && !has(text, "drive"); }

rb::Item item(rb::State state) {
    rb::Item item;
    item.id = "1";
    item.rom = {1, "Alpha", "psp", "", {}};
    item.place.files = {{{11, "one.iso", "", "game", 1000, "", "", "", false}, {"ms0:/ISO", "one.iso", rb::Check::SizeOnly}},
                        {{12, "two.iso", "", "game", 1000, "", "", "", false}, {"ms0:/ISO", "two.iso", rb::Check::SizeOnly}}};
    item.state = state;
    item.done = 500;
    item.total = 2000;
    item.file = 0;
    item.fileDone = {500, 0};
    return item;
}

struct Recorded final : rb::Http {
    std::vector<rb::Request> asked;
    rb::Net send(const rb::Request& request, rb::Reply& reply) override {
        asked.push_back(request);
        reply = {200, "{}"};
        return rb::Net::Ok;
    }
    rb::FetchEnd fetch(const rb::Fetch&, const rb::Sink&) override { return rb::FetchEnd::Offline; }
};

}  // namespace

TEST(values_of_the_psp) {
    CHECK(rb::spareBytes == 64ull << 20);
    CHECK(rb::largestFile == 0xFFFFFFFF);
    CHECK(rb::gamesShown == 7 && rb::rowsShown == 7 && rb::tileColumns == 4 && rb::tilesShown == 8);
    CHECK(!rb::sideMenu && rb::smallFirst && rb::canMakeRoom && rb::asksWhoFailed);
}

TEST(data_folder_follows_the_drive) {
    CHECK(rb::data_folder() == usual && rb::games_drive() == "ms0:");
    const OnInternalStorage moved;
    CHECK(rb::data_folder() == internal && rb::games_drive() == "ef0:");
    MemoryFiles files;
    CHECK(rb::save_account(files, {origin, oldToken, "device-7", std::string(32, 'a'), 40}));
    CHECK(files.files.contains(internal + "/account.txt") && files.files.size() == 1);
    CHECK(rb::load_account(files).has_value() && rb::delete_account(files) && files.files.empty());
}

TEST(free_space_is_asked_of_the_drive_in_use) {
    const OnInternalStorage moved;
    MemoryFiles files;
    std::string asked;
    files.before = [&](std::string_view name, const std::string& path) {
        if (name == "free_bytes") asked = path;
    };
    rb::plan_batch({}, {}, files, {}, false);
    CHECK(asked == "ef0:");
}

TEST(items_are_about_a_psp) {
    using rb::State;
    for (const State state : {State::Waiting, State::Downloading, State::Checking, State::Unpacking, State::Ready,
                              State::Paused, State::NeedsAttention}) {
        rb::Item shown = item(state);
        shown.origin = "https://192.0.2.1:443";
        for (const std::string& reason : {std::string(), std::string(rb::badCertificate)}) {
            shown.reason = reason;
            for (const bool stalled : {false, true}) {
                const rb::Row row = rb::item_row(shown, 100, stalled);
                CHECK(about_a_psp(row.detail) && about_a_psp(row.note) && about_a_psp(row.before));
            }
        }
        CHECK(about_a_psp(rb::item_state(shown)));
        for (const rb::FileLine& line : rb::file_lines(shown)) CHECK(about_a_psp(line.detail));
    }
    CHECK(about_a_psp(rb::queue_text({item(State::Ready), item(State::NeedsAttention), item(State::Paused)})));
}

TEST(problems_are_about_a_psp) {
    using rb::Api;
    for (const Api api : {Api::Offline, Api::BadCertificate, Api::Busy, Api::NoMemory, Api::BadReply})
        CHECK(about_a_psp(rb::problem_text(api, "https://192.0.2.1:443")));
    CHECK(rb::problem_text(Api::NoMemory, origin) == "The PSP ran out of memory. Try again.");
    CHECK(rb::certificate_text(origin) == "Check the PSP's date and time, then the server's certificate");
    CHECK(has(rb::certificate_text("https://192.0.2.1:443"), "the PSP can't check certificates"));
}

TEST(summary_is_about_a_psp) {
    rb::BatchPlan plan;
    const rb::Rom rom{1, "Alpha", "psp", "", {}};
    plan.existing = plan.noSpace = {rom};
    plan.unsupported = {{rom, "why"}};
    plan.nameClash = {"Alpha"};
    plan.start = {item(rb::State::Waiting)};
    plan.start[0].replace = true;
    const std::vector<Row> rows = rb::summary_rows(plan, {"Beta"});
    for (const Row& row : rows) CHECK(about_a_psp(row.text) && about_a_psp(row.detail));
    CHECK(rows.at(0).text == "Already on this PSP, will be skipped" && rows.back().detail == "Replaces the one on this PSP");
}

TEST(refusals_are_about_a_psp) {
    CHECK(std::string(rb::ps1Chd) == "PS1 games need to be EBOOT.PBP on a PSP. Converting comes later.");
    std::string why;
    CHECK(!rb::supported("ps2", why) && why == "Not supported on the PSP yet");
    CHECK(!rb::supported("wii", why) && why == "Not supported on the PSP yet");
}

TEST(a_psp_has_no_licences) {
    const rb::Rom rom{1, "Alpha", "psx", "",
                      {{11, "one.pbp", "", "game", 1000, "", "", "", false},
                       {12, "UP0001-ABCD00001_00-0000000000000000.rap", "", "game", 16, "", "", "", false}}};
    const rb::Placement placed = rb::place(rom, {});
    CHECK(placed.files.size() == 1 && placed.files[0].second.name == "EBOOT.PBP");
    CHECK(placed.refused.size() == 1 && placed.refused[0].first.id == 12);
    CHECK(placed.refused[0].second == rb::badType);
}

// FAT32 takes names that differ in case for one, also where the app compares them itself.
TEST(a_batch_takes_names_of_any_case_for_one) {
    const auto rom = [](int id, const char* name, const char* file) {
        return rb::Rom{id, name, "gba", "", {{id * 10, file, "", "game", 1000, "", "", "", false}}};
    };
    MemoryFiles files;
    rb::BatchPlan plan = rb::plan_batch({rom(1, "Alpha", "same.gba"), rom(2, "Beta", "SAME.gba")}, {}, files, {}, false);
    CHECK(plan.start.size() == 1 && plan.nameClash == std::vector<std::string>{"Beta"});

    files.files["ms0:/ROMs/gba/GAMMA.GBA"].data = "x";
    plan = rb::plan_batch({rom(3, "Gamma", "Gamma.zip")}, {}, files, {}, false);
    CHECK(plan.start.empty() && plan.existing.size() == 1);
}

// Only its zip is there: that isn't the game that a download would give, but Play can start it.
TEST(a_batch_tells_which_games_have_only_their_zip) {
    const auto rom = [](int id, const char* name, const char* file) {
        return rb::Rom{id, name, "snes", "", {{id * 10, file, "", "game", 1000, "", "", "", false}}};
    };
    MemoryFiles files;
    for (const char* name : {"Alpha.zip", "Beta.zip", "Beta.sfc", "Gamma.srm", "Other.zip"}) files.files[std::string("ms0:/ROMs/snes/") + name].data = "x";
    files.files["ms0:/ROMs/snes/Whole.ZIP"].data = std::string(1000, 'z');
    files.files["ms0:/ROMs/snes/Empty.zip"].data = "";
    files.files["ms0:/ROMs/snes/Folder.zip/a file"].data = "x";
    const std::vector<rb::Rom> roms = {rom(1, "Alpha", "Alpha.zip"), rom(2, "Beta", "Beta.zip"),    rom(3, "Gamma", "Gamma.zip"),
                                       rom(4, "Whole", "Whole.zip"), rom(5, "Empty", "Empty.zip"), rom(6, "Folder", "Folder.zip")};
    std::vector<std::string> sizes;
    files.before = [&](std::string_view call, const std::string& path) {
        if (call == "size") sizes.push_back(path);
    };
    const rb::BatchPlan plan = rb::plan_batch(roms, {}, files, {}, false);
    CHECK(plan.onlyZip.size() == 2 && plan.onlyZip.contains(1) && plan.onlyZip.contains(4));
    CHECK(plan.onlyZip.at(1).path == "ms0:/ROMs/snes/Alpha.zip" && plan.onlyZip.at(1).bytes == 1 && plan.onlyZip.at(1).served == 1000);
    CHECK(plan.onlyZip.at(4).path == "ms0:/ROMs/snes/Whole.ZIP" && plan.onlyZip.at(4).bytes == 1000);
    CHECK(plan.start.size() == 5 && plan.existing.size() == 1 && plan.existing[0].id == 2);
    // The stick is asked once for each zip.
    for (const char* name : {"Alpha.zip", "Whole.ZIP", "Empty.zip"}) CHECK(std::ranges::count(sizes, std::string("ms0:/ROMs/snes/") + name) == 1);
}

TEST(pairs_as_a_psp) {
    Recorded http;
    rb::PairCode code;
    rb::Romm(http, {origin, "", "", std::string(32, 'a'), 0}).pair_start(code);
    const std::string& body = http.asked.at(0).body;
    CHECK(has(body, R"("psp")") && !has(body, "ps3") && !has(body, "PS3"));
    CHECK(has(body, R"("RomMBridge on PSP")"));
}

// Through the app: what it says while it looks, no reminder about the PS3's power-off, and nothing for ps3gba.
TEST(a_download_on_a_psp) {
    const OnInternalStorage moved;
    Ps3 psp;
    psp.site.platforms = R"([{"id":7,"slug":"gba","name":"Game Boy Advance","rom_count":1}])";
    psp.site.games = {{11, "Alpha", "gba", {{111, "alpha.gba", 1000}}}};
    psp.serve();
    bool ps3gba = false;
    psp.files.before = [&](std::string_view, const std::string& path) { ps3gba = ps3gba || path.starts_with(rb::ps3gbaCovers); };
    psp.smallCover = [](std::string_view) { return smallPng; };
    psp.start().open_platform("Game Boy Advance").press(Key::Ok);
    CHECK(psp.view().title == "Alpha");
    psp.app->key(Key::Ok);
    CHECK(psp.view().message == "Looking at the System Storage");
    psp.settle();
    CHECK(psp.view().title == "Downloads");  // straight there, without the reminder
    psp.download().download();
    CHECK(psp.view().rows.at(0).note.starts_with("Ready"));
    CHECK(psp.files.files.contains("ef0:/ROMs/gba/alpha.gba"));
    CHECK(psp.files.files.contains(internal + "/queue.tsv") && !psp.files.files.contains(internal + "/reminded.txt"));
    CHECK(!psp.files.files.contains(usual + "/queue.tsv"));
    CHECK(!ps3gba);
}

// The order of the games, on the drive the app is on.
TEST(sorting_on_a_psp) {
    const OnInternalStorage moved;
    Ps3 psp;
    psp.site.platforms = R"([{"id":7,"slug":"gba","name":"Game Boy Advance","rom_count":2}])";
    psp.site.games = {{11, "Alpha", "gba", {{111, "alpha.gba", 1000}}}, {12, "Beta", "gba", {{121, "beta.gba", 2000}}}};
    psp.start().open_platform("Game Boy Advance").press(Key::Sort);
    const View page = psp.view();
    CHECK(page.kind == Kind::Rows && about_a_psp(all_text(page)) && !has(all_text(page), "R3"));
    psp.press(Key::Ok);
    CHECK(psp.view().rows.size() == 6);
    psp.press({Key::Back, Key::Back}).sort_by("Largest first");
    CHECK(psp.view().cells.at(0).name == "Beta");
    CHECK(psp.files.files.at(internal + "/sort.txt").data == "largest\n" && !psp.files.files.contains(usual + "/sort.txt"));
    psp.start().open_platform("Game Boy Advance");
    CHECK(psp.view().cells.at(0).name == "Beta");
}

TEST_MAIN
