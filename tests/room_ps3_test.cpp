// What a PS3 may delete to make room for a download. A file that is wrongly left out costs nothing, one that is wrongly deleted
// may be gone for good. So most tests also look whether every other file is as it was.
#include "../core/source/making_room.hpp"
#include "../core/source/queue_file.hpp"
#include "psp/games.hpp"
#include "queue_tools.hpp"
#include "rb/room.hpp"
#include "short_memory.hpp"

#include <utility>

using rb::Deletion;
using rb::Installed;
using rb::Look;
using rb::OnServer;
using rb::OnStick;

namespace {

using Strings = std::vector<std::string>;
using Drive = std::map<std::string, std::string>;

const std::string packages = "/dev_hdd0/packages/", ps3Isos = "/dev_hdd0/PS3ISO/", psxIsos = "/dev_hdd0/PSXISO/", pspIsos = "/dev_hdd0/PSPISO/";
const std::string gameBoy = "/dev_hdd0/ps3gba/roms/", ds = "/dev_hdd0/salsads/", installedGames = "/dev_hdd0/game/";
const std::string noSpace = "Not enough space";
const std::string gameId = "UP9999-BLUS00001_00-MADEUPGAME000001", otherId = "UP9999-BLUS00002_00-MADEUPGAME000002";

std::string big(uint64_t value, int bytes) {
    std::string text;
    for (int i = bytes; i-- > 0;) text += static_cast<char>(value >> (8 * i) & 255);
    return text;
}
std::string entry(uint32_t id, const std::string& value) { return big(id, 4) + big(value.size(), 4) + value; }

// The start of a package, as in PSL1GHT's pkg.py. type 5 is a game, 4 its data. flags: 0x10 is an update.
struct Made3 {
    std::string id = gameId;
    size_t size = 50000;
    uint32_t type = 5, flags = 0x4e;
    std::string more = {};  // other entries
    uint32_t extra = 0;     // so many of them
};
std::string a_package(const Made3& made = {}) {
    const std::string about = entry(1, big(3, 4)) + entry(2, big(made.type, 4)) + entry(3, big(made.flags, 4)) + made.more;
    std::string text = std::string("\x7fPKG\x80\0\0\x01", 8) + big(0xc0, 4) + big(3 + made.extra, 4) + big(0x80, 4) + big(1, 4) +
                       big(made.size, 8) + big(0x400, 8) + big(made.size - 0x400 - 0x60, 8) + made.id;
    text.resize(0xc0, '\0');
    text += about;
    text.resize(made.size, 'x');
    return text;
}
std::string a_sfo(const std::string& id, const std::string& category = "HG", const std::string& title = "Alpha") {
    return a_pbp({{"CATEGORY", category}, {"TITLE", title}, {"TITLE_ID", id}}).substr(40);
}
std::string a_disc(size_t size = 50000, char fill = 'd') {
    std::string iso(size, fill);
    iso.replace(0x8001, 5, "CD001");
    return iso;
}

struct Ps3 {
    World world;
    std::vector<Deletion> ticked;
    Strings removed;  // every file and folder that the queue deleted or tried to, but its own and those of downloads

    // free: besides what always stays free.
    explicit Ps3(uint64_t free = 10000) {
        world.files.space = rb::spareBytes + free;
        for (const std::string& path : {installedGames + "BLUS00099/USRDIR/EBOOT.BIN", std::string("/dev_hdd0/exdata/") + gameId + ".rap",
                                        std::string("/dev_hdd0/home/00000001/savedata/BLUS00001/DATA.BIN"), ps3Isos + "Notes.txt"})
            world.put(path, "mine");
        watch();
    }
    void watch() {
        world.files.before = [this](std::string_view call, const std::string& path) { note(call, path); };
    }
    void note(std::string_view call, const std::string& path) {
        if (call.starts_with("remove") && !path.starts_with(data) && !path.ends_with(".part") && !path.ends_with(".old"))
            removed.push_back(path);
    }
    Console* operator->() { return world.operator->(); }
    void put(const std::string& path, const std::string& content = "x") { world.put(path, content); }
    void install(const std::string& id = "BLUS00001") {
        put(installedGames + id + "/PARAM.SFO", a_sfo(id));
        put(installedGames + id + "/USRDIR/EBOOT.BIN", "program");
    }
    std::vector<Installed> scan(bool whole = true) {
        const std::atomic<bool> never = false;
        std::vector<Installed> found;
        CHECK(rb::scan_removable(world.files, {}, never, found) == whole);
        return found;
    }
    Strings paths(bool whole = true) {
        Strings found;
        for (const Installed& one : scan(whole)) found.push_back(one.path);
        std::ranges::sort(found);
        return found;
    }
    bool lists(const std::string& path) { return std::ranges::contains(paths(), path); }
    Installed at(const std::string& path) {
        for (const Installed& one : scan())
            if (one.path == path) return one;
        CHECK(!"not listed");
        return {OnStick::Disc, {}, 0, {}, {}};
    }
    void tick(const std::string& path, bool served = false) {
        ticked.push_back(rb::deletion_of(at(path)));
        ticked.back().served = served;
    }
    void disc(const std::string& path, size_t size = 50000) {
        put(path, a_disc(size));
        tick(path);
    }
    Item game(int id, size_t size) {
        Item item = ::game(world.http, id, size);
        item.rom.fsName = item.place.files[0].first.name;
        return item;
    }
    void add(std::vector<Item> items) { world->queue.add(std::move(items), std::exchange(ticked, {})); }

    Drive drive() const {
        Drive found;
        for (const auto& [path, file] : world.files.files)
            if (!path.starts_with(data)) found[path] = file.data;
        return found;
    }
    Drive after(Drive before, const Strings& gone, const std::vector<Item>& there) const {
        for (const std::string& path : gone) before.erase(path);
        for (const Item& item : there)
            for (size_t i = 0; i < item.place.files.size(); ++i)
                before[item.place.files[i].second.folder + "/" + item.place.files[i].second.name] = world.http.served.at(address(item, i)).content;
        return before;
    }
    std::vector<Deletion> saved() const {
        rb::Entries entries;
        bool paused = false;
        std::vector<Deletion> deletions;
        const std::string text = world.content(queueFile);
        if (text != "nothing there") CHECK(rb::from_text(text, entries, paused, &deletions) == rb::Loaded::All);
        return deletions;
    }
};

rb::Rom on_server(const std::string& console, const std::string& name, uint64_t size) {
    rb::Rom rom{1, "Alpha", console, "", {}};
    rom.fsName = name;
    rom.files.push_back({1, name, "", "game", size, "", "", "", false});
    return rom;
}
rb::ServerGames server_with(const std::vector<rb::Rom>& roms) {
    rb::ServerGames server;
    server.add(roms);
    server.complete();
    return server;
}
// An unfinished download of a file, without anything on a server.
Item download(const std::string& console, const std::string& name, const std::string& folder, State state = State::Waiting) {
    Item item;
    item.id = "7";
    item.rom.id = 7;
    item.rom.platformSlug = console;
    item.rom.fsName = name;
    item.state = state;
    item.place.files.push_back({{70, name, "", "game", 1000, "", "", "", false}, {folder.substr(0, folder.size() - 1), name, rb::Check::SizeOnly}});
    return item;
}
Strings rows(const std::vector<Installed>& games, const rb::ServerGames& server, const std::vector<Item>& downloads) {
    Strings found;
    for (const rb::RoomRow& row : rb::plan_room(games, server, downloads, {}, 0).rows) found.push_back(row.game.path);
    return found;
}

const std::string a = ps3Isos + "a.iso", b = pspIsos + "b.iso", c = gameBoy + "c.gba", p = packages + "p.pkg";

}  // namespace

