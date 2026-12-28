// Which games are on the memory stick, and what that means for the games on the server.
#include "app_tools.hpp"
#include "../../core/source/sfo.hpp"
#include "games.hpp"
#include "rb/batch.hpp"
#include "rb/console.hpp"
#include "rb/room.hpp"

using rb::Installed;
using rb::OnStick;
using rb::Stick;
using Strings = std::vector<std::string>;

namespace {

const std::string indexFile = "ms0:/PSP/GAME/ROMMBRIDGE/data/discs.tsv";

struct Card {
    MemoryFiles files;
    std::atomic<bool> stop = false;
    int reads = 0;  // of games
    Card() {
        files.before = [this](std::string_view name, const std::string& path) { reads += name == "read" && path != indexFile; };
    }
    Card& put(const std::string& path, const std::string& content) {
        files.files["ms0:/" + path].data = content;
        return *this;
    }
    Card& eboot(const std::string& folder, const std::string& category = "ME", const std::string& id = "") {
        return put(folder + "/EBOOT.PBP", an_eboot(category, id));
    }
    std::vector<Installed> games(bool whole = true) {
        Stick stick(files);
        CHECK(stick.scan({}, stop) == whole);
        return stick.games();
    }
    Strings paths(bool whole = true) {
        Strings all;
        for (const Installed& game : games(whole)) all.push_back(game.path);
        std::ranges::sort(all);
        return all;
    }
};

rb::Rom a_rom(const std::string& slug, const std::string& fsName, const std::string& discId = "") {
    rb::Rom rom{1, "Alpha", slug, "", {{11, fsName, "", "game", 1000, "", "", "", false}}};
    rom.files[0].discId = discId;
    rom.fsName = fsName;
    return rom;
}

}  // namespace

TEST(an_iso_says_its_id) {
    Card card;
    card.put("ISO/Beta [ULES00001].iso", an_iso("ABCD-12345")).put("ISO/Nonsense [ULES00002].iso", an_iso("ABCD\n12345"));
    card.put("ISO/Short [ULES00003].ISO", "short").put("ISO/Other [ULES00004].cso", an_iso("ABCD-12345"));
    std::map<std::string, std::string> ids;
    for (const Installed& game : card.games()) {
        CHECK(game.kind == OnStick::Disc);
        ids[game.title] = game.key.id;
    }
    CHECK(ids == (std::map<std::string, std::string>{{"Beta [ULES00001]", "ABCD12345"}, {"Nonsense [ULES00002]", "ULES00002"},
                                                     {"Short [ULES00003]", "ULES00003"}, {"Other [ULES00004]", "ULES00004"}}));
}

TEST(all_disc_formats_largest_first) {
    Card card;
    card.put("ISO/a.cso", "12").put("ISO/b.zso", "1234").put("ISO/c.jso", "1").put("ISO/d.DAX", "123").put("ISO/e.txt", "12345");
    card.put("ISO/._a.cso", "123456").put("ISO/f.iso.part", "1234567");
    const std::vector<Installed> games = card.games();
    CHECK(games.size() == 4 && games[0].path == "ms0:/ISO/b.zso" && games[0].bytes == 4 && games[1].path == "ms0:/ISO/d.DAX" &&
          games[3].path == "ms0:/ISO/c.jso");
    CHECK(games[1].key.stem == "d" && games[1].key.id.empty());
}

TEST(names_that_start_with_a_dot) {
    Card card;
    card.put("ISO/.alpha.iso", "x").put("ISO/.beta Vol. 1/b.cso", "x").put("ISO/._.alpha.iso", "x").put("ISO/._c/c.iso", "x");
    card.eboot("PSP/GAME/.alpha Vol. 1").eboot("PSP/GAME/._alpha");
    CHECK(card.paths() == Strings{"ms0:/ISO/.alpha.iso", "ms0:/ISO/.beta Vol. 1/b.cso", "ms0:/PSP/GAME/.alpha Vol. 1"});
}

TEST(a_known_disc_is_not_read_again) {
    Card card;
    card.put("ISO/a.iso", an_iso("ABCD-12345")).put("ISO/b.iso", an_iso("nothing"));
    CHECK(card.games().size() == 2 && card.reads == 2 && card.files.files.contains(indexFile));
    card.reads = 0;
    const std::vector<Installed> again = card.games();
    CHECK(card.reads == 0 && again.size() == 2);
    CHECK(std::ranges::count(again, "ABCD12345", [](const Installed& game) { return game.key.id; }) == 1);
    // Another size is another disc.
    card.put("ISO/a.iso", an_iso("ULES-00001", 0x9001));
    CHECK(card.games().at(0).key.id == "ULES00001" && card.reads == 1);
    // What is gone leaves the index.
    card.files.files.erase("ms0:/ISO/b.iso");
    card.games();
    CHECK(!has(card.files.files[indexFile].data, "b.iso") && has(card.files.files[indexFile].data, "a.iso"));
}

