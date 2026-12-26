// What a core of RetroArch says about itself, and how often its file is read.
#include "check.hpp"
#include "memory_files.hpp"
#include "../../core/source/core_info.hpp"

TEST(what_an_info_file_says) {
    const rb::CoreInfo info = rb::read_core_info(
        "# corename = \"No\"\r\ncorename=\"Snes9x 2005\"\r\n  supported_extensions = \"SMC|fig\" \r\ndatabase = Nintendo\r\nnotes = \"a = b\"\r\n\r\nno value");
    CHECK(info.name == "Snes9x 2005" && info.endings == "smc fig" && info.databases == "Nintendo");
    for (const char* bad : {"", "\n\n", "=", "corename", "corename =", "corename = \"", "\0\xff\xfe"}) CHECK(rb::read_core_info(bad).name.empty());
    // The end of a text can be missing.
    const rb::CoreInfo cut = rb::read_core_info("corename = \"A\"\nsupported_extensions = \"gba|bi");
    CHECK(cut.name == "A" && cut.endings.empty());
    // A long file: what is wanted can also stand at its end, over two reads.
    for (const size_t before : {size_t(0), size_t(4090), size_t(4096), size_t(9000)}) {
        MemoryFiles files;
        const std::string text = "# " + std::string(before, 'x') + "\ncorename = \"A\"\nsupported_extensions = \"b\"\n" + std::string(9000, 'y');
        files.files["ms0:/R/info/a_libretro.info"] = {text, text.size(), true};
        rb::CoreInfos infos;
        const rb::CoreInfo* const found = infos.of(files, "ms0:/R", "a");
        CHECK(found && found->name == "A" && found->endings == "b");
    }
}

TEST(each_file_is_read_once) {
    MemoryFiles files;
    const std::string text = "corename = \"gpSP\"\nsupported_extensions = \"gba|bin\"\ndatabase = \"Nintendo - Game Boy Advance\"\n" + std::string(9000, 'x');
    files.files["ms0:/R/info/gpsp_libretro.info"] = {text, text.size(), true};
    rb::CoreInfos infos;
    CHECK(!infos.of(files, "ms0:/R", "other"));
    // One that couldn't be read is tried again.
    files.losePowerAt = files.calls + 1;
    CHECK(!infos.of(files, "ms0:/R", "gpsp"));
    files.restart();
    // All that is wanted is in the first part of it.
    const int before = files.calls;
    for (int i = 0; i < 3; ++i) {
        const rb::CoreInfo* const found = infos.of(files, "ms0:/R", "gpsp");
        CHECK(found && found->name == "gpSP" && found->endings == "gba bin" && found->databases == "Nintendo - Game Boy Advance");
    }
    CHECK(files.calls == before + 1);
}

// It would hide that the file is right later.
TEST(a_file_that_says_nothing_is_not_kept) {
    for (const std::string text : {"", "corename = \"A\"\n", "corename = \"A\"\nsupported_extensions = \"gb"}) {
        MemoryFiles files;
        const std::string path = "ms0:/R/info/a_libretro.info", whole = "supported_extensions = \"gba\"\n";
        files.files[path] = {text, text.size(), true};
        rb::CoreInfos infos;
        CHECK(!infos.of(files, "ms0:/R", "a"));
        files.files[path] = {whole, whole.size(), true};
        const rb::CoreInfo* const found = infos.of(files, "ms0:/R", "a");
        CHECK(found && found->endings == "gba");
    }
}

TEST_MAIN