// ---- What is listed

TEST(all_kinds_largest_first) {
    Ps3 ps3;
    ps3.install();
    ps3.put(p, a_package({.size = 60000}));
    ps3.put(a, a_disc(90000));
    ps3.put(b, a_disc(80000));
    ps3.put(psxIsos + "d.ISO", a_disc(70000));
    ps3.put(c, bytes(500, 1));
    ps3.put(gameBoy + "e.gb", bytes(400, 1));
    ps3.put(ds + "f.nds", bytes(300, 1));
    ps3.put(roms + "g.sfc", bytes(200, 1));
    ps3.put(roms + "h.zip", bytes(100, 1));
    const std::vector<Installed> found = ps3.scan();
    const std::vector<std::tuple<OnStick, std::string, std::string, uint64_t, std::string>> wanted = {
        {OnStick::Disc, a, "a", 90000, "ps3"},           {OnStick::Disc, b, "b", 80000, "psp"},
        {OnStick::Disc, psxIsos + "d.ISO", "d", 70000, "psx"}, {OnStick::Package, p, "Alpha", 60000, "ps3"},
        {OnStick::Retro, c, "c", 500, "gba"},            {OnStick::Retro, gameBoy + "e.gb", "e", 400, "gb"},
        {OnStick::Retro, ds + "f.nds", "f", 300, "nds"}, {OnStick::Retro, roms + "g.sfc", "g", 200, "snes"},
        {OnStick::Retro, roms + "h.zip", "h", 100, "snes"}};
    CHECK(found.size() == wanted.size());
    for (size_t i = 0; i < std::min(found.size(), wanted.size()); ++i) {
        const auto& [kind, path, title, size, console] = wanted[i];
        const Installed& one = found[i];
        const bool good = one.kind == kind && one.path == path && one.title == title && one.bytes == size && !one.consoles.empty() &&
                          one.consoles[0] == console && one.installed == (kind == OnStick::Package);
        if (!good) std::printf("  %zu: %s\n", i, one.path.c_str());
        CHECK(good);
    }
    if (found.size() > 5) CHECK(found[3].key.id == gameId && found[5].consoles == (Strings{"gb", "gbc"}));
}

TEST(nothing_outside_these_folders) {
    Ps3 ps3;
    ps3.put(a, a_disc());
    const Strings others = {"/dev_hdd0/a.iso", "/dev_hdd0/PS3ISO2/a.iso", "/dev_hdd0/ps3iso/a.iso", ps3Isos + "Cat/a.iso", "/dev_hdd0/GAMES/a.iso",
                            "/dev_hdd0/ROMS/a.sfc", "/dev_hdd0/ROMS/unknown/a.sfc", "/dev_hdd0/ROMS/psx/a.iso", "/dev_hdd0/ROMS/gba/a.gba",
                            "/dev_hdd0/roms/snes/a.sfc", roms + "Cat/a.sfc", "/dev_usb000/PS3ISO/a.iso", "/dev_hdd0/ps3gba/a.gba",
                            "/dev_hdd0/ps3gba/covers/a.gba", "/dev_hdd0/PS2ISO/a.iso", data + "/a.pkg", installedGames + "a.pkg"};
    for (const std::string& path : others) {
        const std::string content = path.ends_with("pkg") ? a_package() : a_disc();
        ps3.put(path, content);
    }
    CHECK(ps3.paths() == Strings{a});
    for (const std::string& path : others)
        for (const OnStick kind : {OnStick::Disc, OnStick::Eboot, OnStick::Package, OnStick::Retro}) CHECK(!rb::may_be_deleted(kind, path));
}

TEST(only_the_emulators_folders_in_use) {
    Ps3 ps3;
    ps3.put(roms + "a.sfc");
    ps3.put("/dev_hdd0/mine/b.sfc");
    std::vector<Installed> found;
    const std::atomic<bool> never = false;
    rb::Folders folders;
    folders.retro["snes"] = "/dev_hdd0/mine";
    CHECK(rb::scan_removable(ps3.world.files, folders, never, found) && found.empty());
}

TEST(unknown_endings_and_empty_or_hidden_files) {
    Ps3 ps3;
    for (const std::string& path : {ps3Isos + "a.cso", ps3Isos + "a", ps3Isos + ".iso", ps3Isos + "._a.iso", ps3Isos + "a.iso.part", ps3Isos + "a.iso.old",
                                    packages + "a.pkg.part", packages + "a.rap", packages + "a.iso", roms + "a.srm", roms + "a.state", roms + "a.txt",
                                    roms + "a.gba", gameBoy + "a.zip", gameBoy + "a.sav", ds + "a.dsv", std::string("/dev_hdd0/ROMS/arcade/a.bin")})
        ps3.put(path, path.starts_with(packages) ? a_package() : a_disc());
    ps3.put(roms + "empty.sfc", "");
    ps3.put(roms + "bad\xff.sfc");
    ps3.put(roms + "line\nbreak.sfc");
    CHECK(ps3.paths().empty());
}

TEST(what_an_emulator_needs_itself_is_no_game) {
    Ps3 ps3;
    const std::string arcade = "/dev_hdd0/ROMS/arcade/";
    for (const std::string& path : {arcade + "neogeo.zip", arcade + "NeoGeo.zip", arcade + "pgm.zip", arcade + "qsound.zip", roms + "[BIOS] Alpha.sfc",
                                    std::string("/dev_hdd0/ROMS/tg16/syscard3.pce"), std::string("/dev_hdd0/ROMS/genesis/bios_MD.bin"),
                                    std::string("/dev_hdd0/ROMS/intellivision/exec.bin"), std::string("/dev_hdd0/ROMS/odyssey-2/o2rom.bin"),
                                    gameBoy + "gba_bios.gba"})
        ps3.put(path);
    ps3.put(arcade + "alpha.zip");
    CHECK(ps3.paths() == Strings{arcade + "alpha.zip"});
}

TEST(what_can_hold_a_players_own_save) {
    Ps3 ps3;
    for (const std::string path : {"zxs/a.sna", "zxs/a.z80", "acpc/a.sna", "acpc/a.dsk", "amiga/a.adf", "atari-st/a.st", "atari-st/a.msa"})
        ps3.put("/dev_hdd0/ROMS/" + path);
    ps3.put("/dev_hdd0/ROMS/zxs/b.tzx");
    CHECK(ps3.paths() == Strings{"/dev_hdd0/ROMS/zxs/b.tzx"});
}