TEST(a_damaged_index_costs_only_a_new_read) {
    Card card;
    card.put("ISO/a.iso", an_iso("ABCD-12345")).games();
    const std::string good = card.files.files[indexFile].data;
    std::vector<std::string> damaged = {"", "\n", "nonsense", good + good, good + "x"};
    for (size_t at = 0; at < good.size(); ++at) {
        damaged.push_back(good.substr(0, at));
        damaged.push_back(good);
        damaged.back()[at] ^= 1;
    }
    for (const std::string& text : damaged) {
        card.files.files[indexFile].data = text;
        card.reads = 0;
        const std::vector<Installed> games = card.games();
        CHECK(games.size() == 1 && games[0].key.id == "ABCD12345" && card.reads == 1);
        CHECK(card.files.files[indexFile].data == good);
    }
}

TEST(folders_that_are_scanned) {
    Card card;
    card.put("ISO/a.iso", "x").put("ISO/CAT_PSP/b.iso", "x").put("ISO/CAT_PSP/deep/c.iso", "x");
    card.put("ISO/VIDEO/d.iso", "x").put("ISO/video/e.iso", "x").put("ROMs/f.iso", "x");
    card.eboot("PSP/GAME/ONE").eboot("PSP/GAME/CAT_PSX/TWO").eboot("PSP/GAME/CAT_PSX/deep/THREE").eboot("PSP/OTHER/FOUR");
    card.put("PSP/GAME/EBOOT.PBP", an_eboot("ME"));
    CHECK(card.paths() == Strings{"ms0:/ISO/CAT_PSP/b.iso", "ms0:/ISO/a.iso", "ms0:/PSP/GAME/CAT_PSX/TWO", "ms0:/PSP/GAME/ONE"});
}

TEST(only_the_drive_of_the_games) {
    MemoryFiles files;
    files.files["ms0:/ISO/a.iso"].data = "x";
    files.files["ef0:/ISO/b.iso"].data = "x";
    const std::atomic<bool> stop = false;
    Stick stick(files);
    CHECK(stick.scan({{}, "ef0:"}, stop) && stick.games().size() == 1 && stick.games()[0].path == "ef0:/ISO/b.iso");
    CHECK(stick.scan({}, stop) && stick.games().size() == 1 && stick.games()[0].path == "ms0:/ISO/a.iso");
}

TEST(eboots_that_are_games) {
    Card card;
    card.eboot("PSP/GAME/WXYZ12344", "ME", "WXYZ12344").eboot("PSP/GAME/Beta", "EG", "bad id").eboot("PSP/GAME/Tool", "MG");
    card.eboot("PSP/GAME/None", "").put("PSP/GAME/Broken/EBOOT.PBP", "nonsense").put("PSP/GAME/Empty/readme.txt", "x");
    card.put("PSP/GAME/WXYZ12344/keys.bin", "1234").put("PSP/GAME/WXYZ12344/DOCUMENT.DAT", "12");
    const std::vector<Installed> games = card.games();
    CHECK(games.size() == 2);
    CHECK(games[0].path == "ms0:/PSP/GAME/WXYZ12344" && games[0].kind == OnStick::Eboot && games[0].title == "Alpha");
    CHECK(games[0].key.id == "WXYZ12344" && games[0].bytes == an_eboot("ME", "WXYZ12344").size() + 6);
    CHECK(games[1].path == "ms0:/PSP/GAME/Beta" && games[1].key.id.empty() && games[1].key.stem == "beta");
}

TEST(a_folder_with_anything_else_is_no_game) {
    Card card;
    card.eboot("PSP/GAME/SAVES").put("PSP/GAME/SAVES/save.bin", "x");
    card.eboot("PSP/GAME/PLUGIN").put("PSP/GAME/PLUGIN/sub/file", "x");
    card.eboot("PSP/GAME/OUTER").eboot("PSP/GAME/OUTER/INNER");
    card.eboot("PSP/GAME/KEYS").put("PSP/GAME/KEYS/KEYS.BIN/file", "x").put("PSP/GAME/FOLDER/EBOOT.PBP/file", "x");
    CHECK(card.paths().empty());
}

