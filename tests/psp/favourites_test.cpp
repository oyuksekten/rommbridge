// The favourites that are kept on the PSP. All names are made up.
#include "../../core/source/favourites.hpp"
#include "../../core/source/own_games.hpp"
#include "../../core/source/played.hpp"
#include "../check.hpp"
#include "../memory_files.hpp"
#include "rb/console.hpp"

using rb::Favourites;
using rb::game_key;
using rb::own_key;
using rb::Rom;
using Ids = std::vector<int>;
using Strings = std::vector<std::string>;

namespace {

const std::string home = "0123456789abcdef", other = "fedcba9876543210", path = rb::data_folder() + "/favourites.dat";

Rom a_rom(int id, const std::string& name) {
    Rom rom{};
    rom.id = id;
    rom.name = name;
    rom.platformSlug = rom.consoleFolder = "snes";
    rom.console = "Super Nintendo";
    rom.cover = "/covers/" + std::to_string(id) + ".png";
    rom.fsName = name + ".sfc";
    rom.files = {{.id = id * 10, .name = rom.fsName, .folder = "", .category = "game", .size = 1234, .updatedAt = "x", .sha1 = "y", .md5 = "z", .missing = false}};
    return rom;
}
Favourites read(MemoryFiles& files) {
    Favourites all;
    if (const auto content = rb::read_favourites(files)) all.take(*content);
    return all;
}
bool save(Favourites& all, MemoryFiles& files) {
    const auto content = all.to_write();
    const uint32_t version = all.version();
    if (!content || !rb::write_favourites(files, *content)) return false;
    all.written(version);
    return true;
}
Favourites empty() {
    Favourites all;
    all.take("");
    return all;
}

struct Two : rb::MoreGames {
    void each_shown(const std::function<void(const More&)>& use) const override {
        use({-2, "Programs", "A tool", true, false});
        use({-3, "PSP", "My disc", false, true});
    }
};

}  // namespace

TEST(they_are_there_after_a_restart) {
    MemoryFiles files;
    Favourites all = read(files);
    CHECK(all.known() && !all.to_write() && all.ids(home).empty());
    CHECK(all.add(game_key(home, 70), a_rom(70, "\u00c7ilek")).empty() && all.add(game_key(home, 8), a_rom(8, "Kid")).empty());
    CHECK(all.add(own_key("ms0:/ISO/Mine.iso"), a_rom(-2, "My disc")).empty());
    CHECK(all.to_write() && all.changed() && save(all, files) && !all.changed() && !all.to_write());

    const Favourites after = read(files);
    CHECK(after.ids(home) == Ids({8, 70}) && after.own() == Strings({own_key("ms0:/iso/mine.ISO")}) && !after.changed() && after.bytes() == all.bytes());
    const Rom rom = *after.rom(home, 70);
    CHECK(rom.id == 70 && rom.name == "\u00c7ilek" && rom.console == "Super Nintendo" && rom.platformSlug == "snes" && rom.consoleFolder == "snes");
    CHECK(rom.cover == "/covers/70.png" && rom.fsName == "\u00c7ilek.sfc" && rom.files.size() == 1 && rom.files[0].id == 700 && rom.files[0].size == 1234);
    CHECK(rom.files[0].name == rom.fsName && rom.files[0].category == "game" && rom.files[0].sha1.empty());
    CHECK(!after.rom(home, 9) && !after.has(game_key(home, 9)));
}

TEST(two_servers_with_the_same_ids) {
    Favourites all = empty();
    all.add(game_key(home, 7), a_rom(7, "Alpha"));
    all.add(game_key(other, 7), a_rom(7, "Beta"));
    all.add(game_key(other, 8), a_rom(8, "Gamma"));
    CHECK(all.ids(home) == Ids({7}) && all.ids(other) == Ids({7, 8}) && all.ids("").empty());
    CHECK(all.rom(home, 7)->name == "Alpha" && all.rom(other, 7)->name == "Beta");
    all.remove(game_key(other, 7));
    CHECK(all.has(game_key(home, 7)) && all.ids(other) == Ids({8}));
}

