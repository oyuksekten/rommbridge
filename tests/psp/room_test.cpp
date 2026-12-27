// What the player chooses from to make room, and what the server has of it.
#include "app_tools.hpp"
#include "rb/console.hpp"
#include "rb/places.hpp"
#include "rb/room.hpp"
#include "roms.hpp"

#include <tuple>

using rb::Installed;
using rb::OnServer;
using rb::OnStick;
using Strings = std::vector<std::string>;

namespace {

Installed disc(const std::string& name, uint64_t bytes = 1000, const std::string& id = "") {
    Installed game{OnStick::Disc, "ms0:/ISO/" + name, bytes, rb::key_of_name(name.substr(name.rfind('/') + 1)), name.substr(0, name.rfind('.'))};
    if (!id.empty()) game.key.id = id;
    return game;
}
Installed eboot(const std::string& folder, const std::string& id = "", uint64_t bytes = 1000) {
    Installed game{OnStick::Eboot, "ms0:/PSP/GAME/" + folder, bytes, rb::key_of_name(folder), "Alpha"};
    if (!id.empty()) game.key.id = id;
    return game;
}
rb::Rom a_rom(const std::string& slug, const std::string& name, const std::string& discId = "") {
    rb::Rom rom{1, "Alpha", slug, "", {file(name)}};
    rom.files[0].discId = discId;
    rom.fsName = name;
    return rom;
}
OnServer look(const std::vector<rb::Rom>& roms, const Installed& game, const std::string& placed = "") {
    rb::ServerGames server;
    server.ask_placed([&](int rom, const Installed& one) { return rom == 1 && one.path == placed; });
    server.add(roms);
    CHECK(server.look(game) == OnServer::Unknown);
    server.complete();
    return server.look(game);
}
// As the app makes it.
Item download(const rb::Rom& rom, State state = State::Waiting, uint64_t done = 0) {
    Item item;
    item.id = std::to_string(rom.id);
    item.rom = rom;
    item.place = rb::place(rom, {});
    for (const auto& [file, place] : item.place.files) item.total += file.size;
    item.state = state;
    item.done = done;
    return item;
}
Strings listed(const std::vector<Installed>& games, const std::vector<Item>& downloads) {
    Strings paths;
    for (const rb::RoomRow& row : rb::plan_room(games, {}, downloads, {}, 0).rows) paths.push_back(row.game.path);
    return paths;
}

}  // namespace

TEST(needed_counts_what_stays_free) {
    const rb::Rom psp = a_rom("psp", "Alpha.iso"), gba = a_rom("gba", "Beta.gba"), zip = a_rom("gba", "Gamma.zip");
    const auto needed = [](const std::vector<Item>& downloads) { return rb::plan_room({}, {}, downloads, {}, 0).needed - rb::spareBytes; };
    CHECK(needed({}) == 0 && needed({download(psp)}) == 1000 && needed({download(psp), download(gba)}) == 2000);
    CHECK(needed({download(psp, State::Downloading, 400)}) == 600 && needed({download(psp, State::Paused, 400)}) == 600);
    CHECK(needed({download(psp, State::Ready, 1000), download(gba, State::NeedsAttention)}) == 0);
    CHECK(needed({download(zip)}) == 3000);
    Item endless = download(psp);
    endless.total = ~0ull;
    CHECK(rb::plan_room({}, {}, {endless, endless}, {}, 0).needed == ~0ull);
}

TEST(enough_exactly_when_free_and_chosen_reach_it) {
    const std::vector<Installed> games = {disc("a.iso", 600), disc("b.iso", 400), disc("c.iso", 1)};
    for (const auto& [missing, wanted] : std::vector<std::pair<uint64_t, bool>>{{999, true}, {1000, true}, {1001, false}}) {
        rb::RoomPlan plan = rb::plan_room(games, {}, {download(a_rom("psp", "Alpha.iso"))}, {}, rb::spareBytes + 1000 - missing);
        CHECK(plan.free == rb::spareBytes + 1000 - missing && plan.rows.size() == 3 && plan.chosen() == 0 && !plan.enough());
        plan.tick(0, true);
        CHECK(plan.chosen() == 600 && !plan.enough());
        plan.tick(1, true);
        CHECK(plan.chosen() == 1000 && plan.enough() == wanted);
    }
    CHECK(rb::plan_room({}, {}, {}, {}, rb::spareBytes).enough() && !rb::plan_room({}, {}, {}, {}, rb::spareBytes - 1).enough());
}