TEST(programs_are_never_listed) {
    Card card;
    for (const char* folder : {"CAT_APPS/A", "cat_utilities/B", "CAT_EMULATORS/C", "ARK", "ARK_Loader", "ark-4", "CAT_PSX/xx_ARK_01234", "ARK_01234", "FasterARK", "Ark/E",
                               "Parkour ARK", "SaveBridge",
                               "my savebridge/D", "ROMMBRIDGE", "rommbridgeprobe", "CAT_PSX/RomMBridge"})
        card.eboot(std::string("PSP/GAME/") + folder, "ME", "WXYZ12344");
    for (const char* disc : {"CAT_APPS/a.iso", "ARK/b.iso", "savebridge/c.iso", "ARK.iso/d.iso"}) card.put(std::string("ISO/") + disc, "x");
    CHECK(card.paths().empty());
}

// They are told apart from the games, because only those can make room.
TEST(what_may_not_be_deleted_is_told_apart) {
    Card card;
    card.eboot("PSP/GAME/Good").eboot("PSP/GAME/Tool", "MG").eboot("PSP/GAME/Extra").put("PSP/GAME/Extra/readme.txt", "x");
    card.eboot("PSP/GAME/CAT_APPS/App").eboot("PSP/GAME/SaveBridge", "MG").eboot("PSP/GAME/ARK_01234", "MG").eboot("PSP/GAME/CAT_X/Tool 2", "MG");
    card.eboot("PSP/GAME/ROMMBRIDGE", "MG").eboot("PSP/GAME/ROMMBRIDGE-SPARE", "MG").eboot("PSP/GAME/CAT_APPS/rommbridge", "MG");
    card.put("ISO/a.iso", "x").put("ISO/CAT_APPS/b.iso", "x").put("ISO/VIDEO/c.iso", "x").put("ISO/savebridge.cso", "x").put("ISO/._d.iso", "x");
    Stick stick(card.files);
    CHECK(stick.scan({}, card.stop));
    CHECK(card.paths() == Strings({"ms0:/ISO/a.iso", "ms0:/PSP/GAME/Good"}));
    Strings others;
    for (const Stick::Other& other : stick.others()) {
        others.push_back(other.path);
        CHECK((other.kind == OnStick::Disc) == other.path.starts_with("ms0:/ISO"));
        CHECK(stick.find(rb::key_of_name(other.path.substr(other.path.rfind('/') + 1))) == nullptr);
    }
    std::ranges::sort(others);
    CHECK(others == Strings({"ms0:/ISO/CAT_APPS/b.iso", "ms0:/ISO/savebridge.cso", "ms0:/PSP/GAME/ARK_01234", "ms0:/PSP/GAME/CAT_APPS/App",
                             "ms0:/PSP/GAME/CAT_APPS/rommbridge", "ms0:/PSP/GAME/CAT_X/Tool 2", "ms0:/PSP/GAME/Extra", "ms0:/PSP/GAME/ROMMBRIDGE",
                             "ms0:/PSP/GAME/ROMMBRIDGE-SPARE", "ms0:/PSP/GAME/SaveBridge", "ms0:/PSP/GAME/Tool"}));
}

TEST(names_that_only_look_like_a_program) {
    Card card;
    for (const char* disc : {"Dark Alpha.iso", "ark.iso", "CAT_PSP/ARK_01234.cso"}) card.put(std::string("ISO/") + disc, "x");
    for (const char* folder : {"Arkade", "Parkour", "CAT_PSX/Dark Alpha"}) card.eboot(std::string("PSP/GAME/") + folder);
    CHECK(card.paths() == Strings{"ms0:/ISO/CAT_PSP/ARK_01234.cso", "ms0:/ISO/Dark Alpha.iso", "ms0:/ISO/ark.iso",
                                  "ms0:/PSP/GAME/Arkade", "ms0:/PSP/GAME/CAT_PSX/Dark Alpha", "ms0:/PSP/GAME/Parkour"});
}

