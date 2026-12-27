// What of a game may be deleted: only what is certainly it.
#include "../../core/source/delete_game.hpp"
#include "../check.hpp"
#include "../memory_files.hpp"
#include "games.hpp"
#include "rb/console.hpp"

#include <memory>

using rb::Item;
using rb::PlacedFile;
using rb::Removal;
using rb::Rom;
using rb::RomFile;
using rb::State;
using rb::Stays;
using Strings = std::vector<std::string>;

namespace {

const std::string home = "https://romm.example:443", iso = "ms0:/ISO/", eboots = "ms0:/PSP/GAME/", snes = "ms0:/ROMs/snes/";

RomFile a_file(int id, const std::string& name, uint64_t size, const std::string& discId = "", const std::string& category = "game") {
    return {.id = id, .name = name, .folder = "", .category = category, .size = size, .updatedAt = "", .sha1 = "", .md5 = "", .missing = false, .discId = discId};
}
Rom a_rom(const std::string& slug, const std::string& name, std::vector<RomFile> files) {
    const std::string own = files.size() == 1 ? files[0].name : name;
    return {.id = 7, .name = name, .platformSlug = slug, .cover = "", .files = std::move(files), .fsName = own};
}

struct Drive {
    MemoryFiles files;
    std::vector<PlacedFile> placed;
    std::vector<Item> downloads;
    std::vector<rb::Deletion> ticked;
    bool whole = true;

    void put(const std::string& path, const std::string& content = "x") { files.files[path] = {content, content.size(), true}; }
    // Scanned as it is now, or as it was before `after`.
    Removal look(const Rom& rom, const std::function<void()>& after = {}) {
        rb::Stick stick(files);
        const std::atomic<bool> never = false;
        CHECK(stick.scan({}, never));
        if (after) after();
        const auto known = [this](const PlacedFile& one) { return std::ranges::contains(placed, one); };
        const rb::Folders folders;
        const auto before = files.files.size();
        const Removal found = rb::plan_removal(files, rom, home, {folders, &stick, whole, known, downloads, ticked});
        CHECK(files.files.size() == before && (found.stays == Stays::No) != found.game.parts.empty());
        return found;
    }
    // The parts by their paths, or why it stays.
    std::string goes(const Rom& rom) {
        const Removal found = look(rom);
        std::string text;
        for (const rb::Deletion& part : found.game.parts) text += (text.empty() ? "" : " ") + part.path;
        return found.stays == Stays::No ? text : "stays: " + rb::stays_note(found.stays) + (found.path.empty() ? "" : ": " + found.path.substr(found.path.rfind('/') + 1));
    }
};

const std::string otherSize = "stays: doesn't match RomM's: ";

}  // namespace

TEST(a_disc_by_its_name_or_its_id) {
    Drive drive;
    drive.put(iso + "Alpha.iso", an_iso("ABCD-12345", 50000));
    drive.put(iso + "Beta.iso", an_iso("ABCD-12346", 50000));
    CHECK(drive.goes(a_rom("psp", "Alpha", {a_file(1, "Alpha.iso", 50000)})) == iso + "Alpha.iso");
    CHECK(drive.goes(a_rom("psp", "Alpha", {a_file(1, "ALPHA.ISO", 50000, "ABCD12345")})) == iso + "Alpha.iso");
    // Another size, another id under the same name, another format, and the name of another game.
    CHECK(drive.goes(a_rom("psp", "Alpha", {a_file(1, "Alpha.iso", 50001)})) == otherSize + "Alpha.iso");
    CHECK(drive.goes(a_rom("psp", "Alpha", {a_file(1, "Alpha.iso", 50000, "ABCD99999")})) == otherSize + "Alpha.iso");
    CHECK(drive.goes(a_rom("psp", "Alpha", {a_file(1, "Alpha.cso", 50000)})) == otherSize + "Alpha.iso");
    CHECK(drive.goes(a_rom("psp", "Alph", {a_file(1, "Alph.iso", 50000)})) == "stays: not here any more");
    CHECK(drive.goes(a_rom("psx", "Alpha", {a_file(1, "Alpha.pbp", 50000)})) == "stays: not here any more");
    const Removal found = drive.look(a_rom("psp", "Alpha", {a_file(1, "Alpha.iso", 50000)}));
    CHECK(found.bytes == 50000 && found.game.rom == 7 && found.game.origin == home && found.game.parts[0].key.id == "ABCD12345");
}