// It isn't in the file that is written just now.
TEST(a_change_while_the_file_is_written) {
    MemoryFiles files;
    Favourites all = empty();
    all.add(game_key(home, 7), a_rom(7, "Alpha"));
    const uint32_t version = all.version();
    const std::string content = *all.to_write();
    all.add(game_key(home, 8), a_rom(8, "Beta"));
    CHECK(rb::write_favourites(files, content));
    all.written(version);
    CHECK(all.changed() && save(all, files) && read(files).ids(home) == Ids({7, 8}));
}

TEST(taken_away) {
    Favourites all = empty();
    const size_t none = all.bytes();
    all.add(game_key(home, 7), a_rom(7, "Alpha"));
    all.written(all.version());
    all.remove(game_key(home, 8));
    CHECK(!all.changed());
    all.remove(game_key(home, 7));
    CHECK(all.changed() && all.ids(home).empty() && all.bytes() == none);
}

TEST(another_name_in_romm) {
    Favourites all = empty();
    all.add(game_key(home, 7), a_rom(7, "Alpha"));
    all.written(all.version());
    CHECK(!all.learn(game_key(home, 7), a_rom(7, "Alpha")) && !all.learn(game_key(home, 8), a_rom(8, "Alpha")) && !all.changed());
    Rom now = a_rom(7, "Alpha II");
    now.console.clear();
    now.cover.clear();
    CHECK(all.learn(game_key(home, 7), now) && all.changed() && all.ids(home) == Ids({7}));
    CHECK(all.rom(home, 7)->name == "Alpha II" && all.rom(home, 7)->console == "Super Nintendo" && all.rom(home, 7)->cover == "/covers/7.png");
}

TEST(an_own_one_that_is_romms) {
    Favourites all = empty();
    const std::string own = own_key("ms0:/ISO/Mine.iso");
    all.add(own, a_rom(-2, "Mine"));
    all.join(own, game_key(home, 7), a_rom(7, "Alpha"));
    CHECK(all.own().empty() && all.rom(home, 7)->name == "Alpha");
    all.add(own, a_rom(-2, "Mine"));
    all.join(own, game_key(home, 7), a_rom(7, "Alpha"));  // both were
    CHECK(all.own().empty() && all.ids(home) == Ids({7}));
    all.join(own, game_key(home, 8), a_rom(8, "Beta"));
    CHECK(all.ids(home) == Ids({7}));
}

// RomM can give the number of a game that is gone to another one.
TEST(the_same_number_on_another_console) {
    Favourites all = empty();
    all.add(game_key(home, 7), a_rom(7, "Alpha"));
    all.written(all.version());
    Rom another = a_rom(7, "Beta");
    another.platformSlug = "gba";
    CHECK(all.is(game_key(home, 7), "snes") && all.is(game_key(home, 7), "") && !all.is(game_key(home, 7), "gba") && !all.is(game_key(home, 8), "snes"));
    // What the queue still says can be older than the favourite.
    CHECK(!all.learn(game_key(home, 7), another) && !all.changed() && all.rom(home, 7)->name == "Alpha");
    CHECK(all.learn(game_key(home, 7), another, true) && all.changed() && all.ids(home).empty());
    // Another name or file of the same game is nothing of that.
    all.add(game_key(home, 7), a_rom(7, "Alpha"));
    CHECK(all.learn(game_key(home, 7), a_rom(7, "Alpha II"), true) && all.rom(home, 7)->fsName == "Alpha II.sfc");
    another.platformSlug.clear();
    CHECK(all.learn(game_key(home, 7), another, true) && all.rom(home, 7)->platformSlug == "snes");
}

// The mark of an older game with that number is no reason to lose this one, and stays itself until the server has said that it is gone.
TEST(an_own_one_whose_number_is_marked_for_another_console) {
    Favourites all = empty();
    const std::string own = own_key("ms0:/ROMs/gba/Mine.gba");
    all.add(own, {});
    all.add(game_key(home, 7), a_rom(7, "Alpha"));
    Rom mine = a_rom(7, "Mine");
    mine.platformSlug = "gba";
    all.join(own, game_key(home, 7), mine);
    CHECK(all.has(own) && all.is(game_key(home, 7), "snes"));
    CHECK(all.learn(game_key(home, 7), mine, true) && !all.has(game_key(home, 7)));
    all.join(own, game_key(home, 7), mine);
    CHECK(!all.has(own) && all.is(game_key(home, 7), "gba"));
}