TEST(a_downloaded_eboot_is_always_listed) {
    // In the last two the word appears only when the name is cut, in the second of them only to make room for a number.
    const Strings names = {"Alpha ARK", "Alpha ARK (2)", "ARK", "ARK-4", "ARK_01234", "FasterARK", "Parkour", "Parkour ARK",
                           "SaveBridge", "My savebridge 2", "ROMMBRIDGE", "rommbridgeprobe", "CAT_APPS", "Cat_Games", "update", ".alpha Vol. 1",
                           std::string(196, 'a') + " arkade", std::string(192, 'a') + " arkade"};
    for (const std::string& name : names) {
        Card card;
        rb::Rom rom{1, name, "psx", "", {{11, "a.pbp", "", "game", 1000, "", "", "", false}, {12, "b.pbp", "", "game", 1000, "", "", "", false}}};
        const rb::Placement placed = rb::place(rom, {});
        CHECK(placed.files.size() == 2);
        Strings folders;
        for (const auto& [file, place] : placed.files) {
            card.files.files[place.folder + "/" + place.name].data = an_eboot("ME");
            folders.push_back(place.folder);
        }
        std::ranges::sort(folders);
        CHECK(card.paths() == folders);
    }
}

TEST(a_folder_with_the_name_of_a_disc) {
    Card card;
    card.put("ISO/CAT_PSP/Alpha.iso/readme.txt", "x").put("ISO/Beta.iso/c.iso", "x").put("ISO/a.iso", "x");
    CHECK(card.paths() == Strings{"ms0:/ISO/Beta.iso/c.iso", "ms0:/ISO/a.iso"});
}

TEST(a_scan_that_is_stopped_or_fails) {
    Card card;
    card.put("ISO/a.iso", an_iso("ABCD-12345")).put("ISO/CAT_PSP/b.iso", an_iso("ABCD-12346"));
    card.eboot("PSP/GAME/ONE").eboot("PSP/GAME/CAT_PSX/TWO");
    card.games();
    const std::string index = card.files.files[indexFile].data;
    card.stop = true;
    CHECK(card.paths(false).empty() && card.files.files[indexFile].data == index);
    card.stop = false;
    const std::string isos = "ms0:/ISO";
    const auto before = card.files.before;
    // A folder that can't be read: the rest is still found, and the index keeps what is in that folder.
    card.files.before = [&](std::string_view name, const std::string& path) {
        if (name == "list" && path == isos) card.files.failAt = card.files.calls + 1;
    };
    CHECK(card.paths(false) == (Strings{"ms0:/PSP/GAME/CAT_PSX/TWO", "ms0:/PSP/GAME/ONE"}) && card.files.files[indexFile].data == index);
    card.files.before = before;
    // At each call in turn, with the ids in the index and without it: one that fails, and the player who leaves.
    const auto by_path = [](const std::vector<Installed>& games) {
        std::map<std::string, std::string> keys;
        for (const Installed& game : games) keys[game.path] = game.key.id + "|" + game.key.stem;
        return keys;
    };
    const auto good = by_path(card.games());
    CHECK(good.size() == 4 && good.at("ms0:/ISO/a.iso") == "ABCD12345|a");
    for (const bool indexed : {true, false}) {
        const auto fresh = [&] {
            card.stop = false;
            card.files.calls = card.files.failAt = 0;
            card.files.files.erase(indexFile);
            if (indexed) card.files.files[indexFile].data = index;
        };
        fresh();
        card.games();
        const int calls = card.files.calls;
        for (int at = 1; at <= calls; ++at) {
            fresh();
            card.files.failAt = at;
            Stick stick(card.files);
            const bool whole = stick.scan({}, card.stop);
            const auto keys = by_path(stick.games());
            CHECK(!whole || keys == good);
            for (const auto& [path, key] : keys) CHECK(good.contains(path));

            fresh();
            card.files.before = [&](std::string_view name, const std::string& path) {
                before(name, path);
                if (card.files.calls + 1 == at) card.stop = true;
            };
            CHECK(!stick.scan({}, card.stop));
            CHECK(card.files.calls <= at + 7);  // the rest of one EBOOT's folder, and the index
            if (indexed) CHECK(card.files.files[indexFile].data == index);
            card.files.before = before;
        }
    }
}

// Play knows where the game was.
TEST(one_path_alone) {
    Card card;
    card.put("ISO/RPG/Alpha.iso", an_iso("ABCD-12345")).put("ISO/Beta.cso", "x").eboot("PSP/GAME/Gamma", "ME", "WXYZ12344").eboot("PSP/GAME/Other", "ME", "WXYZ12345");
    Stick stick(card.files);
    stick.look_at("ms0:/ISO/RPG/Alpha.iso");
    CHECK(stick.games().size() == 1 && stick.has(rb::key_of_name("Other name [ABCD12345].iso")));
    bool others = false;
    card.files.before = [&](std::string_view, const std::string& path) { others = others || path.contains("Other"); };
    stick.look_at("ms0:/PSP/GAME/Gamma");
    CHECK(stick.games().size() == 1 && stick.games()[0].key.id == "WXYZ12344" && !others);
    stick.look_at("ms0:/ISO/Alpha.iso");
    CHECK(stick.games().empty());
}