// A changed game often keeps its disc id and its size.
TEST(a_copy_with_another_name) {
    const std::string mine = iso + "Alpha translated by me.iso", romms = iso + "Alpha [ABCD-12345].iso", stays = "stays: a file with another name: Alpha translated by me.iso";
    const Rom rom = a_rom("psp", "Alpha", {a_file(1, "Alpha [ABCD-12345].iso", 50000)});
    Drive drive;
    drive.put(mine, an_iso("ABCD-12345", 50000));
    CHECK(drive.goes(rom) == stays);
    drive.put(romms, an_iso("ABCD-12345", 50000));
    CHECK(drive.goes(rom) == stays);
    // This app has put it there: only for this game, with this size.
    drive.placed = {{7, home, mine, 50000}};
    CHECK(drive.goes(rom) == romms + " " + mine);
    for (const PlacedFile& other : {PlacedFile{8, home, mine, 50000}, PlacedFile{7, home, mine, 50001}, PlacedFile{7, home, romms, 50000}}) {
        drive.placed = {other};
        CHECK(drive.goes(rom) == stays);
    }
    drive.files.files.erase(mine);
    CHECK(drive.goes(rom) == romms);
}

TEST(an_eboot_in_a_folder_with_another_name) {
    const std::string content = an_eboot("ME", "SLUS00001");
    const Rom rom = a_rom("psx", "Old", {a_file(1, "Old game.pbp", content.size(), "SLUS00001")});
    const auto goes = [&](const std::string& folder, std::vector<PlacedFile> placed = {}) {
        Drive drive;
        drive.put(eboots + folder + "/EBOOT.PBP", content);
        drive.placed = std::move(placed);
        return drive.goes(rom);
    };
    // The id, also in another folder of games, and the name of its file.
    for (const char* folder : {"SLUS00001", "CAT_PSX/SLUS00001", "Old game"}) CHECK(goes(folder) == eboots + folder);
    CHECK(goes("Mine") == "stays: a file with another name: Mine");
    CHECK(goes("Mine", {{7, home, eboots + "Mine/EBOOT.PBP", content.size()}}) == eboots + "Mine");
}

TEST(every_copy_has_to_be_certain) {
    Drive drive;
    const Rom rom = a_rom("psp", "Alpha", {a_file(1, "Alpha.iso", 50000)});
    drive.put(iso + "Alpha.iso", an_iso("ABCD-12345", 50000));
    drive.put(iso + "Cat/alpha.iso", an_iso("ABCD-12345", 50000));
    CHECK(drive.goes(rom) == iso + "Alpha.iso " + iso + "Cat/alpha.iso");
    drive.put(iso + "Cat/alpha.cso", "packed by the player");
    CHECK(drive.goes(rom) == otherSize + "alpha.cso");
}

TEST(a_set_of_discs) {
    Drive drive;
    const Rom rom = a_rom("psp", "Set", {a_file(1, "Set (Disc 1).iso", 50000), a_file(2, "Set (Disc 2).iso", 60000), a_file(3, "Set DLC.iso", 40000, "", "dlc")});
    drive.put(iso + "Set (Disc 1).iso", an_iso("", 50000));
    drive.put(iso + "Set (Disc 2).iso", an_iso("", 60000));
    drive.put(iso + "Set DLC.iso", an_iso("", 40000));
    drive.put(iso + "Set (Disc 3).iso", an_iso("", 60000));
    CHECK(drive.goes(rom) == iso + "Set (Disc 2).iso " + iso + "Set (Disc 1).iso");
    drive.files.files.erase(iso + "Set (Disc 1).iso");
    CHECK(drive.goes(rom) == iso + "Set (Disc 2).iso");
    drive.put(iso + "Set (Disc 1).iso", an_iso("", 50001));
    CHECK(drive.goes(rom) == otherSize + "Set (Disc 1).iso");
}