TEST(games_of_several_files) {
    const std::string cd = "/dev_hdd0/ROMS/segacd/";
    const std::vector<Strings> together = {
        {psxIsos + "a.cue", psxIsos + "a.bin"},
        {psxIsos + "a.iso", psxIsos + "A.CUE"},
        {ps3Isos + "a.iso.0", ps3Isos + "a.iso.1"},
        {ps3Isos + "a.iso", ps3Isos + "a.iso.1"},
        {ps3Isos + "a.iso", ps3Isos + "a.iso.66600"},
        {pspIsos + "a.iso", pspIsos + "a.m3u"},
        {roms + "a.zip", roms + "a.z01"},
        {roms + "a.7z", roms + "a.7z.002"},
        {cd + "a.bin"},
        {cd + "a.iso"},
        {cd + "a.cue"},
        {psxIsos + "a (Disc 1).iso", psxIsos + "a (Disc 2).iso"},
        {std::string("/dev_hdd0/ROMS/zxs/a (Tape 1 of 2).tzx")},
    };
    for (const Strings& files : together) {
        Ps3 ps3;
        for (const std::string& path : files) ps3.put(path, a_disc());
        ps3.put(psxIsos + "b.iso", a_disc());
        const bool good = ps3.paths() == Strings{psxIsos + "b.iso"};
        if (!good) std::printf("  %s\n", files[0].c_str());
        CHECK(good);
    }
    // A picture belongs to the game, but isn't a part of it.
    Ps3 ps3;
    for (const std::string name : {"a.iso", "a.png", "a.iso.jpg"}) ps3.put(ps3Isos + name, a_disc());
    ps3.put(cd + "a.chd");
    CHECK(ps3.paths() == (Strings{ps3Isos + "a.iso", cd + "a.chd"}));
}

TEST(a_game_in_a_single_bin) {
    const std::string genesis = "/dev_hdd0/ROMS/genesis/";
    for (const std::string name : {"a.bin", "A.BIN"}) {
        Ps3 ps3;
        ps3.put(genesis + name);
        CHECK(ps3.paths() == Strings{genesis + name});
        for (const std::string other : {"cue", "ccd", "img", "sub", "mds", "mdf", "gdi", "toc", "m3u", "bin.1"}) {
            const std::string path = genesis + "a." + other;
            ps3.put(path);
            CHECK(ps3.paths().empty());
            ps3.world.files.files.erase(path);
        }
        // It is still a part for the others.
        ps3.put(genesis + "a.md");
        CHECK(ps3.paths() == Strings{genesis + name});
    }
    Ps3 ps3;
    ps3.put(genesis + "a (Track 02).bin");
    CHECK(ps3.paths().empty());
}

TEST(a_file_that_a_list_of_tracks_names) {
    for (const std::string list : {"Other.cue", "Other.m3u"}) {
        Ps3 ps3;
        ps3.put(psxIsos + "Track.iso", a_disc());
        ps3.put(psxIsos + "b.iso", a_disc());
        ps3.put(psxIsos + list, "FILE \"track.ISO\" BINARY\n");
        CHECK(ps3.paths() == Strings{psxIsos + "b.iso"});
        // One that is too long to be read can name them all.
        ps3.put(psxIsos + list, std::string(100000, 'x'));
        CHECK(ps3.paths().empty());
        ps3.world.files.files.erase(psxIsos + list);
        ps3.put(psxIsos + list + "/x");
        CHECK(ps3.paths().size() == 2);
    }
}

TEST(folders_and_links) {
    Ps3 ps3;
    ps3.put(packages + "x.pkg/USRDIR/EBOOT.BIN");
    ps3.put(ps3Isos + "x.iso/inside.iso", a_disc());
    ps3.put(a, a_disc());
    ps3.put(b, a_disc());
    ps3.put(roms + "g.sfc");
    CHECK(ps3.paths() == (Strings{a, b, roms + "g.sfc"}));
    ps3.world.files.links = {a};
    CHECK(ps3.paths() == (Strings{b, roms + "g.sfc"}));
    // Nor what is in a folder that is one, or that is reached through one.
    ps3.world.files.links = {"/dev_hdd0/PS3ISO", "/dev_hdd0/ROMS"};
    CHECK(ps3.paths() == Strings{b});
    Deletion ticked = rb::deletion_of(ps3.at(b));
    Strings files;
    CHECK(rb::look_again(ps3.world.files, ticked, files) == Look::Same && files == Strings{b});
    ps3.world.files.links = {"/dev_hdd0/PSPISO"};
    CHECK(rb::look_again(ps3.world.files, ticked, files) == Look::Other && files.empty());
}

TEST(a_disc_image_needs_its_header) {
    Ps3 ps3;
    for (const size_t at : {0x8001, 0x9311, 0x9319}) {
        std::string content = bytes(60000, 1);
        content.replace(at, 5, "CD001");
        ps3.put(a, content);
        CHECK(ps3.lists(a));
        ps3.put(a, content.substr(0, at + 4));
        CHECK(!ps3.lists(a));
    }
    ps3.put(a, bytes(60000, 1));
    CHECK(!ps3.lists(a));
}

// ---- Packages

TEST(packages_with_a_damaged_header) {
    const std::string good = a_package();
    Ps3 ps3;
    ps3.install();
    ps3.put(p, good);
    CHECK(ps3.lists(p) && ps3.at(p).installed);
    const auto with = [&](size_t at, const std::string& value) {
        std::string text = good;
        return text.replace(at, value.size(), value);
    };
    const std::vector<std::pair<const char*, std::string>> damaged = {
        {"cut off", good.substr(0, 49999)},
        {"only the header", good.substr(0, 128)},
        {"less than the header", good.substr(0, 100)},
        {"longer", good + "x"},
        {"no package", with(0, "x")},
        {"a Vita's", with(7, "\x02")},
        {"another size", with(24, big(49999, 8))},
        {"an endless size", with(24, big(~0ull, 8))},
        {"data after the end", with(40, big(50000, 8))},
        {"data far after the end", with(32, big(~0ull - 5, 8))},
        {"endless data", with(40, big(~0ull, 8))},
        {"no content id", with(48, std::string(48, '\0'))},
        {"small letters", with(48, "up9999")},
        {"a content id that goes on", with(48 + 36, "X")},
        {"something behind the content id", with(48 + 40, "X")},
    };
    for (const auto& [what, content] : damaged) {
        ps3.put(p, content);
        const bool gone = !ps3.lists(p);
        if (!gone) std::printf("  %s\n", what);
        CHECK(gone);
    }
}