TEST(nothing_there) {
    Card card;
    CHECK(card.paths().empty() && card.files.files.empty());
}

TEST(what_the_stick_has) {
    Card card;
    card.put("ISO/Alpha.iso", an_iso("ABCD-12345")).put("ISO/Beta.cso", "x").eboot("PSP/GAME/Gamma", "ME", "WXYZ12344");
    Stick stick(card.files);
    CHECK(!stick.has(rb::key_of_name("Alpha.iso")));  // nothing before the first scan
    CHECK(stick.scan({}, card.stop));
    for (const char* name : {"other name [ABCD12345].iso", "ALPHA.cso", "Beta.iso", "gamma", "WXYZ12344.pbp"})
        CHECK(stick.has(rb::key_of_name(name)));
    for (const char* name : {"Alpha [ABCD12346].iso", "Delta.iso", ""}) CHECK(!stick.has(rb::key_of_name(name)));
}

TEST(folders_that_the_player_uses) {
    const std::atomic<bool> stop = false;
    Card card;
    rb::Folders found = rb::find_folders(card.files, "ms0:");
    CHECK(found.drive == "ms0:" && found.discs == "ms0:/ISO" && found.psOne == "ms0:/PSP/GAME" && found.pspEboots == "ms0:/PSP/GAME");

    card.put("ISO/a.iso", "x").put("ISO/CAT_PSP/b.iso", "x").put("ISO/CAT_PSP/c.cso", "x").put("ISO/Other/d.iso", "x");
    for (const char* name : {"1", "2", "3"}) card.put(std::string("ISO/VIDEO/") + name + ".iso", "x");
    card.eboot("PSP/GAME/ONE").eboot("PSP/GAME/CAT_PSX/TWO").eboot("PSP/GAME/CAT_PSX/THREE");
    card.eboot("PSP/GAME/CAT_MINIS/FOUR", "EG").eboot("PSP/GAME/CAT_HOMEBREW/FIVE", "MG");
    found = rb::find_folders(card.files, "ms0:");
    CHECK(found.discs == "ms0:/ISO/CAT_PSP" && found.psOne == "ms0:/PSP/GAME/CAT_PSX" && found.pspEboots == "ms0:/PSP/GAME/CAT_MINIS");
    CHECK(card.files.files.count(indexFile) == 0);
    // As many in both: the usual one.
    card.put("ISO/e.iso", "x");
    CHECK(rb::find_folders(card.files, "ms0:").discs == "ms0:/ISO");
    CHECK(rb::find_folders(card.files, "ef0:").discs == "ef0:/ISO");
}

TEST(looking_for_the_folders_can_be_stopped) {
    Card card;
    card.put("ISO/CAT_PSP/b.iso", "x");
    card.stop = true;
    CHECK(rb::find_folders(card.files, "ms0:", &card.stop).discs == "ms0:/ISO" && card.files.calls == 0);
    card.stop = false;
    CHECK(rb::find_folders(card.files, "ms0:", &card.stop).discs == "ms0:/ISO/CAT_PSP");
}

TEST(sfo_of_an_eboot) {
    const std::string pbp = a_pbp({{"BOOTABLE", "1"}, {"CATEGORY", "ME"}, {"DISC_ID", "WXYZ12344"}, {"TITLE", "Alpha\nBeta \xff"}});
    const auto sfo = rb::read_sfo(pbp + "picture");
    CHECK(sfo && sfo->category == "ME" && sfo->discId == "WXYZ12344" && sfo->title == "Alpha Beta \xEF\xBF\xBD");
    const auto bare = rb::read_sfo(a_pbp({}));
    CHECK(bare && bare->discId.empty() && bare->title.empty() && bare->category.empty());
    for (size_t size = 0; size < pbp.size(); ++size) CHECK(!rb::read_sfo(std::string(pbp, 0, size)));
}

