// No file of the stick is open any more when a game starts: with the real PspFiles, which keeps the last one that was read.
#include "stick_files.hpp"
#include "check.hpp"
#include "ending.hpp"
#include "games.hpp"
#include "../../core/source/play.hpp"

TEST(no_file_is_open_when_a_game_starts) {
    for (const std::string slug : {"psp", "psx", "snes"}) {
        const bool eboot = slug == "psx", zip = slug == "snes";
        Psp psp;
        const std::string path = eboot ? "ms0:/PSP/GAME/Alpha/EBOOT.PBP" : zip ? "ms0:/ROMs/snes/Alpha.zip" : "ms0:/ISO/Alpha.iso";
        const std::string core = "ms0:/PSP/GAME/RETROARCH/cores/snes9x2005_libretro.PBP";
        CHECK(psp.files->append(core, "core") && psp.files->flush(core));
        CHECK(psp.files->append(path, eboot ? an_eboot("ME") + std::string(200'000, 'x') : an_iso("ABCD-12345", 100'000)) && psp.files->flush(path));
        rb::Rom rom{};
        rom.platformSlug = slug;
        uint64_t bytes = 0;
        CHECK(psp.files->size(path, bytes) == FileResult::Ok);
        const rb::GameFile file{path, bytes, "Alpha"};
        const auto start = rb::how_to_start(*psp.files, rom, file);
        CHECK(start && rb::changed_text(*psp.files, file).empty());
        CHECK(psp.disk.handles.size() == (zip ? 0 : 1));  // else this test proves nothing. A zip is left to RetroArch
        if (!start) continue;

        size_t open = 99;
        const auto nothing = [] {};
        end_app({.letGo = nothing, .screenOn = nothing, .closeFiles = [&] { psp.files->drop(); }, .unlock = nothing, .writeLog = nothing,
                 .sync = nothing,
                 .start =
                     [&](const rb::GameStart&) {
                         open = psp.disk.handles.size();
                         return true;
                     },
                 .sayFailed = [](const char*) {}, .exit = nothing},
                true, &*start);
        CHECK(open == 0);
    }
}

TEST_MAIN