// They are favourites already, so it isn't a new one that needs room.
TEST(an_own_one_that_is_romms_when_there_is_no_room) {
    MemoryFiles files;
    const std::string own = own_key("ms0:/ISO/Mine.iso");
    Favourites all = empty();
    all.add(own, {});
    for (int id = 1; id <= static_cast<int>(Favourites::most); ++id) all.add(game_key(home, id), a_rom(id, "Game"));
    all.join(own, game_key(home, 900), a_rom(900, "Mine"));
    CHECK(all.own().empty() && all.has(game_key(home, 900)) && all.ids(home).size() == Favourites::most + 1);
    CHECK(save(all, files) && read(files).ids(home).size() == Favourites::most + 1);
    CHECK(!all.add(game_key(home, 901), a_rom(901, "One more")).empty());

    // With more files than one can have, its page asks for them again.
    Rom large = a_rom(5, "Many files");
    for (int i = 0; i < 1000; ++i) large.files.push_back({.id = i, .name = "file " + std::to_string(i), .folder = "x", .category = "", .size = 1, .updatedAt = "", .sha1 = "", .md5 = "", .missing = false});
    Favourites few = empty();
    few.add(own, {});
    few.join(own, game_key(home, 5), large);
    CHECK(few.own().empty() && few.rom(home, 5)->name == "Many files" && few.rom(home, 5)->files.empty() && save(few, files) && read(files).has(game_key(home, 5)));
}

TEST(no_server_address_in_the_file) {
    const std::string origin = "https://romm.example:443", cover = "/assets/romm/resources/7.png?ts=1";
    CHECK(rb::cover_without_server(origin, cover) == cover && rb::cover_without_server(origin, "").empty());
    CHECK(rb::cover_without_server(origin, "https://romm.example" + cover) == cover);
    CHECK(rb::cover_without_server(origin, "https://elsewhere.example" + cover).empty() && rb::cover_without_server(origin, "//romm.example" + cover).empty());
    // Of the query only the time of the cover stays: anything else can be a token, or an address however it is written.
    for (const char* const query : {"?token=secret", "?of=https%3A%2F%2Felsewhere.example", "?of=https%3A//elsewhere.example", "?a&b=2#c", "?"})
        for (const char* const before : {"", "https://romm.example"})
            CHECK(rb::cover_without_server(origin, std::string(before) + "/assets/7.png" + query) == "/assets/7.png");
    for (const char* const query : {"?token=secret&ts=2026-01-02 03:04:05", "?ts=2026-01-02 03:04:05&token=secret", "?ts=2026-01-02 03:04:05#secret"})
        CHECK(rb::cover_without_server(origin, std::string("/assets/7.png") + query) == "/assets/7.png?ts=2026-01-02 03:04:05");
    CHECK(rb::cover_without_server(origin, "/assets/7.png?ts=https%3A//elsewhere.example") == "/assets/7.png");
    CHECK(rb::cover_without_server(origin, "/proxy/https%3A//elsewhere.example/7.png").empty());
    Favourites all = empty();
    Rom rom = a_rom(7, "Alpha");
    rom.cover = "HTTPS://romm.example" + cover;
    all.add(game_key(home, 7), rom);
    CHECK(!all.to_write()->contains("romm.example") && all.rom(home, 7)->cover.empty());
}