TEST(an_sfo_that_wants_too_much) {
    const auto sfo = rb::read_sfo(a_pbp({{"TITLE", std::string(127, 'a') + "\xC3\xA9" + std::string(9000, 'b')}, {"CATEGORY", "ME"}}));
    CHECK(sfo && sfo->title == std::string(127, 'a') && sfo->category == "ME");
    const auto broken = rb::read_sfo(a_pbp({{"TITLE", std::string(9000, '\xff')}}));
    CHECK(broken && broken->title.size() <= 128 && !broken->title.empty() && broken->title.size() % 3 == 0);
    // Real ones have about ten entries.
    std::vector<std::pair<std::string, std::string>> many(100, {"OTHER", ""});
    CHECK(rb::read_sfo(a_pbp(many)));
    many.resize(1000, {"TITLE", ""});
    CHECK(!rb::read_sfo(a_pbp(many)));
}

TEST(damaged_sfo) {
    const std::string pbp = a_pbp({{"CATEGORY", "ME"}, {"DISC_ID", "WXYZ12344"}});
    const auto with = [&](size_t at, uint32_t value, int bytes) { return std::string(pbp).replace(at, static_cast<size_t>(bytes), little(value, bytes)); };
    // The offset and the end of the SFO, its tables and count, and of the first entry its key, length and data.
    for (const size_t at : {8, 12, 48, 52, 56, 64, 72})
        for (const uint32_t value : {0x10000u, 0x7fffffffu, 0xffffffffu}) CHECK(!rb::read_sfo(with(at, value, 4)));
    CHECK(!rb::read_sfo(with(60, 0xffff, 2)));
    CHECK(!rb::read_sfo(with(0, 0x12345678, 4)) && !rb::read_sfo(with(40, 0x12345678, 4)));
    // Whatever one byte becomes, nothing outside the data is read.
    for (size_t at = 0; at < pbp.size(); ++at)
        for (const int value : {0, 1, 0x7f, 0x80, 0xff}) rb::read_sfo(with(at, static_cast<uint32_t>(value), 1));
}

TEST(a_game_with_the_same_id_or_name_is_there) {
    Card card;
    card.put("ISO/CAT_PSP/Any [ABCD12345].cso", "x").eboot("PSP/GAME/CAT_PSX/Other", "ME", "WXYZ12344");
    Stick stick(card.files);
    CHECK(stick.scan({}, card.stop));
    const auto there = [&](const rb::Rom& rom) {
        const rb::BatchPlan plan = rb::plan_batch({rom}, {}, card.files, {}, false, {}, false, &stick);
        const rb::BatchPlan replace = rb::plan_batch({rom}, {}, card.files, {}, true, {}, false, &stick);
        CHECK(plan.existing.size() + plan.start.size() == 1 && replace.start.size() == 1);
        CHECK(replace.start.at(0).replace == (plan.existing.size() == 1));
        return plan.existing.size() == 1;
    };
    CHECK(there(a_rom("psp", "Alpha [ABCD12345].iso")) && there(a_rom("psp", "any [abcd12345].iso")));
    CHECK(!there(a_rom("psp", "Alpha.iso")) && !there(a_rom("psp", "Alpha [ABCD12346].iso")));
    CHECK(there(a_rom("psx", "Alpha.pbp", "WXYZ12344")) && there(a_rom("psx", "other.pbp")));
    // The id in the file decides, not the name.
    CHECK(!there(a_rom("psx", "Other.pbp", "WXYZ12345")) && !there(a_rom("psx", "Alpha [WXYZ12344].pbp", "WXYZ12345")));
    CHECK(!there(a_rom("gba", "other.gba")));  // another console's
}

TEST(a_retro_game_with_the_same_stem_is_there) {
    Card card;
    card.put("ROMs/gba/ALPHA.7z", "x").put("ROMs/gba/Beta.sav", "x").put("ROMs/gba/Gamma/file", "x").put("ROMs/gba/Delta.zip", "x");
    card.put("ROMs/gb/Epsilon.gb", "x").put("ROMs/gba/Zeta.gba/file", "x").put("ROMs/gba/Eta.7z/file", "x").put("ROMs/gba/Eta.zip", "x");
    const auto there = [&](const char* name, bool keepZips = false) {
        return rb::plan_batch({a_rom("gba", name)}, {}, card.files, {}, false, {}, keepZips).existing.size() == 1;
    };
    CHECK(there("Alpha.gba") && there("Alpha.zip"));
    CHECK(!there("Beta.gba") && !there("Gamma.gba") && !there("Epsilon.gba"));
    // A folder is no game, whatever its name.
    CHECK(!there("Zeta.gba") && !there("Zeta.zip") && !there("Eta.zip") && there("Eta.gba"));
    // What can't be looked at may be one.
    for (const std::string call : {"list", "size"}) {
        card.files.before = [&, call](std::string_view name, const std::string& path) {
            if (name == call && path.starts_with("ms0:/ROMs/gba")) card.files.failAt = card.files.calls + 1;
        };
        card.put("ROMs/gba/Theta.gba", "x");
        CHECK(there("Theta.gba"));
    }
    card.files.before = nullptr;
    // A zip counts for a zip only when zips are to stay, as everywhere.
    CHECK(there("Delta.gba") && !there("Delta.zip") && there("Delta.zip", true));
}