TEST(installed_is_only_a_whole_game_that_is_there) {
    Ps3 ps3;
    ps3.install();
    const auto installed = [&](const std::string& package) {
        ps3.put(p, package);
        return ps3.at(p).installed;
    };
    CHECK(installed(a_package()) && installed(a_package({.flags = 0x0e})));
    CHECK(installed(a_package({.more = entry(6, std::string("BLUS00001\0\0\0", 12)) + entry(10, std::string(8, '\0') + std::string("BLUS00001\0\0\0", 12)), .extra = 2})));
    const std::string two = entry(2, big(5, 4)) + entry(3, big(0x4e, 4));
    const auto entries_at = [&](size_t at, int count) {
        return a_package().replace(8, 8, big(at, 4) + big(count, 4)).replace(at, two.size(), two);
    };
    CHECK(installed(entries_at(0x80, 2)) && installed(entries_at(4096 - two.size(), 2)));
    std::string many;
    for (int i = 0; i < 70; ++i) many += entry(9, "");
    const std::vector<std::pair<const char*, std::string>> others = {
        {"good entries in the header", entries_at(0x60, 2)},
        {"one entry after all that is read", entries_at(4096 - two.size(), 3)},
        {"more entries than any game", a_package({.more = many, .extra = 70})},
        {"an update", a_package({.flags = 0x5e})},
        {"an update without more", a_package({.flags = 0x10})},
        {"an add-on", a_package({.type = 4, .flags = 0x08})},
        {"an update as game data", a_package({.type = 4, .flags = 0x5e})},
        {"without a program", a_package({.flags = 0x0c})},
        {"for a disc", a_package({.flags = 0x84e})},
        {"an unknown flag", a_package({.flags = 0x104e})},
        {"a PS1 game", a_package({.type = 6})},
        {"a theme", a_package({.type = 9})},
        {"an unknown type", a_package({.type = 77})},
        {"another folder", a_package({.more = entry(10, std::string(8, '\0') + "BLUS00001DLC1"), .extra = 1})},
        {"another title id", a_package({.more = entry(6, std::string("BLUS00002\0\0\0", 12)), .extra = 1})},
        {"two types", a_package({.more = entry(2, big(5, 4)), .extra = 1})},
        {"two flags", a_package({.more = entry(3, big(0x4e, 4)), .extra = 1})},
        {"more entries than it has", a_package({.extra = 1})},
        {"very many entries", a_package({.extra = 0xfffffff0})},
        {"an endless entry", a_package({.more = big(8, 4) + big(0xfffffffc, 4), .extra = 1})},
        {"entries that go too far", std::string(a_package()).replace(8, 4, big(4090, 4))},
        {"entries at the end of all numbers", std::string(a_package()).replace(8, 4, big(0xfffffff8, 4))},
        {"entries in the header", std::string(a_package()).replace(8, 4, big(0x10, 4))},
        {"no entries", std::string(a_package()).replace(12, 4, big(0, 4))},
    };
    for (const auto& [what, package] : others) {
        const bool good = !installed(package);
        if (!good) std::printf("  %s\n", what);
        CHECK(good);
    }
    const std::string sfo = installedGames + "BLUS00001/PARAM.SFO", program = installedGames + "BLUS00001/USRDIR/EBOOT.BIN";
    const std::vector<std::pair<const char*, std::string>> sfos = {
        {"another game", a_sfo("BLUS00002")}, {"no id", a_sfo("")},     {"only an update of a disc", a_sfo("BLUS00001", "GD")},
        {"damaged", "xPSF" + a_sfo("BLUS00001").substr(4)},           {"cut off", a_sfo("BLUS00001").substr(0, 70)},
        {"empty", ""},                        {"too long", a_sfo("BLUS00001") + std::string(100000, 'x')}};
    for (const auto& [what, content] : sfos) {
        ps3.put(sfo, content);
        const bool good = !installed(a_package());
        if (!good) std::printf("  %s\n", what);
        CHECK(good);
    }
    ps3.world.files.files.erase(sfo);
    CHECK(!installed(a_package()));
    ps3.install();
    ps3.world.files.files.erase(program);
    CHECK(!installed(a_package()));
}

TEST(programs_and_tools_are_never_listed) {
    Ps3 ps3;
    for (const std::string id : {"RMBR00001", "RMBR00002", "SVBR00001", "BLES80608", "BLES80616", "NPEA00374", "NPUB72381", "NPEA00013", "SLSA00064",
                                 "SSNE10000", "SSNE10001", "HTSS00003", "PSPM66820", "PSPC66820", "PGBA00001", "NPIA00005", "NPXS01337", "NPUP00030",
                                 "BLES89999", "PS2U10000", "RETROARCH", "PKGLAUNCH", "IRISMAN00", "NP00PKGI3"}) {
        ps3.install(id);
        ps3.put(p, a_package({.id = "UP0001-" + id + "_00-0000000000000000"}));
        const bool good = ps3.paths().empty();
        if (!good) std::printf("  %s\n", id.c_str());
        CHECK(good);
    }
    for (const std::string id : {"BLUS99990", "BLES99990", "BCES99990", "BLJM99990", "NPUB99990", "NPEA99990"}) {
        ps3.put(p, a_package({.id = "UP9999-" + id + "_00-0000000000000000"}));
        CHECK(ps3.lists(p));
    }
}

TEST(a_package_that_is_not_installed_only_when_the_server_has_it) {
    Ps3 ps3;
    ps3.put(p, a_package());
    ps3.put(a, a_disc());
    const std::vector<Installed> games = ps3.scan();
    CHECK(games.size() == 2);
    const auto listed = [&](const rb::ServerGames& server) { return std::ranges::contains(rows(games, server, {}), p); };
    CHECK(listed(server_with({on_server("ps3", "p.pkg", 50000)})));
    rb::Rom several = on_server("ps3", "Alpha", 50000);
    several.files[0].name = "other.pkg";
    several.files.push_back({2, "p.pkg", "update", "update", 50000, "", "", "", false});
    CHECK(listed(server_with({several})));
    CHECK(!listed(server_with({})));
    CHECK(!listed(server_with({on_server("ps3", "p.pkg", 50001)})) && !listed(server_with({on_server("ps3", "P.pkg", 50000)})));
    CHECK(!listed(server_with({on_server("psp", "p.pkg", 50000)})));
    several.files[1].missing = true;
    CHECK(!listed(server_with({several})));
    // Not all was looked at.
    rb::ServerGames some, unreadable = server_with({on_server("ps3", "p.pkg", 50000)});
    some.add({on_server("ps3", "p.pkg", 50000)});
    unreadable.unreadable();
    CHECK(!listed(some) && !listed(unreadable));
    // The others are listed all the same, and say what isn't known.
    CHECK(rows(games, some, {}) == Strings{a} && rb::plan_room(games, some, {}, {}, 0).rows.at(0).server == OnServer::Unknown);
    CHECK(rb::plan_room(games, server_with({}), {}, {}, 0).rows.at(0).server == OnServer::No);
    CHECK(rb::plan_room(games, server_with({on_server("ps3", "a.iso", 50000)}), {}, {}, 0).rows.at(0).server == OnServer::Yes);
    // An installed one needs no server.
    ps3.install();
    CHECK(std::ranges::contains(rows(ps3.scan(), {}, {}), p));
}

