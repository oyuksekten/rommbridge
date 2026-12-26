// The ids of downloaded EBOOTs, for when the download is no longer in the queue's list.
#include "../check.hpp"
#include "../memory_files.hpp"
#include "../../core/source/disc_ids.hpp"

using rb::DiscId;
using rb::DiscIds;

namespace {

const std::string path = "ms0:/APP/data/eboot-ids.tsv", home = "https://romm.example:443", mark = rb::server_mark(home);

rb::Rom a_rom(int id, std::vector<rb::RomFile> files) {
    return {.id = id, .name = "Delta", .platformSlug = "psx", .cover = "", .files = std::move(files)};
}
rb::RomFile a_file(int id, uint64_t size, const std::string& name = "Delta.pbp") {
    return {.id = id, .name = name, .folder = "", .category = "game", .size = size, .updatedAt = "", .sha1 = "", .md5 = "", .missing = false};
}
std::string told(DiscIds& ids, rb::Rom rom, const std::string& origin = home) {
    ids.tell(origin, rom);
    std::string text;
    for (const rb::RomFile& file : rom.files) text += (&file == &rom.files[0] ? "" : ",") + file.discId;
    return text;
}

}  // namespace

TEST(of_a_download) {
    rb::Item item{};
    item.rom = a_rom(7, {});
    item.origin = home;
    item.place.files = {{a_file(70, 5), {"ms0:/PSP/GAME/ABCD12345", "EBOOT.PBP", {}}}, {a_file(71, 6), {"ms0:/PSP/GAME/Delta", "EBOOT.PBP", {}}},
                        {a_file(72, 7, "D.iso"), {"ms0:/ISO/EFGH12345", "D.iso", {}}}};
    CHECK((rb::disc_ids_of(item) == std::vector<DiscId>{{mark, 7, 70, 5, "ABCD12345"}}));
    CHECK(mark.size() == 16 && mark != rb::server_mark("https://other.example:443"));
}

TEST(they_come_back_after_a_restart) {
    MemoryFiles files;
    {
        DiscIds ids(files, path);
        ids.learn({mark, 7, 70, 5, "ABCD12345"});
        ids.learn({mark, 7, 71, 6, "ABCD12346"});
        CHECK(!ids.saved() && !files.files.contains(path));
        ids.save();
        CHECK(ids.saved() && files.files.at(path).data.find("example") == std::string::npos);
    }
    DiscIds ids(files, path);
    CHECK(told(ids, a_rom(7, {a_file(70, 5), a_file(71, 6)})) == "ABCD12345,ABCD12346");
    CHECK(told(ids, a_rom(8, {a_file(70, 5)})) == "" && told(ids, a_rom(7, {a_file(70, 5)}), "https://other.example:443") == "");
    // Another file on the server now, or a disc, which has its id in itself.
    CHECK(told(ids, a_rom(7, {a_file(70, 9)})) == "" && told(ids, a_rom(7, {a_file(70, 5, "Delta.iso")})) == "");
    // What a file has it keeps.
    rb::Rom rom = a_rom(7, {a_file(70, 5)});
    rom.files[0].discId = "EFGH12345";
    CHECK(told(ids, rom) == "EFGH12345");
}

// RomM has looked through its library again.
TEST(a_file_with_another_number) {
    MemoryFiles files;
    DiscIds ids(files, path);
    ids.learn({mark, 7, 70, 5, "ABCD12345"});
    CHECK(told(ids, a_rom(7, {a_file(90, 5)})) == "ABCD12345");
    ids.learn({mark, 7, 71, 5, "ABCD12346"});  // two of one size: which one it was can't be told
    CHECK(told(ids, a_rom(7, {a_file(90, 5), a_file(70, 5)})) == ",ABCD12345");
}

TEST(it_writes_only_what_is_new) {
    MemoryFiles files;
    DiscIds ids(files, path);
    ids.learn({mark, 7, 70, 5, "ABCD12345"});
    ids.save();
    const int calls = files.calls;
    ids.learn({mark, 7, 70, 5, "ABCD12345"});
    ids.save();
    CHECK(files.calls == calls && ids.saved());
    ids.learn({mark, 7, 70, 6, "ABCD12399"});  // the file was replaced
    ids.save();
    CHECK(files.files.at(path).data == mark + "\t7\t70\t6\tABCD12399\n");
}

TEST(a_drive_that_is_away_loses_nothing) {
    MemoryFiles files;
    files.write_atomic(path, mark + "\t7\t70\t5\tABCD12345\n");
    DiscIds ids(files, path);
    files.losePowerAt = files.calls + 1;
    CHECK(told(ids, a_rom(7, {a_file(70, 5)})) == "");
    ids.learn({mark, 8, 80, 5, "ABCD12346"});
    ids.save();
    CHECK(!ids.saved() && told(ids, a_rom(8, {a_file(80, 5)})) == "ABCD12346");
    files.restart();
    ids.save();
    CHECK(ids.saved() && files.files.at(path).data == mark + "\t7\t70\t5\tABCD12345\n" + mark + "\t8\t80\t5\tABCD12346\n");
    CHECK(told(ids, a_rom(7, {a_file(70, 5)})) == "ABCD12345");
}

TEST(what_can_not_be_understood_and_too_many) {
    MemoryFiles files;
    files.write_atomic(path, "\n\nx\t1\n" + mark + "\t7\t70\t5\t../x\n" + mark + "\t7\t-1\t5\tABCD12345\n" + mark + "\t9\t90\t5\tABCD12345");
    DiscIds ids(files, path);
    CHECK(told(ids, a_rom(9, {a_file(90, 5)})) == "ABCD12345" && told(ids, a_rom(7, {a_file(70, 5)})) == "");
    for (int i = 0; i < static_cast<int>(DiscIds::most); ++i) ids.learn({mark, 100 + i, 1, 5, "ABCD12345"});
    ids.save();
    CHECK(std::ranges::count(files.files.at(path).data, '\n') == static_cast<int>(DiscIds::most));
    CHECK(told(ids, a_rom(9, {a_file(90, 5)})) == "" && told(ids, a_rom(100, {a_file(1, 5)})) == "ABCD12345");
    DiscIds again(files, path);
    CHECK(told(again, a_rom(100, {a_file(1, 5)})) == "ABCD12345");  // the file isn't too long for it
}

// Such a file isn't from this app. Its end counts, where the newest ones are.
TEST(a_file_that_is_too_long) {
    MemoryFiles files;
    files.write_atomic(path, std::string(300'000, 'x') + "\n" + mark + "\t7\t70\t5\tABCD12345\n");
    DiscIds ids(files, path);
    CHECK(told(ids, a_rom(7, {a_file(70, 5)})) == "ABCD12345");
    ids.learn({mark, 8, 80, 5, "ABCD12346"});
    ids.save();
    CHECK(files.files.at(path).data == mark + "\t7\t70\t5\tABCD12345\n" + mark + "\t8\t80\t5\tABCD12346\n");
    // A line that the limit cuts isn't one.
    const std::string line = mark + "\t7\t70\t5\tABCD12345\n";
    std::string many;
    while (many.size() < 300'000) many += line;
    files.write_atomic(path, many);
    DiscIds cut(files, path);
    cut.learn({mark, 9, 90, 5, "ABCD12346"});
    cut.save();
    for (std::string_view rest = files.files.at(path).data; !rest.empty(); rest.remove_prefix(rest.find('\n') + 1)) CHECK(rest.starts_with(mark + "\t"));
}

TEST_MAIN