TEST(rows_keep_their_order_and_say_what_the_server_has) {
    rb::ServerGames server;
    server.add({a_rom("psp", "b.iso")});
    server.complete();
    const rb::RoomPlan plan = rb::plan_room({disc("a.iso", 9), disc("b.iso", 5)}, server, {}, {}, 0);
    CHECK(plan.rows.size() == 2 && plan.rows[0].game.path == "ms0:/ISO/a.iso" && plan.rows[0].server == OnServer::No &&
          plan.rows[1].server == OnServer::Yes && !plan.rows[0].ticked && !plan.rows[1].ticked);
}

TEST(the_server_has_it) {
    CHECK(look({a_rom("psp", "Alpha.cso")}, disc("alpha.iso")) == OnServer::Yes);
    CHECK(look({a_rom("psp", "Alpha [ULES-00001].iso")}, disc("Alpha.iso", 1000, "ABCD12345")) == OnServer::No);
    CHECK(look({a_rom("psx", "Alpha.pbp", "SLUS00001")}, eboot("SLUS00001", "SLUS00001")) == OnServer::Yes);
    CHECK(look({a_rom("psx", "Alpha.pbp", "SLUS00001")}, eboot("alpha", "SLUS00001")) == OnServer::Yes);
    CHECK(look({a_rom("psp", "Alpha.pbp", "EFGH12345")}, eboot("EFGH12345", "EFGH12345")) == OnServer::Yes);
    CHECK(look({}, disc("Alpha.iso")) == OnServer::No);
    CHECK(look({a_rom("psp", "Beta.iso"), a_rom("gba", "Alpha.gba")}, disc("Alpha.iso")) == OnServer::No);
}

// It can be a changed one, which nobody can download again.
TEST(a_copy_with_another_name_is_not_the_servers) {
    const rb::Rom rom = a_rom("psp", "Other [ABCD-12345].iso"), old = a_rom("psx", "Alpha.pbp", "SLUS00001");
    const Installed mine = disc("mine.iso", 1000, "ABCD12345"), folder = eboot("Mine", "SLUS00001");
    CHECK(look({rom}, mine) == OnServer::No && look({old}, folder) == OnServer::No);
    CHECK(look({rom}, mine, mine.path) == OnServer::Yes && look({old}, folder, folder.path) == OnServer::Yes);
    CHECK(look({rom}, mine, folder.path) == OnServer::No);
    CHECK(look({rom}, disc("other [abcd-12345].iso", 1000, "ABCD12345")) == OnServer::Yes);
}

TEST(only_in_a_form_that_the_psp_cannot_use) {
    const rb::Rom chd = a_rom("psx", "Alpha [SLUS-00001].chd"), pbp = a_rom("psx", "Alpha.pbp", "SLUS00001");
    const Installed mine = eboot("SLUS00001", "SLUS00001");
    CHECK(look({chd}, mine) == OnServer::OtherFormat);
    CHECK(look({chd, pbp}, mine) == OnServer::Yes && look({pbp, chd}, mine) == OnServer::Yes);
    CHECK(look({a_rom("psp", "Alpha.7z")}, disc("Alpha.iso")) == OnServer::OtherFormat);
    // A PS1 game of the same name isn't the PSP's disc.
    CHECK(look({a_rom("psx", "Alpha.pbp")}, disc("Alpha.iso")) == OnServer::No);
}

TEST(what_the_server_no_longer_has) {
    rb::Rom missing = a_rom("psp", "Alpha.iso"), extra = a_rom("psp", "Alpha.iso"), none = a_rom("psp", "Alpha.iso");
    missing.files[0].missing = true;
    extra.files[0].category = "dlc";
    none.files.clear();
    CHECK(look({missing, extra, none}, disc("Alpha.iso")) == OnServer::No);
}