TEST(the_plan_knows_why_a_package_may_go) {
    Ps3 ps3;
    ps3.put(p, a_package());
    rb::RoomPlan plan = rb::plan_room(ps3.scan(), server_with({on_server("ps3", "p.pkg", 50000)}), {}, {}, 0);
    CHECK(plan.rows.size() == 1);
    if (plan.rows.size() == 1) {
        plan.tick(0, true);
        CHECK(plan.chosen() == 50000 && plan.deletions().at(0).served && plan.deletions()[0].key.id == gameId);
        CHECK(rb::plan_room(ps3.scan(), server_with({on_server("ps3", "p.pkg", 50000)}), {}, plan.deletions(), 0).rows.at(0).ticked);
    }
    ps3.install();
    plan = rb::plan_room(ps3.scan(), server_with({on_server("ps3", "p.pkg", 50000)}), {}, {}, 0);
    CHECK(plan.rows.size() == 1);
    if (plan.rows.size() == 1) {
        plan.tick(0, true);
        CHECK(!plan.deletions().at(0).served);
    }
    for (const OnServer server : {OnServer::No, OnServer::Unknown}) {
        rb::RoomPlan other;
        other.rows.push_back({{OnStick::Package, p, 50000, {gameId, "p"}, "p"}, server, false});
        other.tick(0, true);
        CHECK(other.deletions().size() == 1 && !other.deletions()[0].served);
    }
}

// ---- Downloads that aren't finished

TEST(what_a_download_needs_is_not_listed) {
    Ps3 ps3;
    for (const std::string& path : {a, ps3Isos + "b.iso", b}) ps3.put(path, a_disc());
    ps3.put(p, a_package());
    ps3.install();
    ps3.put(c);
    ps3.put(gameBoy + "d.gba");
    const std::vector<Installed> games = ps3.scan();
    CHECK(games.size() == 6);
    const auto without = [&](const Item& item) {
        Strings gone;
        const Strings left = rows(games, {}, {item});
        for (const Installed& one : games)
            if (!std::ranges::contains(left, one.path)) gone.push_back(one.path);
        std::ranges::sort(gone);
        return gone;
    };
    for (const State state : {State::Waiting, State::Downloading, State::Checking, State::Unpacking, State::Paused, State::NeedsAttention})
        CHECK(without(download("ps3", "a.iso", ps3Isos, state)) == Strings{a});
    CHECK(without(download("ps3", "a.iso", ps3Isos, State::Ready)).empty());
    CHECK(without(download("ps3", "A.ISO", ps3Isos)) == Strings{a});
    CHECK(without(download("another", "a.iso", ps3Isos)) == Strings{a} && without(download("another", "A.ISO", ps3Isos)) == Strings{a});
    // The same game in another form or place, by its name on the server or that of a file, or by its id.
    CHECK(without(download("ps3", "a.pkg", packages)) == Strings{a});
    Item folder = download("ps3", "one.pkg", packages);
    folder.rom.fsName = "A";
    CHECK(without(folder) == Strings{a});
    CHECK(without(download("ps3", "UP9999-BLUS00001_00-UPDATE.pkg", packages)) == Strings{p});
    CHECK(without(download("psp", "a.iso", pspIsos)).empty());
    // What is in a zip gets its name with another ending.
    Item zip = download("gba", "c.zip", "/dev_hdd0/ROMS/gba/");
    zip.rom.fsName = "something";
    zip.place.files[0].second.gameFolder = "/dev_hdd0/ps3gba/roms";
    CHECK(without(zip) == Strings{c});
    // Which game it is isn't known: then all of its console stays.
    Item unknown = download("ps3", "z.pkg", packages);
    unknown.rom.fsName.clear();
    CHECK(without(unknown) == (Strings{ps3Isos + "a.iso", ps3Isos + "b.iso", p}));
    unknown.state = State::Ready;
    CHECK(without(unknown).empty());
}

// ---- The look before deleting

TEST(path_tricks) {
    for (const std::string& path : {std::string("/dev_hdd0/PS3ISO/../game/a.iso"), std::string("/dev_hdd0/PS3ISO//a.iso"), std::string("//dev_hdd0/PS3ISO/a.iso"),
                                    std::string("/dev_hdd0/./PS3ISO/a.iso"), std::string("/dev_hdd0/ps3iso/a.iso"), std::string("/DEV_HDD0/PS3ISO/a.iso"),
                                    std::string("dev_hdd0/PS3ISO/a.iso"), std::string("/dev_hdd0/PS3ISO/"), std::string("/dev_hdd0/PS3ISO"),
                                    std::string("/dev_hdd0/PS3ISO/.."), std::string("/dev_hdd0/PS3ISO/..iso"), std::string("/dev_hdd0/PS3ISO/a.iso/"),
                                    std::string("/dev_hdd0/PS3ISO/a\0.iso", 22), std::string("/dev_hdd0/PS3ISO/a\t.iso"), std::string(), std::string("/"), std::string("a.iso")})
        for (const OnStick kind : {OnStick::Disc, OnStick::Eboot, OnStick::Package, OnStick::Retro}) CHECK(!rb::may_be_deleted(kind, path));
    CHECK(rb::may_be_deleted(OnStick::Disc, a) && rb::may_be_deleted(OnStick::Package, p) && rb::may_be_deleted(OnStick::Retro, c));
    CHECK(!rb::may_be_deleted(OnStick::Package, a) && !rb::may_be_deleted(OnStick::Retro, a) && !rb::may_be_deleted(OnStick::Eboot, a));
    // The same through the queue, with the real file there.
    for (const std::string& path : {std::string("/dev_hdd0/PSPISO/../PS3ISO/a.iso"), std::string("/dev_hdd0//PS3ISO/a.iso"), std::string("/dev_hdd0/PS3ISO/A.iso"),
                                    std::string("/dev_hdd0/PS3ISO/a.ISO")}) {
        Ps3 ps3;
        ps3.disc(a);
        ps3.ticked[0].path = path;
        const Drive before = ps3.drive();
        ps3.add({ps3.game(1, 45000)});
        CHECK(ps3->queue.deletions().empty() == !rb::may_be_deleted(OnStick::Disc, path));
        ps3->run();
        CHECK(ps3->reason("1") == noSpace && ps3.removed.empty() && ps3.drive() == before && ps3.saved().empty());
    }
}

TEST(the_drive_of_a_path) {
    CHECK(rb::drive_of("/dev_hdd0/PS3ISO/a.iso") == "/dev_hdd0" && rb::drive_of("/dev_hdd0") == rb::games_drive());
    CHECK(rb::drive_of("/dev_hdd0/ROMS/a:b.iso") == "/dev_hdd0" && rb::drive_of("/dev_usb000/x") == "/dev_usb000" && rb::drive_of("") == "");
}

