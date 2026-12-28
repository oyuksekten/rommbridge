// "About" on a game's page: when it is there, what it shows, and what is kept of it. All names and texts are made up.
#include "../short_memory.hpp"
#include "app_tools_psp.hpp"

using Strings = std::vector<std::string>;

namespace {

const std::string aboutPart = "with_files=false&with_char_index=false&with_rom_id_index=false&with_provider_metadata=false&offset=0&limit=1&rom_ids=";

struct Told : Psp {
    explicit Told(bool texts = true) {
        startsGames = true;
        extraMemoryOff = [] { return false; };
        packCover = [](const std::string& file, bool&) { return file; };
        // A line for each 10 letters, or as the text has them.
        if (texts)
            textLines = [](std::string_view text, bool, size_t most) {
                Strings lines;
                while (!text.empty() && lines.size() < most) {
                    const size_t end = std::min({text.find('\n'), text.size(), size_t{10}});
                    lines.emplace_back(text.substr(0, end));
                    text.remove_prefix(end);
                    if (text.starts_with('\n')) text.remove_prefix(1);
                }
                return lines;
            };
        tell("Alpha", "A **fine** game.", R"({"genres":["Puzzle"],"companies":["Lantern"],"player_count":"1-4","first_release_date":915148800000})");
    }
    Game& game(const std::string& name) { return *std::ranges::find(site.games, name, &Game::name); }
    void tell(const std::string& name, const std::string& summary, const std::string& facts = "null") {
        game(name).about = R"("summary":")" + summary + R"(","metadatum":)" + facts;
    }
    Told& open(const std::string& name = "Alpha") {
        while (view().kind != Kind::Home) press(Key::Back);
        open_library().to_game(name).press(Key::Ok);
        CHECK(view().kind == Kind::Game && view().title == name);
        return *this;
    }
    Told& again(bool online = true) {
        app->stop();
        while (app->work(Worker::Jobs)) {}
        online ? site.nets.clear() : void(site.nets[origin] = rb::Net::Offline);
        ++clock;
        start();
        return *this;
    }
    bool there() const { return std::ranges::contains(row_texts(), "About"); }
    int asked() { return site.count(aboutPart); }
    Strings lines() const {
        Strings all;
        for (const Row& row : view().rows) all.push_back(row.detail.empty() ? row.text : row.text + ":" + row.detail);
        return all;
    }
    Told& read() {
        go_to("About").press(Key::Ok);
        CHECK(view().kind == Kind::Text && view().title == "About" && view().cursor <= 0);
        return *this;
    }
};
const Strings alpha = {"Year:1999", "Genre:Puzzle", "Players:1-4", "Company:Lantern", "", "A fine gam", "e."};

}  // namespace

