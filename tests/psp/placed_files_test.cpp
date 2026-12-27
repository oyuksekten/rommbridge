// What the app remembers of the files that it has put on the stick.
#include "../check.hpp"
#include "../memory_files.hpp"
#include "../../core/source/placed_files.hpp"

using rb::PlacedFile;
using rb::PlacedFiles;

namespace {

const std::string path = "ms0:/APP/data/placed.tsv", home = "https://romm.example:443", other = "https://other.example:443";

PlacedFile file(int rom, const std::string& name, uint64_t bytes, const std::string& origin = home) { return {rom, origin, "ms0:/ROMs/snes/" + name, bytes}; }

}  // namespace

TEST(it_knows_them_after_a_restart) {
    MemoryFiles files;
    {
        PlacedFiles placed(files, path);
        placed.learn(file(1, "Alpha.sfc", 1000));
        placed.learn(file(2, "Beta \u00e7.sfc", 2000));
        CHECK(!placed.saved());
        placed.save();
        CHECK(placed.saved());
    }
    CHECK(files.files.at(path).data.find("romm.example") == std::string::npos);
    PlacedFiles placed(files, path);
    CHECK(placed.has(file(1, "Alpha.sfc", 1000)) && placed.has(file(1, "ALPHA.SFC", 1000)) && placed.has(file(2, "Beta \u00e7.sfc", 2000)));
    for (const PlacedFile& wrong : {file(1, "Alpha.sfc", 1001), file(2, "Alpha.sfc", 1000), file(1, "Alpha.sfc", 1000, other), file(1, "Alpha", 1000)})
        CHECK(!placed.has(wrong));
    // What it knows needs no write.
    const int calls = files.calls;
    placed.learn(file(1, "Alpha.sfc", 1000));
    placed.save();
    CHECK(placed.saved() && files.calls == calls);
}

TEST(a_path_has_only_the_newest) {
    MemoryFiles files;
    PlacedFiles placed(files, path);
    placed.learn(file(1, "Alpha.sfc", 1000));
    placed.learn(file(3, "alpha.SFC", 1000));
    CHECK(!placed.has(file(1, "Alpha.sfc", 1000)) && placed.has(file(3, "Alpha.sfc", 1000)));
    placed.forget("ms0:/ROMs/snes/ALPHA.sfc");
    placed.save();
    CHECK(!placed.has(file(3, "Alpha.sfc", 1000)) && files.files.at(path).data.empty());
}

TEST(a_damaged_line_proves_nothing) {
    MemoryFiles files;
    PlacedFiles placed(files, path);
    placed.learn(file(1, "Alpha.sfc", 1000));
    placed.learn(file(2, "Beta.sfc", 2000));
    placed.save();
    const std::string text = files.files.at(path).data;
    const size_t line = text.find('\n');
    for (size_t at = 0; at < line; ++at) {
        std::string damaged = text;
        damaged[at] ^= 1;
        files.files.at(path).data = damaged;
        PlacedFiles again(files, path);
        CHECK(!again.has(file(1, "Alpha.sfc", 1000)) && again.has(file(2, "Beta.sfc", 2000)));
    }
    files.files.at(path).data = text.substr(0, text.size() - 5);
    PlacedFiles cut(files, path);
    CHECK(cut.has(file(1, "Alpha.sfc", 1000)) && !cut.has(file(2, "Beta.sfc", 2000)));
}

TEST(while_the_stick_is_out_nothing_is_lost) {
    MemoryFiles files;
    {
        PlacedFiles placed(files, path);
        placed.learn(file(1, "Alpha.sfc", 1000));
        placed.learn(file(2, "Beta.sfc", 2000));
        placed.save();
    }
    PlacedFiles placed(files, path);
    files.losePowerAt = files.calls + 1;
    placed.learn(file(3, "Gamma.sfc", 3000));
    placed.forget("ms0:/ROMs/snes/Alpha.sfc");
    placed.save();
    CHECK(!placed.saved() && placed.has(file(3, "Gamma.sfc", 3000)) && !placed.has(file(2, "Beta.sfc", 2000)));
    files.restart();
    placed.save();
    PlacedFiles after(files, path);
    CHECK(placed.saved() && after.has(file(2, "Beta.sfc", 2000)) && after.has(file(3, "Gamma.sfc", 3000)) && !after.has(file(1, "Alpha.sfc", 1000)));
}

TEST(the_oldest_go) {
    MemoryFiles files;
    PlacedFiles placed(files, path);
    for (int i = 0; i <= static_cast<int>(PlacedFiles::most); ++i) placed.learn(file(i, std::to_string(i) + ".sfc", 10));
    placed.learn({5, home, "ms0:/a\tb.sfc", 10});  // no line can have it
    CHECK(!placed.has(file(0, "0.sfc", 10)) && placed.has(file(1, "1.sfc", 10)) && placed.has(file(2000, "2000.sfc", 10)));
    CHECK(!placed.has({5, home, "ms0:/a\tb.sfc", 10}));
}

TEST_MAIN