TEST(each_disc_of_a_game_on_the_server_counts_for_itself) {
    rb::Rom rom = a_rom("psx", "Alpha 1.pbp", "SLUS00001");
    rom.files.push_back(file("Alpha 2.pbp"));
    rom.files[1].id = 2;
    rom.files[1].discId = "SLUS00002";
    rom.files[1].missing = true;
    CHECK(look({rom}, eboot("SLUS00001", "SLUS00001")) == OnServer::Yes);
    CHECK(look({rom}, eboot("SLUS00002", "SLUS00002")) == OnServer::No);
}

TEST(a_game_that_is_in_the_queue_is_not_listed) {
    const std::vector<Installed> games = {disc("Alpha.iso"), disc("Cat/alpha.cso"), disc("other name.iso", 1000, "ABCD12345"), disc("Beta.iso"),
                                          eboot("SLUS00001", "SLUS00001"), eboot("Gamma")};
    const auto left_out = [&](const Item& item) {
        const Strings rows = listed(games, {item});
        Strings gone;
        for (const Installed& game : games)
            if (!std::ranges::contains(rows, game.path)) gone.push_back(game.path);
        return gone;
    };
    for (const State state : {State::Waiting, State::Downloading, State::Checking, State::Unpacking, State::Paused, State::NeedsAttention})
        CHECK(left_out(download(a_rom("psp", "Alpha.iso"), state)) == Strings{"ms0:/ISO/Alpha.iso", "ms0:/ISO/Cat/alpha.cso"});
    CHECK(left_out(download(a_rom("psp", "Alpha.iso"), State::Ready)).empty());
    CHECK(left_out(download(a_rom("psp", "Something [ABCD-12345].cso"))) == Strings{"ms0:/ISO/other name.iso"});
    CHECK(left_out(download(a_rom("psx", "Something.pbp", "SLUS00001"))) == Strings{"ms0:/PSP/GAME/SLUS00001"});
    CHECK(left_out(download(a_rom("gba", "Alpha.gba"))).empty());
    // When the queue has lost its names, it can be any game of its console.
    Item old = download(a_rom("psx", "Something.pbp", "SLUS00001"));
    old.rom.files.clear();
    old.rom.fsName.clear();
    old.place.files[0].first.discId.clear();
    CHECK(left_out(old) == Strings{"ms0:/PSP/GAME/SLUS00001", "ms0:/PSP/GAME/Gamma"});
    old.rom.platformSlug = "psp";
    CHECK(left_out(old).size() == games.size());
    old.rom.platformSlug = "gba";
    CHECK(left_out(old) == Strings{"ms0:/PSP/GAME/SLUS00001"});  // only where its files go
}

TEST(what_was_ticked_before_is_shown_ticked) {
    const std::vector<Installed> games = {disc("a.iso", 9), disc("b.iso", 7), disc("c.iso", 5), eboot("SLUS00001", "SLUS00001", 3)};
    Installed other = games[2];
    other.key.id = "ABCD12345";
    const std::vector<rb::Deletion> before = {rb::deletion_of(games[3]), rb::deletion_of(games[0]), rb::deletion_of(other), rb::deletion_of(disc("gone.iso"))};
    rb::RoomPlan plan = rb::plan_room(games, {}, {}, before, 0);
    // Another game is at the path of the third one now.
    CHECK(plan.rows.size() == 4 && plan.rows[0].ticked && !plan.rows[1].ticked && !plan.rows[2].ticked && plan.rows[3].ticked);
    CHECK(plan.chosen() == 12 && plan.deletions() == (std::vector<rb::Deletion>{before[0], before[1]}));
    plan.tick(1, true);
    plan.tick(1, true);
    plan.tick(3, false);
    CHECK(plan.chosen() == 16 && plan.deletions() == (std::vector<rb::Deletion>{before[1], rb::deletion_of(games[1])}));
}

TEST(a_deletion_knows_all_about_the_game) {
    const rb::Deletion ticked = rb::deletion_of(eboot("SLUS00001", "SLUS00001", 77));
    CHECK(ticked == (rb::Deletion{OnStick::Eboot, "ms0:/PSP/GAME/SLUS00001", 77, false, {"SLUS00001", "slus00001"}, "Alpha"}));
}

TEST_MAIN