TEST(replaced_file_stays) {
    const std::vector<std::tuple<const char*, std::string, std::function<void(Ps3&)>>> changes = {
        {"nothing", a, [](Ps3&) {}},
        {"a disc of another size", a, [](Ps3& ps3) { ps3.put(a, a_disc(50001)); }},
        {"a disc without its header", a, [](Ps3& ps3) { ps3.put(a, bytes(50000, 1)); }},
        {"nothing", c, [](Ps3&) {}},
        {"an emulator's game of another size", c, [](Ps3& ps3) { ps3.put(c, bytes(50001, 1)); }},
        {"nothing", p, [](Ps3&) {}},
        {"another size", p, [](Ps3& ps3) { ps3.put(p, a_package({.size = 50001})); }},
        {"another content id", p, [](Ps3& ps3) { ps3.put(p, a_package({.id = "UP9999-BLUS00001_00-MADEUPGAME000009"})); }},
        {"another game", p, [](Ps3& ps3) {
             ps3.install("BLUS00002");
             ps3.put(p, a_package({.id = otherId}));
         }},
        {"an update", p, [](Ps3& ps3) { ps3.put(p, a_package({.flags = 0x5e})); }},
        {"a damaged one", p, [](Ps3& ps3) { ps3.put(p, bytes(50000, 1)); }},
        {"a folder", p, [](Ps3& ps3) {
             ps3.world.files.files.erase(p);
             ps3.put(p + "/x.pkg", a_package());
         }},
        {"a link", p, [](Ps3& ps3) { ps3.world.files.links = {p}; }},
        {"gone", p, [](Ps3& ps3) { ps3.world.files.files.erase(p); }},
        {"no longer installed", p, [](Ps3& ps3) { ps3.world.files.files.erase(installedGames + "BLUS00001/PARAM.SFO"); }},
    };
    for (const auto& [what, ticked, change] : changes)
        for (const bool late : {false, true}) {
            Ps3 ps3;
            ps3.install();
            ps3.put(p, a_package());
            ps3.put(a, a_disc());
            ps3.put(c, bytes(50000, 1));
            ps3.tick(ticked);
            Drive before;
            const bool same = std::string(what) == "nothing";
            const Item game = ps3.game(1, 45000);
            // late: after the queue has looked at it and while it records that it goes.
            if (!late) change(ps3);
            before = ps3.drive();
            ps3.add({game});
            ps3.world.files.before = [&, done = !late](std::string_view call, const std::string& path) mutable {
                ps3.note(call, path);
                if (done || call != "write_atomic" || path != queueFile || ps3->queue.items().at(0).state != State::Downloading) return;
                const ShortMemory::Enough enough;
                std::vector<Deletion> now = ps3->queue.deletions();
                if (!now.empty()) return;  // only once it is started
                done = true;
                change(ps3);
                before = ps3.drive();
                std::erase_if(before, [](const auto& file) { return file.first.ends_with(".part"); });
            };
            ps3->run();
            for (int i = 0; i < 40; ++i) ps3->run();
            Drive now = ps3.drive();
            std::erase_if(now, [](const auto& file) { return file.first.ends_with(".part"); });
            const bool good = same ? ps3->all_ready() && ps3.removed == Strings{ticked}
                                   : ps3->reason("1") == noSpace && ps3.removed.empty() && now == before && ps3.saved().empty();
            if (!good) std::printf("  %s, late %d\n", what, late);
            CHECK(good);
        }
}

TEST(a_package_from_the_server_goes_without_being_installed) {
    for (const bool served : {true, false}) {
        Ps3 ps3;
        ps3.put(p, a_package());
        ps3.tick(p, served);
        ps3.add({ps3.game(1, 45000)});
        ps3->run();
        CHECK(ps3->all_ready() == served && ps3.world.has(p) != served);
    }
}

TEST(after_a_restart_only_an_installed_package_goes) {
    // What the server had when the player ticked it can be gone from there by now.
    for (const bool installed : {false, true}) {
        Ps3 ps3;
        ps3.put(p, a_package());
        if (installed) ps3.install();
        ps3.tick(p, !installed);
        const Item item = ps3.game(1, 45000);
        const Drive before = ps3.drive();
        ps3.add({item});
        ps3->queue.pause("1");
        ps3->run();
        CHECK(ps3.saved().size() == 1);
        ps3.world.start();
        CHECK(ps3->queue.deletions().size() == 1);
        ps3->queue.resume("1");
        ps3->run();
        CHECK(ps3.saved().empty() && ps3->queue.deletions().empty());
        if (installed) CHECK(ps3->all_ready() && ps3.drive() == ps3.after(before, {p}, {item}));
        else CHECK(ps3->reason("1") == noSpace && ps3.removed.empty() && ps3.drive() == before);
    }
}

TEST(an_unreadable_file_stays_and_is_looked_at_again) {
    Ps3 ps3;
    ps3.install();
    ps3.put(p, a_package());
    ps3.tick(p);
    ps3.world.files.before = [&](std::string_view call, const std::string& path) {
        ps3.note(call, path);
        if (call == "read" && path == p) ps3.world.files.failAt = ps3.world.files.calls + 1;
    };
    const Drive before = ps3.drive();
    ps3.add({ps3.game(1, 45000)});
    ps3->run();
    CHECK(ps3->reason("1") == noSpace && ps3.drive() == before && ps3.saved().size() == 1);
    ps3.watch();
    ps3->queue.resume("1");
    ps3->run();
    CHECK(ps3->all_ready() && ps3.removed == Strings{p});
}

// ---- The queue

TEST(one_at_a_time_in_their_order_and_only_when_it_is_needed) {
    Ps3 ps3;
    ps3.disc(b, 40000);
    ps3.disc(a, 60000);
    ps3.put(psxIsos + "bystander.iso", a_disc(90000));
    const Item first = ps3.game(1, 45000), second = ps3.game(2, 45000);
    const Drive before = ps3.drive();
    ps3.world.http.onFetch = [&] {
        const size_t asked = ps3.world.http.fetches.size();
        CHECK(ps3.world.has(b) == (asked < 2) && ps3.world.has(a) == (asked < 4));
    };
    ps3.add({first, second});
    ps3->run();
    CHECK(ps3->all_ready() && ps3.removed == (Strings{b, a}) && ps3.drive() == ps3.after(before, {b, a}, {first, second}) && ps3.saved().empty());
}

TEST(nothing_goes_while_there_is_space) {
    Ps3 ps3(200000);
    ps3.disc(a);
    const Item item = ps3.game(1, 45000);
    const Drive before = ps3.drive();
    ps3.add({item});
    ps3->run();
    CHECK(ps3->all_ready() && ps3.removed.empty() && ps3.drive() == ps3.after(before, {}, {item}) && ps3.saved().empty());
}

TEST(when_all_together_are_not_enough_nothing_goes) {
    Ps3 ps3;
    ps3.disc(a, 50000);
    ps3.disc(b, 50000);
    const Drive before = ps3.drive();
    ps3.add({ps3.game(1, 115000)});
    ps3->run();
    CHECK(ps3->reason("1") == noSpace && ps3.removed.empty() && ps3.drive() == before && ps3.saved().size() == 2);
}

TEST(nothing_goes_when_the_server_does_not_send) {
    for (const FetchEnd end : {FetchEnd::Missing, FetchEnd::Changed}) {
        Ps3 ps3;
        ps3.disc(a);
        const Item item = ps3.game(1, 45000);
        ps3.world.http.refuses[address(item)] = end;
        const Drive before = ps3.drive();
        ps3.add({item});
        ps3->run();
        CHECK(ps3->state("1") == State::NeedsAttention && ps3.removed.empty() && ps3.drive() == before);
    }
}

TEST(a_file_that_another_download_wants_stays) {
    Ps3 ps3;
    ps3.disc(a);
    Item mine = ps3.game(1, 45000), other = game(ps3.world.http, 2, {{"a.iso", a_disc(80000)}}, ps3Isos);
    other.rom.platformSlug = "ps3";
    other.rom.fsName = "a.iso";
    other.replace = true;
    const Drive before = ps3.drive();
    ps3.add({mine, other});
    ps3->run();
    CHECK(ps3->reason("1") == noSpace && ps3->reason("2") == noSpace && ps3.removed.empty() && ps3.drive() == before);
}