namespace {

// A PSP whose library has one PS1 game.
struct WithPs1 : Ps3 {
    const std::string pbp = an_eboot("ME", "WXYZ12344") + std::string(500, 'x');
    WithPs1() {
        site.platforms = R"([{"id":5,"slug":"psx","name":"PlayStation","rom_count":1}])";
        site.games = {{11, "Alpha", "psx", {{111, "alpha.pbp", pbp.size()}}}};
        serve_as(site.games[0], pbp);
    }
    WithPs1& open_game() {
        start().open_platform("PlayStation").press(Key::Ok);
        CHECK(view().title == "Alpha");
        return *this;
    }
};

}  // namespace

TEST(a_ps1_game_goes_to_the_folder_of_its_id) {
    WithPs1 psp;
    psp.open_game().press(Key::Ok).download();
    CHECK(psp.files.files["ms0:/PSP/GAME/WXYZ12344/EBOOT.PBP"].data == psp.pbp);
}

TEST(a_retry_of_a_ps1_game_goes_on_where_it_was) {
    WithPs1 psp;
    psp.open_game().press(Key::Ok);
    psp.downloads.fetches.clear();
    psp.downloads.dropAfter = 400;
    psp.downloads.onFetch = [&] {
        if (psp.downloads.fetches.size() == 2) psp.downloads.next = {FetchEnd::Missing};
    };
    psp.download();
    CHECK(has(row(psp.view(), "Alpha").note, "no longer on the server"));
    psp.downloads.dropAfter = 0;
    psp.press(Key::Ok).go_to("Try again").press(Key::Ok).download();
    CHECK(psp.view().detail == "1 ready" && psp.downloads.fetches.back().offset == 400);
    CHECK(psp.files.files["ms0:/PSP/GAME/WXYZ12344/EBOOT.PBP"].data == psp.pbp);
}

TEST(a_game_elsewhere_on_the_stick_is_not_downloaded_twice) {
    WithPs1 psp;
    psp.files.files["ms0:/PSP/GAME/CAT_PSX/Mine/EBOOT.PBP"].data = an_eboot("ME", "WXYZ12344");
    // Its id on the server is read only when it is chosen. Then its page offers no second one.
    const auto stays = [](WithPs1& mine) {
        CHECK(mine.view().title == "Alpha" && mine.view().message == "This game is already on this PSP.");
        CHECK(has(all_text(mine.view()), "PSP / GAME / CAT_PSX") && label(mine.view(), Key::Ok) == "Delete from this PSP");
        for (const Row& row : mine.view().rows) CHECK(!has(row.text, "Download"));
        // X again, for the button that was there before, deletes nothing either: at most it asks, and then "Keep" is chosen.
        const auto games = [&] { return std::ranges::count_if(mine.files.files, [](const auto& file) { return file.first.ends_with("/EBOOT.PBP"); }); };
        CHECK(games() == 1);
        mine.press(Key::Ok);
        if (mine.view().asks) mine.press(Key::Ok);
        mine.press(Key::Downloads).download();
        CHECK(mine.view().title == "Downloads" && mine.view().rows.empty() && games() == 1);
    };
    psp.open_game().press(Key::Ok);
    stays(psp);

    // Moved since the page was opened, which still has its button.
    WithPs1 moved;
    moved.files.files["ms0:/PSP/GAME/WXYZ12344/EBOOT.PBP"].data = moved.pbp;
    moved.open_game().press(Key::Ok);
    CHECK(row(moved.view(), "Download again").kind == RowKind::Button);
    auto file = moved.files.files.extract("ms0:/PSP/GAME/WXYZ12344/EBOOT.PBP");
    file.key() = "ms0:/PSP/GAME/CAT_PSX/WXYZ12344/EBOOT.PBP";
    moved.files.files.insert(std::move(file));
    moved.press(Key::Ok);
    stays(moved);
}