TEST(what_the_server_knows) {
    Told psp;
    psp.start();
    CHECK(psp.asked() == 0);  // not before a page is open
    psp.open();
    CHECK(psp.there() && psp.asked() == 1);
    CHECK(psp.view().rows.at(1).text == "About" && psp.view().rows[1].kind == rb::RowKind::Tile && psp.view().cursor == 0);
    psp.go_to("About");
    CHECK(label(psp.view(), Key::Ok) == "About");
    psp.read();
    CHECK(psp.lines() == alpha && psp.view().detail == "Alpha" && label(psp.view(), Key::Next).empty() && label(psp.view(), Key::Back) == "Back");
    psp.press({Key::Ok, Key::Down, Key::Select});
    CHECK(psp.lines() == alpha && psp.view().first == 0);
    psp.press(Key::Back);
    CHECK(psp.view().title == "Alpha" && psp.view().kind == Kind::Game && psp.row_at_cursor() == "About");
    psp.pass(200);
    CHECK(psp.asked() == 1);  // once for each opening
}
TEST(without_anything_there_is_no_button) {
    Told psp;
    psp.start().press(Key::Down);
    psp.open("Beta");
    CHECK(!psp.there() && psp.asked() == 1);
    psp.tell("Gamma", "", R"({"genres":[],"companies":[],"player_count":null,"first_release_date":null})");
    psp.open("Gamma");
    CHECK(!psp.there() && psp.asked() == 2);
    // One of them is enough, and the others are left out.
    psp.tell("Gamma", "", R"({"genres":["Racing"]})");
    psp.open("Gamma").read();
    CHECK(psp.lines() == Strings{"Genre:Racing"});
    Told none(false);
    none.start();
    none.open();
    CHECK(!none.there() && none.asked() == 0);
}
TEST(long_texts_scroll) {
    Told psp;
    std::string text;
    for (int i = 10; i < 40; ++i) text += "Line " + std::to_string(i) + "\\n";
    psp.tell("Alpha", text);
    psp.start();
    psp.open().read();
    const auto first = [&] { return psp.view().rows.at(0).text; };
    CHECK(psp.view().total == 30 && psp.view().rows.size() == 11 && first() == "Line 10" && label(psp.view(), Key::Next) == "Page");
    CHECK(psp.press(Key::Up).view().first == 0);
    psp.press(Key::Down);
    CHECK(first() == "Line 11" && psp.view().first == 1);
    psp.press(Key::Next);
    CHECK(first() == "Line 21");  // the last line of before is the first one
    psp.press({Key::Next, Key::Next});
    CHECK(first() == "Line 29" && psp.view().rows.back().text == "Line 39" && psp.view().rows.size() == 11);
    CHECK(psp.press(Key::Down).view().first == 19);
    psp.press(Key::Previous);
    CHECK(first() == "Line 19");
    psp.press({Key::Previous, Key::Previous, Key::Up});
    CHECK(first() == "Line 10");
}
TEST(a_description_of_100_kb) {
    Told psp;
    std::string text;
    while (text.size() < 100'000) text += "a\\n";
    psp.tell("Alpha", text);
    psp.start();
    psp.open().read();
    CHECK(psp.view().total <= 1000 && psp.view().rows.size() == 11);
    psp.press(Key::Back);
    psp.again(false);
    psp.open().read();
    CHECK(psp.view().rows.size() == 11);
}

TEST(offline_with_a_copy_and_without_one) {
    Told psp;
    psp.start();
    psp.open();
    const int asked = psp.asked();
    psp.again(false);
    psp.open().read();
    CHECK(psp.lines() == alpha);
    psp.press(Key::Back);
    psp.open("Beta");
    CHECK(!psp.there());
    psp.pass(100);
    CHECK(psp.asked() <= asked + 4);  // seldom
    for (const auto& [path, file] : psp.files.files)
        if (has(path, "about-")) CHECK(!has(file.data, "example") && !has(path, "example"));
}
TEST(the_network_comes_back_while_the_page_is_open) {
    Told psp;
    psp.start();
    psp.open_library().to_game("Alpha");
    psp.site.replies[aboutPart] = {503, ""};
    psp.press(Key::Ok);
    CHECK(!psp.there() && psp.asked() == 1);
    psp.pass(30);
    CHECK(psp.asked() == 1);
    psp.site.replies.clear();
    psp.app->network_back();
    psp.settle();
    CHECK(psp.there() && psp.asked() == 2);
    // And without that by itself, some time later.
    psp.site.replies[aboutPart] = {503, ""};
    psp.tell("Beta", "Text.");
    psp.open("Beta");
    psp.site.replies.clear();
    psp.pass(65);
    CHECK(psp.there());
}
TEST(the_server_changes_it) {
    Told psp;
    psp.start();
    psp.open();
    psp.tell("Alpha", "Other.");
    psp.again().open().read();
    CHECK(psp.lines() == Strings{"Other."});
    psp.press(Key::Back);
    // All of it is gone, and then it is also gone from the copy.
    psp.game("Alpha").about.clear();
    psp.again().open();
    CHECK(!psp.there());
    psp.again(false).open();
    CHECK(!psp.there());
}
TEST(answers_that_are_no_use_change_nothing) {
    Told psp;
    psp.start();
    psp.open();
    for (const rb::Reply& reply : {rb::Reply{200, "{"}, rb::Reply{200, R"({"items":[]})"}, rb::Reply{500, ""}}) {
        psp.site.replies[aboutPart] = reply;
        psp.again().open().read();
        CHECK(psp.lines() == alpha);
        psp.press(Key::Back);
    }
    psp.site.replies.clear();
    psp.press({Key::Back, Key::Back});
    psp.open_library().to_game("Alpha");
    psp.site.replies[aboutPart] = {401, ""};
    psp.press(Key::Ok);
    CHECK(psp.view().kind != Kind::Game);  // signed out, as with any other question
}

TEST(nothing_is_kept_when_lists_are_not) {
    Told psp;
    psp.start();
    psp.at(saveLists).press(Key::Ok);
    psp.open();
    CHECK(psp.there());
    for (const auto& [path, file] : psp.files.files) CHECK(!has(path, "about-"));
}
// The one rule for all that is kept about games.
TEST(another_game_with_the_same_number) {
    Told psp;
    psp.game("Alpha").fsName = "Alpha.iso";
    psp.start();
    psp.open();
    CHECK(psp.there());
    Game& now = psp.game("Alpha");
    now.name = "Omega";
    now.fsName = "Omega.iso";
    now.changed = "2026-05-05T03:04:05+00:00";
    psp.site.replies[aboutPart] = {503, ""};
    psp.again().open("Omega");
    CHECK(!psp.there());
}
TEST(an_answer_for_another_console) {
    Told psp;
    psp.start();
    psp.open_library().to_game("Alpha");
    const std::string id = std::to_string(psp.game("Alpha").id);
    psp.site.replies[aboutPart] = {200, R"({"items":[{"id":)" + id + R"(,"platform_slug":"snes","summary":"Another game."}]})"};
    psp.press(Key::Ok);
    CHECK(!psp.there() && psp.asked() == 1);
    // Its file can have a new name, which the open list doesn't have yet.
    psp.site.replies.clear();
    psp.press(Key::Back);
    psp.game("Alpha").fsName = "renamed";
    psp.press(Key::Ok);
    CHECK(psp.there());
}
// It would only come again.
TEST(an_answer_that_is_no_use_is_asked_for_once) {
    for (const std::string& body : {std::string("{"), std::string(600'000, 'x'), std::string(R"({"items":[{"id":99999,"platform_slug":"psp"}]})")}) {
        Told psp;
        psp.start();
        psp.site.replies[aboutPart] = {200, body};
        psp.open();
        psp.pass(200);
        CHECK(psp.asked() == 1);
        psp.site.replies.clear();
        psp.open();
        CHECK(psp.asked() == 2 && psp.there());
    }
}
// What the page shows and what its rows do belong together, also when the memory ends between them.
TEST(no_memory_when_the_button_comes) {
    int steps = 0, failed = 0;
    for (int good = -1; good < 400; ++good) {
        Told psp;
        psp.start();
        psp.download_one("Alpha").download();
        psp.press(Key::Ok);
        CHECK(psp.there());
        psp.press({Key::Back, Key::Back});
        psp.again(false).to_tab("Downloads");
        psp.app->key(Key::Ok);
        bool looked = false;
        psp.files.before = [&](std::string_view, const std::string& path) { looked = looked || has(path, "about-"); };
        if (good < 0) {
            while (!looked && psp.app->work(Worker::Jobs)) ++steps;
            CHECK(looked && steps > 0);
            continue;
        }
        for (int i = 1; i < steps; ++i) psp.app->work(Worker::Jobs);
        {
            const ShortMemory memory(good);
            psp.app->work(Worker::Jobs);
        }
        if (!ShortMemory::failed()) break;
        ++failed;
        psp.clock += 3;
        psp.keys_to("Delete");
        psp.press(Key::Ok);
        CHECK(psp.view().asks);
    }
    CHECK(failed > 10);
}
TEST(nothing_is_read_from_or_written_to_another_stick) {
    Told psp;
    psp.start();
    psp.open_library().to_game("Alpha");
    const std::string own = psp.files.files.at(data + "/install-id.txt").data;
    psp.put(data + "/install-id.txt", std::string(32, 'b'));
    int touched = 0;
    psp.files.before = [&](std::string_view, const std::string& path) { touched += has(path, "about-"); };
    psp.press(Key::Ok);
    CHECK(psp.there());
    psp.pass(25);
    CHECK(touched == 0);
    // The own one is back, and the page is still open.
    psp.put(data + "/install-id.txt", own);
    psp.pass(12);
    CHECK(touched > 0 && std::ranges::any_of(psp.files.files, [](const auto& file) { return has(file.first, "about-"); }));
}
TEST(a_write_that_fails_is_done_again) {
    Told psp;
    psp.start();
    psp.open_library().to_game("Alpha");
    bool fails = true;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (fails && call == "append" && has(path, "about-")) psp.files.failAt = psp.files.calls + 1;
    };
    psp.press(Key::Ok);
    psp.pass(5);
    CHECK(psp.there());
    fails = false;
    psp.pass(40);
    psp.files.before = {};
    psp.again(false).open();
    CHECK(psp.there());
}
TEST(a_damaged_copy_is_none) {
    Told psp;
    psp.start();
    psp.open();
    psp.app->stop();
    psp.settle();
    int parts = 0;
    for (auto& [path, file] : psp.files.files)
        if (has(path, "about-")) {
            ++parts;
            for (size_t at = 512; at < file.data.size(); at += 3) file.data[at] ^= 0x5a;
        }
    CHECK(parts == 1);
    psp.again(false).open();
    CHECK(!psp.there());
    psp.again().open();
    CHECK(psp.there());
    psp.again(false).open();
    CHECK(psp.there());
}

TEST(games_that_are_not_romms_have_none) {
    Told psp;
    psp.put("ms0:/ISO/Mine.iso", an_iso("", 40'000));
    psp.start();
    psp.pass(30);
    psp.open_platform("My games");
    psp.to_game("Mine").press(Key::Ok);
    CHECK(psp.view().kind == Kind::Game && !psp.there() && psp.asked() == 0);
}
TEST(also_from_downloads) {
    Told psp;
    psp.start();
    psp.download_one("Alpha").download();
    CHECK(psp.view().title == "Downloads");
    psp.press(Key::Ok);
    CHECK(psp.view().kind == Kind::Game && psp.view().title == "Alpha" && psp.there());
    psp.read();
    CHECK(psp.lines() == alpha);
    psp.press({Key::Back, Key::Back});
    CHECK(psp.view().title == "Downloads");
}
// The player goes on while the server is asked.
TEST(other_keys_meanwhile) {
    Told psp;
    psp.game("Alpha").files[0].size = 40'000;
    psp.put("ms0:/ISO/Alpha.iso", an_iso("", 40'000));
    psp.start();
    psp.open_library().to_game("Alpha");
    psp.site.whileAsked = [&](const rb::Request& request) {
        if (has(request.url, aboutPart)) {
            psp.keys_to("Delete");
            psp.app->key(Key::Ok);
        }
        return true;
    };
    psp.press(Key::Ok);
    CHECK(psp.view().asks && psp.asked() == 1);
    psp.press(Key::Back);
    CHECK(psp.view().kind == Kind::Game && psp.there() && psp.asked() == 1);
}
// It is about to sleep: nothing is asked or written.
TEST(not_while_the_queue_is_held) {
    Told psp;
    psp.start();
    psp.open_library().to_game("Alpha");
    psp.app->hold("sleep");
    psp.press(Key::Ok);
    CHECK(psp.asked() == 0);
    psp.app->hold("");
    psp.settle();
    CHECK(psp.there());
}
TEST(short_of_memory) {
    Told psp;
    psp.start();
    psp.open_library().to_game("Alpha");
    psp.site.noMemoryFor = aboutPart;
    psp.press(Key::Ok);
    CHECK(!psp.there() && psp.view().kind == Kind::Game);
    psp.site.noMemoryFor.clear();
    psp.pass(65);
    CHECK(psp.there());
}

TEST_MAIN