TEST(power_loss_while_deleting) {
    int calls = 0;
    const auto run = [&](int losePowerAt, bool done) {
        Ps3 ps3;
        ps3.install();
        ps3.put(p, a_package());
        ps3.tick(p);
        ps3.disc(a);
        ps3.disc(b);
        const std::vector<Deletion> all = ps3.ticked;
        const Item game = ps3.game(1, 95000);
        const Drive before = ps3.drive();
        const int first = ps3.world.files.calls;
        ps3.add({game});
        ps3.world.http.chunk = 20000;
        if (losePowerAt > 0) ps3.world.files.losePowerAt = first + losePowerAt;
        ps3.world.files.lastCallDone = done;
        ps3->run();
        if (losePowerAt == 0) calls = ps3.world.files.calls - first;
        ps3.world.files.restart();
        // Without the server nothing more goes.
        const auto left = [&] { return std::vector{ps3.world.has(p), ps3.world.has(a), ps3.world.has(b)}; };
        const std::vector<bool> there = left();
        ps3.world.start();
        ps3->account = {};
        ++ps3.world.clock;
        ps3->run();
        CHECK(left() == there && std::ranges::none_of(ps3.saved(), &Deletion::started));
        ps3->account = Console::signed_in();
        if (ps3->queue.items().empty()) {
            ps3.ticked = all;
            ps3.add({game});
        }
        for (int i = 0; i < 20; ++i) {
            ++ps3.world.clock;
            ps3->run();
        }
        CHECK(ps3->all_ready() && ps3.saved().empty() && ps3.drive() == ps3.after(before, {p, a}, {game}));
    };
    run(0, false);
    CHECK(calls > 60);
    for (const bool done : {false, true})
        for (int at = 1; at <= calls && !check::failed; ++at) {
            run(at, done);
            if (check::failed) std::printf("  call %d of %d, done %d\n", at, calls, done);
        }
}

TEST(any_failed_call_deletes_nothing_else) {
    int calls = 1;
    for (int at = 0; at <= calls && !check::failed; ++at) {
        Ps3 ps3;
        ps3.install();
        ps3.put(p, a_package());
        ps3.tick(p);
        ps3.disc(a);
        const Item game = ps3.game(1, 45000);
        const Drive before = ps3.drive();
        const int first = ps3.world.files.calls;
        ps3.world.http.chunk = 20000;
        ps3.add({game});
        if (at > 0) ps3.world.files.failAt = first + at;
        ps3->run();
        if (at == 0) calls = ps3.world.files.calls - first;
        for (int i = 0; i < 5; ++i) {
            ps3->queue.resume("1");
            ++ps3.world.clock;
            ps3->run();
        }
        const bool one = ps3.drive() == ps3.after(before, {p}, {game}), two = ps3.drive() == ps3.after(before, {a}, {game});
        CHECK(ps3->all_ready() && (one || two));
        if (check::failed) std::printf("  call %d of %d\n", at, calls);
    }
}

TEST(short_memory_while_a_file_goes) {
    int at = 0;
    for (bool thrown = true; thrown && !check::failed; ++at) {
        Ps3 ps3;
        ps3.install();
        ps3.put(p, a_package());
        ps3.tick(p);
        ps3.disc(a);
        ps3.world.http.chunk = 20000;
        const Item game = ps3.game(1, 45000);
        const Drive before = ps3.drive();
        ps3.add({game});
        int calls = 0;
        thrown = false;
        ps3.world.files.before = [&](std::string_view call, const std::string&) {
            if (calls++ != at || call == "drop") return;
            thrown = true;
            throw std::bad_alloc();
        };
        ps3->run();
        ps3.watch();
        for (int i = 0; i < 10; ++i) ps3->run();
        thrown = thrown || calls > at;
        CHECK(ps3->all_ready() && ps3.drive() == ps3.after(before, {p}, {game}) && ps3.saved().empty());
    }
    CHECK(at > 60);
}

TEST(short_memory_and_a_stop_during_the_scan) {
    Ps3 ps3;
    ps3.install();
    ps3.put(p, a_package());
    ps3.put(a, a_disc());
    const std::atomic<bool> never = false;
    bool done = false;
    for (int good = 0; !done && good < 10000; ++good) {
        std::vector<Installed> found;
        try {
            const ShortMemory memory(good);
            done = rb::scan_removable(ps3.world.files, {}, never, found);
        } catch (const std::bad_alloc&) {
        }
        CHECK(!done || found.size() == 2);
    }
    CHECK(done);
    const int first = ps3.world.files.calls;
    CHECK(ps3.paths().size() == 2);
    const int calls = ps3.world.files.calls - first;
    int whole = 0;
    for (int at = 1; at <= calls; ++at) {
        std::atomic<bool> stop = false;
        std::vector<Installed> found;
        ps3.world.files.before = [&, count = 0](std::string_view, const std::string&) mutable { stop = ++count == at || stop; };
        whole += rb::scan_removable(ps3.world.files, {}, stop, found);
        ps3.world.files.before = {};
        ps3.world.files.failAt = ps3.world.files.calls + at;
        CHECK(!rb::scan_removable(ps3.world.files, {}, never, found) && found.size() <= 2);
        ps3.world.files.failAt = 0;
    }
    CHECK(whole == 0);
}

// ---- queue.tsv

namespace {

// Two unfinished items, the first one at the top.
rb::Entries two(Ps3& ps3) {
    rb::Entries entries;
    for (const int id : {1, 2}) {
        rb::Entry& entry = *entries.emplace_back(std::make_unique<rb::Entry>());
        entry.item = ps3.game(id, 300);
        entry.item.origin = server;
        entry.item.rom.fsName = "Name " + entry.item.id;
        entry.item.place.files[0].first.discId = "ABCD1234" + entry.item.id;
        entry.parts.resize(1);
        entry.top = id == 1;
    }
    return entries;
}
std::string without(std::string text, const std::string& record) {
    for (size_t at; (at = text.find("\n" + record + "\t")) != text.npos;) text.erase(at, text.find('\n', at + 1) + 1 - at);
    return text;
}

}  // namespace

TEST(old_queue_file_still_reads) {
    Ps3 ps3(1000000);
    rb::Entries entries = two(ps3), read;
    const std::string now = rb::to_text(entries, false), old = without(now, "game");
    std::vector<Deletion> deletions;
    bool paused = true;
    CHECK(now.find("\ngame\t1\tName 1\t") != now.npos && old.find("game\t") == old.npos);
    CHECK(rb::from_text(old, read, paused, &deletions) == rb::Loaded::All && read.size() == 2 && deletions.empty() && !paused && read[0]->top);
    CHECK(rb::to_text(read, false) == old);
    CHECK(rb::from_text(now, read, paused) == rb::Loaded::All && rb::to_text(read, false) == now);
    CHECK(read.at(1)->item.rom.fsName == "Name 2" && read[1]->item.place.files[0].first.discId == "ABCD12342");
    // An unfinished download goes on where it was.
    const Item item = ps3.game(1, 1000);
    entries.clear();
    rb::Entry& half = *entries.emplace_back(std::make_unique<rb::Entry>());
    half.item = item;
    half.item.origin = server;
    rb::Sha1 sha1;
    sha1.add(bytes(400, 1).data(), 400);
    half.parts.push_back({.position = 400, .hash = sha1.save(), .validator = "\"v1\""});
    ps3.put(roms + "game1.sfc.part", bytes(400, 1));
    ps3.put(queueFile, without(rb::to_text(entries, false), "game"));
    ps3.world.start();
    ps3->run();
    CHECK(ps3->all_ready() && ps3.world.complete(item) && ps3.world.http.fetches.at(0).offset == 400);
}