TEST(a_damaged_file_counts_as_none) {
    MemoryFiles files;
    Favourites all = read(files);
    all.add(game_key(home, 7), a_rom(7, "Alpha"));
    all.add(own_key("ms0:/ISO/Mine.iso"), {});
    const std::string content = *all.to_write();
    CHECK(rb::write_favourites(files, content));
    const std::string good = files.files.at(path).data;
    for (size_t at = 0; at < good.size(); ++at) {
        files.files.at(path).data = good;
        files.files.at(path).data[at] ^= 1;
        CHECK(read(files).known() && read(files).ids(home).empty() && read(files).own().empty() && read(files).bytes() == 0);
        files.files.at(path).data = good.substr(0, at);
        CHECK(read(files).known() && read(files).ids(home).empty());
    }
    // Also what has a right sum but isn't one: all of it, or none.
    for (size_t at = 1; at < content.size(); ++at) {
        Favourites cut = empty(), wrong = empty();
        cut.take(std::string_view(content).substr(0, at));
        CHECK(cut.known() && cut.ids(home).empty() && cut.own().empty() && cut.bytes() == 0);
        std::string damaged = content;
        damaged[at] ^= 0x41;
        wrong.take(damaged);
        const bool none = wrong.bytes() == 0 && wrong.own().empty() && wrong.to_write().value_or("").empty();
        // Other letters in a name or a path are nothing that it can know.
        const bool whole = wrong.bytes() == all.bytes();
        CHECK(wrong.known() && (none || whole));
        if (none) continue;
        wrong.add(game_key(other, 1), a_rom(1, "Alpha"));
        CHECK(wrong.own().size() == 1);
        for (const std::string& server : {home, other})
            for (const int id : wrong.ids(server)) CHECK(wrong.rom(server, id));
    }
    files.files.at(path).data = good;
    files.failAt = files.calls + 1;
    CHECK(!rb::read_favourites(files));
}

TEST(the_most) {
    Favourites all = empty();
    for (int id = 1; id <= static_cast<int>(Favourites::most); ++id) CHECK(all.add(game_key(home, id), a_rom(id, "Game " + std::to_string(id))).empty());
    CHECK(all.add(game_key(home, 5000), a_rom(5000, "One more")) == "There is no room for more favourites. Take one away first.");
    CHECK(all.ids(home).size() == Favourites::most && all.add(game_key(home, 7), a_rom(7, "x")).empty());
    // They don't take the room of another server's, or of the player's own.
    CHECK(all.add(game_key(other, 5000), a_rom(5000, "One more")).empty() && all.add(own_key("ms0:/ISO/a.iso"), {}).empty());
    all.remove(game_key(home, 7));
    CHECK(all.add(game_key(home, 5000), a_rom(5000, "One more")).empty());
    MemoryFiles files;
    CHECK(save(all, files) && read(files).ids(home).size() == Favourites::most);

    Rom large = a_rom(9000, "Many files");
    for (int i = 0; i < 1000; ++i) large.files.push_back({.id = i, .name = "file " + std::to_string(i), .folder = "x", .category = "", .size = 1, .updatedAt = "", .sha1 = "", .md5 = "", .missing = false});
    Favourites few = empty();
    CHECK(few.add(game_key(home, 9000), large) == "This game has too many files to be a favourite." && !few.changed());
    // However large they are, the file can be read again.
    large.files.resize(400);
    int id = 1;
    while (few.add(game_key(home, id), large).empty()) ++id;
    CHECK(id > 10 && id < 400 && few.bytes() <= Favourites::mostBytes);
    CHECK(save(few, files) && read(files).ids(home).size() == static_cast<size_t>(id - 1));
}

TEST(the_list) {
    rb::MyGames here;
    here.begin(home);
    here.take("");
    for (const auto& [id, name] : {std::pair{1, "Gamma"}, {2, "Beta"}}) {
        rb::Game game{.rom = a_rom(id, name)};
        game.onThisPs3 = true;
        here.put(game, "Super Nintendo");
    }
    Favourites all = empty();
    all.add(game_key(home, 2), a_rom(2, "Its old name"));
    all.add(game_key(home, 3), a_rom(3, "Alpha"));
    all.add(game_key(other, 1), a_rom(1, "Not from here"));
    const Two own;
    const rb::MoreFavourites more(all, here, own);
    const auto wanted = [&](int id) { return id == 2 || id == 3 || id == -3; };
    const auto never = [](int) -> uint32_t { return 0; };
    CHECK(here.order(rb::MySort::Name, {}, "", never, &more, wanted).ids == Ids({3, 2, -3}));
    CHECK(here.order(rb::MySort::Name, {.notInRomm = true}, "", never, &more, wanted).ids == Ids({-3}));
    CHECK(here.consoles(&more, wanted) == Strings({"PSP", "Super Nintendo"}) && here.consoles(&own) == Strings({"PSP", "Super Nintendo", "Programs"}));
}

TEST_MAIN
