#include "../core/source/same_ids.hpp"
#include "check.hpp"
#include "memory_files.hpp"
#include "ps3_games.hpp"
#include "roms.hpp"

#include <string>
#include <vector>

using rb::OtherName;
using rb::Rom;
using rb::SameIds;
using Found = std::optional<OtherName>;

namespace {

const std::string isos = "/dev_hdd0/PS3ISO/", installed = "/dev_hdd0/game/BLUS00001";

void put(MemoryFiles& files, const std::string& path, std::string data) {
    const size_t size = data.size();
    files.files[path] = {std::move(data), size, true};
}
std::string ps3_disc(const std::string& id) {
    std::string iso(0x9000, '\0');
    iso.replace(0x800, 12, "PlayStation3");
    iso.replace(0x810, id.size(), id);
    return iso;
}
std::string psp_disc(const std::string& id) {
    std::string iso(0x9000, '\0');
    return iso.replace(0x8373, id.size(), id);
}
void install(MemoryFiles& files, const std::string& category = "HG", const std::string& id = "BLUS00001") {
    put(files, installed + "/PARAM.SFO", a_sfo(id, category));
    put(files, installed + "/USRDIR/EBOOT.BIN", "program");
}
Rom rom(int id, const std::string& name, const std::string& titleId, const std::string& slug = "ps3") {
    Rom result{id, "Stone Valley", slug, "", {file(name)}};
    result.fsName = name;
    result.titleId = titleId;
    return result;
}
Found find(MemoryFiles& files, const Rom& one, std::vector<Rom> others = {}) {
    SameIds ids(files);
    others.push_back(one);
    ids.begin(others);
    return ids.find(one, rb::place(one, {}));
}

}  // namespace

TEST(one_way_to_write_an_id) {
    for (const char* text : {"BLUS00001", "BLUS-00001", "blus-00001", "UP9999-BLUS00001_00-MADEUPGAME000001"}) CHECK(rb::plain_title_id(text) == "BLUS00001");
    for (const char* text : {"", "BLUS0000", "BLUS000012", "BLUS-0000A", "BL-US00001", "0100ABCD12340000", "BLUS--00001", "BLUS00001 "})
        CHECK(rb::plain_title_id(text).empty());
}

TEST(an_installed_package) {
    MemoryFiles files;
    const Rom game = rom(1, "stone.pkg", "BLUS-00001");
    CHECK(!find(files, game));
    install(files);
    CHECK(find(files, game) == OtherName{.installed = true});
    CHECK(!find(files, rom(1, "stone.pkg", "BLUS00002")) && !find(files, rom(1, "stone.pkg", "")));
    CHECK(!find(files, rom(1, "stone.iso", "BLUS00001")));  // the disc isn't there
    files.files.erase(installed + "/USRDIR/EBOOT.BIN");
    CHECK(!find(files, game));
    install(files, "GD");  // the update of a disc
    CHECK(!find(files, game));
    install(files, "HG", "BLUS00002");
    CHECK(!find(files, game));
}

TEST(a_disc_image_with_another_name) {
    MemoryFiles files;
    put(files, isos + "other.iso", ps3_disc("BLUS-00002"));
    put(files, isos + "short.iso", "x");
    CHECK(!find(files, rom(1, "Stone Valley.iso", "BLUS00001")));
    put(files, isos + "My game.ISO", ps3_disc("BLUS-00001"));
    CHECK(find(files, rom(1, "Stone Valley.iso", "BLUS00001")) == (OtherName{false, "My game.ISO"}));
    put(files, "/dev_hdd0/PSPISO/river.iso", psp_disc("ULUS-00003"));
    CHECK(find(files, rom(2, "River Kings.iso", "ULUS00003", "psp")) == (OtherName{false, "river.iso"}));
    CHECK(!find(files, rom(2, "River Kings.iso", "ULUS00003", "psx")));
}

TEST(what_shares_the_id_of_its_game) {
    MemoryFiles files;
    install(files);
    put(files, isos + "a.iso", ps3_disc("BLUS-00001"));
    for (const char* name : {"Stone (Hack)", "Stone [T-En by nobody]", "Stone v1.02 update", "Stone - DLC 1", "Stone_translated", "Stone Undub"})
        for (const char* ending : {".pkg", ".iso"}) CHECK(!find(files, rom(1, std::string(name) + ending, "BLUS00001")));
    for (const char* name : {"Dispatch", "Patchwork Hero", "Modern Stone", "Stone (USA) (v1.02)"})
        CHECK(find(files, rom(1, std::string(name) + ".pkg", "BLUS00001")));
    // Two of RomM's games with one id: only their names can tell which one it is.
    CHECK(!find(files, rom(1, "stone.pkg", "BLUS00001"), {rom(2, "stone two.pkg", "BLUS-00001")}));
    CHECK(find(files, rom(1, "stone.pkg", "BLUS00001"), {rom(2, "x.sfc", "BLUS00001", "snes")}));
    // What is on the drive can be a changed one too.
    files.files.erase(isos + "a.iso");
    put(files, isos + "Stone (Hack).iso", ps3_disc("BLUS-00001"));
    CHECK(!find(files, rom(1, "stone.iso", "BLUS00001")));
    // The player wants only one of its packages.
    Rom some = rom(1, "stone.pkg", "BLUS00001");
    some.files.push_back(file("more.pkg"));
    some.files.back().id = 99;
    some.files.back().leftOut = true;
    CHECK(!find(files, some));
}

TEST(each_disc_is_read_once) {
    MemoryFiles files;
    for (int i = 10; i < 40; ++i) put(files, isos + std::to_string(i) + ".iso", ps3_disc("BLUS-000" + std::to_string(i)));
    int reads = 0;
    files.before = [&](std::string_view call, const std::string&) { reads += call == "read"; };
    SameIds ids(files);
    const Rom game = rom(1, "stone.iso", "BLUS00015"), none = rom(2, "none.iso", "BLUS00099");
    ids.begin({game, none});
    CHECK(ids.find(game, rb::place(game, {})) && !ids.find(none, rb::place(none, {})));
    CHECK(reads == 31);  // and the one that is found once more
    ids.begin({game});
    CHECK(ids.find(game, rb::place(game, {})) && reads == 32);
    // Another file got its name, and it went.
    put(files, isos + "15.iso", ps3_disc("BLUS-00077"));
    ids.begin({game});
    CHECK(!ids.find(game, rb::place(game, {})));
    files.files.erase(isos + "15.iso");
    ids.begin({game});
    CHECK(!ids.find(game, rb::place(game, {})));
}

TEST_MAIN