TEST(a_ticked_file_in_the_queue_file) {
    const std::vector<Deletion> all = {{OnStick::Package, p, 50000, false, {gameId, "p"}, "A\ttab", false, true},
                                       {OnStick::Package, packages + "q.pkg", 7, true, {otherId, "q"}, "", false, false},
                                       {OnStick::Disc, a, 6, true, {"", "a"}, "a", true, false},
                                       {OnStick::Retro, c, 5, false, {"", "c"}, "c", false, false}};
    const std::string text = rb::to_text({}, false, all);
    rb::Entries read;
    std::vector<Deletion> found;
    bool paused = true;
    // That the server had the first one isn't kept.
    std::vector<Deletion> kept = all;
    kept[0].served = false;
    CHECK(rb::from_text(text, read, paused, &found) == rb::Loaded::All && found == kept);
    for (size_t at = text.find("delete"); at < text.size() - 4; ++at) {
        std::string damaged = text;
        damaged[at] ^= 1;
        (void)rb::from_text(damaged, read, paused, &found);
        // Only what was ticked, and less at most.
        size_t next = 0;
        for (const Deletion& one : found) {
            while (next < all.size() && all[next].path != one.path) ++next;
            CHECK(next < all.size());
            if (next == all.size()) break;
            Deletion wanted = kept[next++];
            wanted.revoked = wanted.revoked || one.revoked;  // when what is damaged could have been a download
            CHECK(one == wanted);
        }
        CHECK(found.size() < all.size() || text[at] == '\n');
    }
    // A path where nothing may go isn't taken from the file.
    for (const Deletion& bad : {Deletion{OnStick::Disc, "/dev_hdd0/game/a.iso", 5}, Deletion{OnStick::Eboot, a, 5}, Deletion{OnStick::Package, a, 5}})
        CHECK(rb::from_text(rb::to_text({}, false, {bad}), read, paused, &found) == rb::Loaded::SomeLost && found.empty());
    // For a while there was a field that said it.
    std::string line = "delete\tpackage\t" + p + '\t' + gameId + "\tp\tp\t50000\tticked\t1";
    uint64_t number = 14695981039346656037ull;
    for (const char c : line) number = (number ^ static_cast<uint8_t>(c)) * 1099511628211ull;
    std::string old = rb::to_text({}, false);
    old.insert(old.size() - 4, '\n' + line + '\t' + std::to_string(number) + '\n');
    (void)rb::from_text(old, read, paused, &found);
    CHECK(std::ranges::none_of(found, &Deletion::served));
}

TEST(a_damaged_top_costs_nothing_else) {
    Ps3 ps3;
    const rb::Entries entries = two(ps3);
    const std::string text = rb::to_text(entries, false);
    const size_t top = text.find("top\t"), end = text.find('\n', top);
    rb::Entries read;
    bool paused = true;
    for (size_t at = top; at < end; ++at) {
        std::string damaged = text;
        damaged[at] ^= 1;
        CHECK(rb::from_text(damaged, read, paused) == rb::Loaded::SomeLost && read.size() == 2 && !read[0]->top);
        CHECK(read.at(0)->item.rom.fsName == "Name 1" && read[0]->item.place.files[0].first.discId == "ABCD12341" && read.at(1)->item.rom.fsName == "Name 2");
    }
}

TEST(a_download_whose_names_are_lost_keeps_its_console) {
    for (const bool damaged : {true, false}) {
        Ps3 ps3(1000000);
        ps3.put(roms + "ticked.sfc", bytes(50000, 9));
        ps3.tick(roms + "ticked.sfc");
        ps3.disc(a);
        // The first is unfinished and paused, the second needs the space.
        const Item lost = ps3.game(1, 300), item = ps3.game(2, 45000);
        ps3.add({lost, item});
        ps3->queue.pause("1");
        ps3->account = {};
        ps3->run();
        std::string text = ps3.world.content(queueFile);
        const size_t at = text.find("\ngame\t1\t");
        CHECK(at != text.npos && ps3.saved().size() == 2);
        if (at == text.npos) continue;
        if (damaged) text[at + 9] ^= 1;
        else text.erase(at, text.find('\n', at + 1) - at);
        ps3.put(queueFile, text);
        ps3.world.files.space = rb::spareBytes + 10000;
        const Drive before = ps3.drive();
        ps3.world.start();
        // It isn't offered.
        CHECK(ps3->queue.items().size() == 2 && rows(ps3.scan(), {}, ps3->queue.items()) == Strings{a});
        ps3->run();
        CHECK(ps3->state("2") == State::Ready && ps3.removed == Strings{a} && ps3.drive() == ps3.after(before, {a}, {item}));
        // It is still so after a restart, until that download is finished or gone.
        ps3.world.files.space = rb::spareBytes + 10000;
        ps3.world.start();
        CHECK(rows(ps3.scan(), {}, ps3->queue.items()).empty());
        ps3->queue.remove("1");
        ps3->run();
        CHECK(std::ranges::contains(rows(ps3.scan(), {}, ps3->queue.items()), roms + "ticked.sfc"));
    }
}

TEST(a_lost_download_takes_the_ticks_with_it) {
    // Which files it needs isn't known any more.
    Ps3 ps3;
    const std::vector<Deletion> all = {{OnStick::Disc, a, 6, false, {"", "a"}, "a"}, {OnStick::Disc, b, 6, true, {"", "b"}, "b"}};
    const std::string text = rb::to_text(two(ps3), false, all);
    rb::Entries read;
    std::vector<Deletion> found;
    bool paused = true;
    std::string damaged = text;
    damaged[text.find("item\t2") + 9] ^= 1;
    CHECK(rb::from_text(damaged, read, paused, &found) == rb::Loaded::SomeLost && read.size() == 1 && found.size() == 1);
    CHECK(!found.empty() && found[0].path == b && found[0].started && found[0].revoked);
    damaged = text;
    damaged[text.find("item\t2")] ^= 1;
    CHECK(rb::from_text(damaged, read, paused, &found) == rb::Loaded::SomeLost && read.size() == 1 && found.size() == 1);
    // A lost place at the top or name doesn't.
    for (const std::string record : {"\ntop\t", "\ngame\t"}) {
        damaged = text;
        damaged[text.find(record) + record.size()] ^= 1;
        CHECK(rb::from_text(damaged, read, paused, &found) == rb::Loaded::SomeLost && read.size() == 2 && found == all);
    }
}

TEST_MAIN