TEST(the_library_marks_what_is_on_the_stick) {
    Ps3 psp;
    psp.site.platforms = R"([{"id":5,"slug":"psx","name":"PlayStation","rom_count":2}])";
    psp.site.games = {{11, "Alpha", "psx", {{111, "alpha.pbp", 1000}}}};
    psp.files.files["ms0:/PSP/GAME/CAT_PSX/X/EBOOT.PBP"].data = an_eboot("ME", "WXYZ12344");  // "x" is every game's name on the server
    psp.start().open_platform("PlayStation");
    CHECK(psp.view().cells.at(0).onThisPs3);
}

TEST(the_marks_stay_with_their_games_in_another_order) {
    Ps3 psp;
    psp.site.games = {{11, "Alpha One", "psp", {{111, "one.iso", 1000}}},
                      {12, "Alpha Three", "gba", {{121, "three.gba", 3000}}},
                      {13, "Alpha Two", "psp", {{131, "two.iso", 2000}}}};
    psp.files.files["ms0:/ISO/one.iso"].data = std::string(1000, 'x');
    int scans = 0;
    psp.files.before = [&](std::string_view name, const std::string& path) { scans += name == "list" && path == "ms0:/ISO"; };
    psp.start().show_all_consoles().press(Key::Search).type("Alpha").press(Key::ChangeView);
    const auto marks = [&] {
        std::string text;
        for (const Cell& cell : psp.view().cells) text += cell.name + ":" + cell.state + (cell.onThisPs3 ? "+" : "") + "\n";
        return text;
    };
    CHECK(marks() == "Alpha One:On this PSP+\nAlpha Three:\nAlpha Two:\n");
    psp.press(Key::Sort).go_to("Largest first").press(Key::Ok);
    CHECK(marks() == "Alpha Three:\nAlpha Two:\nAlpha One:On this PSP+\n");
    CHECK(scans == 1);  // another order doesn't read the stick again
}

// My games does it at the start, and the lists use that.
TEST(the_stick_is_scanned_again_until_all_was_read) {
    Ps3 psp;
    const std::string gba = R"({"id":7,"slug":"gba","name":"Game Boy Advance","rom_count":1}])";
    psp.site.platforms = "[" + gba;
    psp.site.games = {{11, "Alpha", "psx", {{111, "alpha.pbp", 1000}}}, {12, "Beta", "gba", {{121, "beta.gba", 1000}}}};
    int scans = 0, told = 0;
    bool broken = true;
    psp.log = [&](const char* what, long long) { told += has(what, "memory stick not read fully"); };
    psp.files.before = [&](std::string_view name, const std::string& path) {
        if (name != "list" || path != "ms0:/ISO") return;
        ++scans;
        if (broken) psp.files.failAt = psp.files.calls + 1;
    };
    psp.files.files["ms0:/ISO/a.cso"].data = "x";
    psp.start().open_platform("Game Boy Advance").press({Key::Ok, Key::Ok});
    CHECK(scans == 1 && told == 1 && psp.view().title == "Downloads");
    // Until it was read whole, each part of a list tries again.
    psp.site.platforms = R"([{"id":5,"slug":"psx","name":"PlayStation","rom_count":1},)" + gba;
    psp.start();
    CHECK(scans == 2 && told == 2);
    for (const int wanted : {3, 4}) {
        psp.open_platform("PlayStation").press(Key::Back);
        CHECK(scans == wanted && told == wanted);
    }
    broken = false;
    for (int i = 0; i < 2; ++i) psp.open_platform("PlayStation").press(Key::Back);
    CHECK(scans == 5 && told == 4);
}

TEST(a_server_that_fails_is_asked_for_one_id) {
    const auto asked = [](FetchEnd end) {
        Ps3 psp;
        psp.site.platforms = R"([{"id":5,"slug":"psx","name":"PlayStation","rom_count":1}])";
        psp.site.games = {{11, "Alpha", "psx", {{111, "a.pbp", 1000}, {112, "b.pbp", 1000}, {113, "c.pbp", 1000}}}};
        for (const GameFile& file : psp.site.games[0].files) psp.downloads.refuses[rb::file_address(origin, 11, file.id, file.name)] = end;
        psp.start().open_platform("PlayStation").press({Key::Ok, Key::Ok});
        return psp.downloads.fetches.size();
    };
    for (const FetchEnd end : {FetchEnd::Offline, FetchEnd::BadCertificate, FetchEnd::Unauthorized, FetchEnd::ServerBusy}) CHECK(asked(end) == 1);
    CHECK(asked(FetchEnd::Missing) == 3);  // that is about one file
}

TEST_MAIN