TEST(an_eboot_and_its_folder) {
    const std::string content = an_eboot("ME", "SLUS00001"), folder = eboots + "SLUS00001";
    const Rom rom = a_rom("psx", "Old", {a_file(1, "Old.pbp", content.size(), "SLUS00001")});
    Drive drive;
    drive.put(folder + "/EBOOT.PBP", content);
    drive.put(folder + "/KEYS.BIN", "keys");
    CHECK(drive.goes(rom) == folder && drive.look(rom).bytes == content.size() + 4);
    CHECK(drive.goes(a_rom("psx", "Old", {a_file(1, "Old.pbp", content.size() + 4, "SLUS00001")})) == otherSize + "SLUS00001");
    for (const char* name : {"/PBOOT.PBP", "/DATA.PSP", "/save/a.bin"}) {
        Drive other = drive;
        other.put(folder + name, "foreign");
        CHECK(other.goes(rom) == "stays: other files in its folder: SLUS00001");
    }
    // An update or DLC of a disc has a folder by its id. It isn't the game.
    const Rom disc = a_rom("psp", "Alpha", {a_file(1, "Alpha.iso", 50000, "ULUS00001")});
    drive.put(iso + "Alpha.iso", an_iso("ULUS-00001", 50000));
    drive.put(eboots + "ULUS00001/PBOOT.PBP", "update");
    drive.put(eboots + "ULUS00001/DLC.EDAT", "more");
    CHECK(drive.goes(disc) == iso + "Alpha.iso");
}

TEST(a_rom_and_what_is_beside_it) {
    Drive drive;
    const Rom rom = a_rom("snes", "Retro", {a_file(1, "Retro.sfc", 1000)});
    drive.put(snes + "Retro.sfc", std::string(1000, 'r'));
    for (const char* name : {"Retro.srm", "Retro.sav", "Retro.state", "Retro.state1", "Retro.state.auto", "Retro.sfc.srm", "Retro.png", "Retro.cht", "Retro.rtc",
                             "Retro 2.sfc", "Retr.sfc", "Retro.sfc.bak"})
        drive.put(snes + name, std::string(1000, 's'));
    drive.put("ms0:/ROMs/gba/Retro.gba", std::string(1000, 'g'));
    CHECK(drive.goes(rom) == snes + "Retro.sfc");
    CHECK(drive.goes(a_rom("snes", "Retro", {a_file(1, "Retro.sfc", 999)})) == otherSize + "Retro.sfc");
    // The same name with another ending counts as this game in the list, but it can be another version.
    drive.put(snes + "Retro.smc", std::string(1000, 'm'));
    CHECK(drive.goes(rom) == otherSize + "Retro.smc");
}

TEST(a_game_out_of_a_zip) {
    Drive drive;
    const Rom rom = a_rom("snes", "Retro", {a_file(1, "Retro.zip", 600)});
    drive.put(snes + "Retro.sfc", std::string(1000, 'r'));
    drive.put(snes + "Retro.srm", "save");
    CHECK(drive.goes(rom) == otherSize + "Retro.sfc");
    drive.placed = {{7, home, snes + "Retro.sfc", 1000}};
    CHECK(drive.goes(rom) == snes + "Retro.sfc");
    // RomM can give its number to another game.
    CHECK(drive.goes(a_rom("snes", "Other", {a_file(1, "Other.zip", 600)})) == "stays: not here any more");
    for (const PlacedFile& other : {PlacedFile{8, home, snes + "Retro.sfc", 1000}, PlacedFile{7, "https://other.example:443", snes + "Retro.sfc", 1000}}) {
        drive.placed = {other};
        CHECK(drive.goes(rom) == otherSize + "Retro.sfc");
    }
}

TEST(only_its_zip) {
    Drive drive;
    const Rom rom = a_rom("snes", "Retro", {a_file(1, "Retro.zip", 600)});
    drive.put(snes + "Retro.zip", std::string(600, 'z'));
    drive.put(snes + "Retro.srm", "save");
    CHECK(drive.goes(rom) == snes + "Retro.zip");
    drive.put(snes + "Retro.zip", std::string(599, 'z'));
    CHECK(drive.goes(rom) == otherSize + "Retro.zip");
    drive.put(snes + "Retro.zip", "");
    CHECK(drive.goes(rom) == "stays: not here any more");
    drive.put(snes + "Retro.zip/a file", "in a folder");
    drive.files.files.erase(snes + "Retro.zip");
    CHECK(drive.goes(rom) == "stays: not here any more");
}

TEST(what_the_queue_needs) {
    Drive drive;
    drive.put(iso + "Alpha.iso", an_iso("ABCD-12345", 50000));
    drive.put(snes + "Retro.sfc", std::string(1000, 'r'));
    const Rom alpha = a_rom("psp", "Alpha", {a_file(1, "Alpha.iso", 50000)}), retro = a_rom("snes", "Retro", {a_file(1, "Retro.sfc", 1000)});
    Item item;
    item.id = "9";
    item.origin = home;
    item.rom = a_rom("psp", "New", {a_file(1, "New [ABCD-12345].iso", 1)});
    item.rom.id = 9;
    item.place = rb::place(item.rom, {});
    for (const State state : {State::Waiting, State::Paused, State::NeedsAttention}) {
        item.state = state;
        drive.downloads = {item};
        CHECK(drive.goes(alpha) == "stays: in your downloads: Alpha.iso" && drive.goes(retro) == snes + "Retro.sfc");
    }
    // One whose names are lost can be any PSP game.
    item.rom.fsName.clear();
    item.place.files.clear();
    drive.downloads = {item};
    CHECK(drive.goes(alpha) == "stays: in your downloads: Alpha.iso");
    // The same number on this server, or on another one.
    item.rom = a_rom("gba", "Whatever", {});
    drive.downloads = {item};
    CHECK(drive.goes(retro) == "stays: in your downloads: Retro.sfc");
    drive.downloads[0].origin = "https://other.example:443";
    CHECK(drive.goes(retro) == snes + "Retro.sfc");
    drive.downloads[0].origin = home;
    drive.downloads[0].state = State::Ready;
    CHECK(drive.goes(retro) == snes + "Retro.sfc");
    drive.ticked = drive.look(alpha).game.parts;
    CHECK(drive.goes(alpha) == "stays: ticked to make room: Alpha.iso" && drive.goes(retro) == snes + "Retro.sfc");
}

TEST(a_stick_that_changed_or_cannot_be_read) {
    Drive drive;
    const Rom alpha = a_rom("psp", "Alpha", {a_file(1, "Alpha.iso", 50000)}), retro = a_rom("snes", "Retro", {a_file(1, "Retro.sfc", 1000)});
    drive.put(iso + "Alpha.iso", an_iso("ABCD-12345", 50000));
    drive.put(snes + "Retro.sfc", std::string(1000, 'r'));
    CHECK(drive.look(alpha, [&] { drive.put(iso + "Alpha.iso", an_iso("ABCD-12346", 50000)); }).stays == Stays::Changed);
    CHECK(drive.look(alpha, [&] { drive.files.files.erase(iso + "Alpha.iso"); }).stays == Stays::NotHere);
    drive.put(iso + "Alpha.iso", an_iso("ABCD-12345", 50000));
    CHECK(drive.look(alpha, [&] { drive.files.losePowerAt = drive.files.calls + 1; }).stays == Stays::Unread);
    drive.files.restart();
    CHECK(drive.look(retro, [&] { drive.files.losePowerAt = drive.files.calls + 1; }).stays == Stays::Unread);
    drive.files.restart();
    drive.whole = false;
    CHECK(drive.look(alpha).stays == Stays::Unread && drive.goes(retro) == snes + "Retro.sfc");
}

TEST(where_the_player_put_the_folder) {
    Drive drive;
    Rom rom = a_rom("snes", "Retro", {a_file(1, "Retro.sfc", 1000)});
    const auto goes = [&](const std::string& folder) {
        drive.files.files.clear();
        drive.put(folder + "/Retro.sfc", std::string(1000, 'r'));
        rb::Folders folders;
        folders.retro["snes"] = folder;
        return rb::plan_removal(drive.files, rom, home, {folders, nullptr, false, [](const PlacedFile&) { return false; }, {}, {}}).stays;
    };
    CHECK(goes("ms0:/PSP/GAME/RETROARCH/roms") == Stays::No && goes("ms0:/snes") == Stays::No);
    CHECK(goes("ms0:/PSP/SAVEDATA") == Stays::OtherFolder && goes("ms0:/PSP/GAME/ROMMBRIDGE/roms") == Stays::OtherFolder);
}

TEST(each_reason_has_a_text) {
    for (int i = 1; i <= static_cast<int>(Stays::Failed); ++i) {
        const auto why = static_cast<Stays>(i);
        CHECK(!rb::stays_note(why).empty() && rb::stays_text(why, "ms0:/ISO/Alpha.iso", "ms0:").ends_with('.'));
        CHECK(rb::stays_text(why, "ms0:/ISO/Alpha.iso", "ms0:").find("ISO") == std::string::npos);
        CHECK(rb::stays_text(why, "Alpha.iso", "ef0:").find("memory stick") == std::string::npos);
    }
}

TEST_MAIN
