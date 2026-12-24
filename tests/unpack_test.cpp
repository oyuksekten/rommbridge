// The queue with zips that are unpacked after their download.
#include "queue_tools.hpp"
#include "short_memory.hpp"
#include "zips.hpp"

#include <atomic>
#include <thread>
#include <utility>

namespace {

const std::string gbaFolder = "/dev_hdd0/ps3gba/roms/", ownFolder = "/dev_hdd0/ROMS/";
const std::string severalText = "This zip has several games. Unpack it on a PC.";
const std::string noneText = "This zip has no game for this console.";
const std::string foreignTrackText = "Another game on this PS3 has a file with the name of one of this disc's tracks";

std::string sha1_of(const std::string& data) {
    rb::Sha1 sha1;
    sha1.add(data.data(), data.size());
    std::string text;
    for (const uint8_t byte : sha1.done())
        for (const int digit : {byte >> 4, byte & 15}) text += "0123456789abcdef"[digit];
    return text;
}

void serve(FakeHttp& http, const Item& item, const std::string& content, size_t file = 0) {
    http.served[address(item, file)].content = content;
}
// As the app makes it, with files as they are on the server.
Item item_of(FakeHttp& http, int id, const std::string& slug, const std::vector<Made>& files) {
    Item item;
    item.id = std::to_string(id);
    item.rom = {id, "A name of the player's", slug, "", {}};
    for (const Made& made : files)
        item.rom.files.push_back({id * 10 + static_cast<int>(item.rom.files.size()), made.name, "", "", made.content.size(), "2026", "", "",
                                  false});
    item.place = rb::place(item.rom, {});
    CHECK(item.place.refused.empty() && item.place.files.size() == files.size());
    for (size_t i = 0; i < item.place.files.size(); ++i)
        for (const Made& made : files)
            if (made.name == item.place.files[i].first.name) serve(http, item, made.content, i);
    return item;
}
const std::string tetra = bytes(700, 3), oldGame = "the old game", oldZip = "the old zip";
Item gb_game(FakeHttp& http, int id = 1, const std::string& name = "Tetra") {
    Item item = item_of(http, id, "gb", {{name + ".zip", zip_of({{"inside.GB", tetra}, {"readme.txt", "text"}})}});
    item.place.files[0].first.sha1 = sha1_of(tetra);
    return item;
}
const std::string tetraFile = gbaFolder + "Tetra.gb", tetraZip = ownFolder + "gb/Tetra.zip";

// Everything on the drive but the app's own files.
std::map<std::string, std::string> outside(const MemoryFiles& files) {
    std::map<std::string, std::string> found;
    for (const auto& [path, file] : files.files)
        if (!path.starts_with(data)) found[path] = file.data;
    return found;
}
using Drive = std::map<std::string, std::string>;

// The memory runs out only in our own code, and not in what stands for the drive.
class RoomyFiles final : public rb::Files {
public:
    explicit RoomyFiles(rb::Files& files) : files_(files) {}
    template <typename Call>
    auto calmly(Call call) {
        const ShortMemory::Enough enough;
        return call();
    }
    using R = rb::FileResult;
    using S = const std::string&;
    bool exists(S p) override { return calmly([&] { return files_.exists(p); }); }
    R size(S p, uint64_t& b) override { return calmly([&] { return files_.size(p, b); }); }
    R read(S p, uint64_t o, char* d, size_t n, size_t& g) override { return calmly([&] { return files_.read(p, o, d, n, g); }); }
    bool write_atomic(S p, std::string_view c) override { return calmly([&] { return files_.write_atomic(p, c); }); }
    bool append(S p, std::string_view d) override { return calmly([&] { return files_.append(p, d); }); }
    bool flush(S p) override { return calmly([&] { return files_.flush(p); }); }
    void drop() override { calmly([&] { files_.drop(); }); }
    bool truncate(S p, uint64_t b) override { return calmly([&] { return files_.truncate(p, b); }); }
    bool rename(S f, S t) override { return calmly([&] { return files_.rename(f, t); }); }
    bool remove(S p) override { return calmly([&] { return files_.remove(p); }); }
    bool remove_folder(S p) override { return calmly([&] { return files_.remove_folder(p); }); }
    R free_bytes(S p, uint64_t& b) override { return calmly([&] { return files_.free_bytes(p, b); }); }
    R list(S p, std::vector<std::string>& n) override { return calmly([&] { return files_.list(p, n); }); }

private:
    rb::Files& files_;
};

// A World whose queue asks for the setting and has a log.
struct Zips : World {
    bool keep = false;
    std::vector<std::string> log;
    RoomyFiles roomy{files};
    std::unique_ptr<Console> own;

    Zips() { restart(); }
    Console& restart(uint64_t saveEvery = 100) {
        own.reset();
        own = std::make_unique<Console>(roomy, http, clock, saveEvery, "app",
                                        rb::Unpacking{.keepZips = [this] { return keep; },
                                                      .log = [this](const char* what, long long) { log.push_back(what); }});
        own->waits.reserve(100);
        return *own;
    }
    Console* operator->() { return own.get(); }
    Drive drive() const { return outside(files); }
    // The reason why it needs attention, or its state's number.
    std::string problem(const Item& item) {
        own->queue.add({item});
        own->run();
        return own->state(item.id) == State::NeedsAttention ? own->reason(item.id) : std::to_string(static_cast<int>(own->state(item.id)));
    }
};

}  // namespace

TEST(a_zip_becomes_a_game) {
    Zips world;
    const Item item = gb_game(world.http);
    world->queue.add({item});
    std::vector<uint64_t> done;
    world.files.before = [&](std::string_view, const std::string& path) {
        const Item now = world->item("1");
        ++world.clock;
        if (now.state != State::Unpacking || path.starts_with(data)) return;
        CHECK(world->queue.line() == Line::Running && now.silent == 0 && now.done == now.total);
        if (now.unpackWork > 0) {
            CHECK(now.unpackWork == 2 * tetra.size() && now.file == 0 && now.checked <= now.unpackWork);
            done.push_back(now.checked);
        }
    };
    world->run();
    CHECK(world.drive() == (Drive{{tetraFile, tetra}}));
    CHECK(!done.empty() && std::ranges::is_sorted(done));
    const Item now = world->item("1");
    CHECK(now.state == State::Ready && now.total == tetra.size() && now.done == now.total && !now.sizeOnly && now.reason.empty());
    CHECK(world.log.empty() && world.http.fetches.size() == 1);
    // The same after a restart.
    world.files.before = nullptr;
    CHECK(world.restart().item("1").total == tetra.size());
    world->run();
    world->queue.remove("1");
    world->run();
    CHECK(world.drive() == (Drive{{tetraFile, tetra}}) && world->queue.items().empty());
}

TEST(what_a_zip_can_hold) {
    const std::vector<std::pair<std::vector<Zipped>, std::string>> table = {
        {{{"a.gb", tetra, 0}}, tetra},
        {{{"a.gb", ""}}, ""},
        {{{"deep/er/", "", 0}, {"deep/er/a.Gb", tetra}, {"a.nfo", "x"}, {"b.gbc", "another console"}}, tetra},
        {{{"../../../dev_hdd0/exdata/a.gb", tetra}}, tetra},
        {{{"C:\\games\\..\\a.gb", tetra}}, tetra},
        // Beside each file a Mac puts one with the same ending.
        {{{"a.gb", tetra}, {"__MACOSX/._a.gb", "mac"}, {"__MACOSX/a.gb", "mac"}}, tetra},
        {{{"games/._a.gb", "mac"}, {"games/a.gb", tetra}, {"._b.gb", "mac"}}, tetra},
    };
    for (const auto& [files, game] : table) {
        Zips world;
        CHECK(world.problem(item_of(world.http, 1, "gb", {{"Tetra.zip", zip_of(files)}})) == std::to_string(static_cast<int>(State::Ready)));
        CHECK(world.drive() == (Drive{{tetraFile, game}}));
    }
}

TEST(zips_that_cannot_be_unpacked) {
    std::string split = zip_of({{"a.gb", tetra}});
    split[split.size() - 18] = 1;  // the number of this part
    const uint64_t three = 3ull << 30;
    const std::vector<std::tuple<std::string, std::string, std::string>> table = {
        {"gb", zip_of({{"a.gb", tetra}, {"b.gb", tetra}}), severalText},
        {"gbc", zip_of({{"a.gbc", tetra}, {"a.gb", tetra}}), severalText},
        {"gb", zip_of({{"a.gbc", tetra}, {"a.txt", "x"}}), noneText},
        {"gb", zip_of({{"__MACOSX/._a.gb", tetra}}), noneText},
        {"gb", zip_of({}), noneText},
        {"gb", zip_of({{"a.gb", tetra, 0, true}}), "This zip has a password. Unpack it on a PC."},
        {"gb", zip_of({{"a.gb", tetra, 99, true}}), "This zip has a password. Unpack it on a PC."},
        {"gb", zip_of({{"a.gb", tetra, 12}}), "This zip is packed in a way that this app can't read. Unpack it on a PC."},
        {"gb", split, "This zip has several parts or too many files. Unpack it on a PC."},
        {"segacd", zip_of({{"a.cue", "FILE \"a.bin\" BINARY\n"}, {"a.bin", "x", 8, false, false, three}, {"b.bin", "x", 8, false, false, three}}),
         "This zip holds more than 4 GB. Unpack it on a PC."},
    };
    for (const auto& [slug, zip, reason] : table) {
        Zips world;
        const Item item = item_of(world.http, 1, slug, {{"Tetra.zip", zip}});
        const std::string part = item.place.files[0].second.folder + "/Tetra.zip.part";
        const std::string found = world.problem(item);
        if (found != reason) std::printf("  %s instead of %s\n", found.c_str(), reason.c_str());
        CHECK(found == reason);
        CHECK(world.drive() == (Drive{{part, zip}}));  // nothing half unpacked is left
        // Trying again needs no download, and removing it leaves nothing.
        world->queue.resume("1");
        world->run();
        CHECK(world->reason("1") == reason && world.http.fetches.size() == 1);
        world->queue.remove("1");
        world->run();
        CHECK(world.drive().empty() && world->queue.items().empty());
    }
}

TEST(a_disc_in_a_zip) {
    const std::string cue = "FILE \"Disc (Track 1).bin\" BINARY\nFILE \"Disc (Track 2).BIN\" BINARY\n", one = bytes(300, 1), two = bytes(200, 2);
    const std::string folder = ownFolder + "segacd/";
    const std::vector<Zipped> disc = {{"x/anything.cue", cue}, {"x/Disc (Track 1).bin", one}, {"x/Disc (Track 2).BIN", two}};
    {
        Zips world;
        const Item item = item_of(world.http, 1, "segacd", {{"Disc.zip", zip_of(disc)}});
        world.files.before = [&](std::string_view, const std::string&) {
            if (world.has(folder + "Disc.cue")) CHECK(world.has(folder + "Disc (Track 1).bin") && world.has(folder + "Disc (Track 2).BIN"));
        };
        world->queue.add({item});
        world->run();
        CHECK(world.drive() == (Drive{{folder + "Disc.cue", cue}, {folder + "Disc (Track 1).bin", one}, {folder + "Disc (Track 2).BIN", two}}));
        CHECK(world->state("1") == State::Ready && world->item("1").total == cue.size() + 500);
    }
    const std::string badCue = "This disc's .cue file doesn't match its other files";
    const std::vector<std::pair<std::vector<Zipped>, std::string>> bad = {
        {{disc[0], disc[1]}, badCue},
        {{disc[0]}, badCue},
        {{disc[0], disc[1], disc[2], {"b.cue", cue}}, severalText},
        {{disc[0], disc[1], disc[2], {"y/Disc (Track 1).bin", two}}, severalText},
        {{disc[0], disc[1], disc[2], {"b.chd", two}}, severalText},
        {{disc[1], disc[2]}, severalText},
        {{{"a.cue", "FILE \"a:b.bin\" BINARY\n"}, {"a:b.bin", one}}, "This game's disc file names can't be kept on the PS3"},
        {{{"a.cue", std::string(70000, ' ')}, {"a.bin", one}}, badCue},
    };
    for (const auto& [files, reason] : bad) {
        Zips world;
        const std::string found = world.problem(item_of(world.http, 1, "segacd", {{"Disc.zip", zip_of(files)}}));
        if (found != reason) std::printf("  %s instead of %s\n", found.c_str(), reason.c_str());
        CHECK(found == reason && world.drive().size() == 1);
    }
}

TEST(tracks_of_another_game_are_never_replaced) {
    const std::string cue = "FILE \"Track 01.bin\" BINARY\n", folder = ownFolder + "segacd/";
    const std::string zip = zip_of({{"d.cue", cue}, {"Track 01.bin", "new"}});
    for (const bool replace : {false, true}) {
        // Without a .cue, and with one of the same game that names another track.
        for (const char* old : {"", "FILE \"Disc.bin\" BINARY\n"}) {
            Zips world;
            Item item = item_of(world.http, 1, "segacd", {{"Disc.zip", zip}});
            item.replace = replace;
            world.put(folder + "Track 01.bin", "another game's");
            if (*old) world.put(folder + "Disc.cue", old);
            const Drive before = world.drive();
            CHECK(world.problem(item) == foreignTrackText);
            world->queue.remove("1");
            world->run();
            CHECK(world.drive() == before);
        }
    }
    Zips world;
    Item item = item_of(world.http, 1, "segacd", {{"Disc.zip", zip}});
    item.replace = true;
    world.put(folder + "Track 01.bin", "old");
    world.put(folder + "Disc.cue", cue + "REM old");
    world->queue.add({item});
    world->run();
    CHECK(world.drive() == (Drive{{folder + "Disc.cue", cue}, {folder + "Track 01.bin", "new"}}));
}

TEST(tracks_with_the_name_of_another_download) {
    // Two zips that have the same track inside. That is known only once they are read.
    const std::string cue = "FILE \"Track 01.bin\" BINARY\n", folder = ownFolder + "segacd/";
    Zips world;
    Item plain = item_of(world.http, 2, "segacd", {{"Track 01.bin", "plain"}});
    const Item disc = item_of(world.http, 1, "segacd", {{"Disc.zip", zip_of({{"d.cue", cue}, {"Track 01.bin", "track"}})}});
    world->queue.add({disc, plain});
    world->run();
    CHECK(world->state("1") == State::NeedsAttention && world->reason("1") == "Another game in the queue has the same file name");
    CHECK(world->state("2") == State::Ready && world.content(folder + "Track 01.bin") == "plain");
    world->queue.resume("1");
    world->run();
    CHECK(world->reason("1") == foreignTrackText && world.content(folder + "Track 01.bin") == "plain");
}

TEST(a_name_that_is_taken_while_the_drive_is_looked_at) {
    const std::string cue = "FILE \"Track 01.bin\" BINARY\n", folder = ownFolder + "segacd/";
    for (const std::string moment : {"exists", "size", "list", "free_bytes"}) {
        Zips world;
        const Item plain = item_of(world.http, 2, "segacd", {{"Track 01.bin", "plain"}});
        world->queue.add({item_of(world.http, 1, "segacd", {{"Disc.zip", zip_of({{"d.cue", cue}, {"Track 01.bin", "track"}})}})});
        bool added = false;
        world.files.before = [&](std::string_view call, const std::string& path) {
            if (added || call != moment || path.starts_with(data) || world->state("1") != State::Unpacking) return;
            added = true;
            world->queue.add({plain});
        };
        world->run();
        world.files.before = nullptr;
        if (!added) {
            CHECK(moment == "exists");
            continue;
        }
        CHECK(world->state("1") == State::NeedsAttention && world->reason("1") == "Another game in the queue has the same file name");
        CHECK(world->state("2") == State::Ready && world.content(folder + "Track 01.bin") == "plain" && !world.has(folder + "Disc.cue"));
    }
}

TEST(a_game_that_is_there_with_a_capital_ending) {
    const std::string capital = gbaFolder + "Tetra.GB";
    for (const bool replace : {false, true}) {
        Zips world;
        Item item = gb_game(world.http);
        item.replace = replace;
        world.put(capital, oldGame);
        const std::string found = world.problem(item);
        CHECK(world.content(capital) == (replace ? tetra : oldGame) && !world.has(tetraFile));
        CHECK(replace ? world->state("1") == State::Ready && world.drive().size() == 1 : found == "Already on this PS3");
    }
    {
        // When both are there, only the one with the usual name is this game's.
        Zips world;
        Item item = gb_game(world.http);
        item.replace = true;
        world.put(capital, "another");
        world.put(tetraFile, oldGame);
        world->queue.add({item});
        world->run();
        CHECK(world.drive() == (Drive{{capital, "another"}, {tetraFile, tetra}}));
    }
    const std::string cue = "FILE \"T.bin\" BINARY\n", folder = ownFolder + "segacd/";
    Zips world;
    Item item = item_of(world.http, 1, "segacd", {{"Disc.zip", zip_of({{"d.cue", cue}, {"T.bin", tetra}})}});
    item.replace = true;
    world.put(folder + "Disc.CUE", cue + "REM old");
    world.put(folder + "T.bin", "old");
    world->queue.add({item});
    world->run();
    CHECK(world.drive() == (Drive{{folder + "Disc.CUE", cue}, {folder + "T.bin", tetra}}));
}

TEST(a_disc_with_too_many_tracks) {
    std::vector<Zipped> disc = {{"d.cue", "FILE \"T0.bin\" BINARY\n", 0}};
    for (int i = 0; i < 9000; ++i) disc.push_back({"T" + std::to_string(i) + ".bin", "", 0});
    Zips world;
    CHECK(world.problem(item_of(world.http, 1, "segacd", {{"Disc.zip", zip_of(disc)}})) == "This zip has more than 99 tracks. Unpack it on a PC.");
    CHECK(world.content(queueFile).size() < 2000);
}

TEST(romms_hash_of_another_file) {
    const std::string zip = zip_of({{"a.gb", tetra}, {"notes.txt", bytes(900, 1)}}), alone = zip_of({{"a.gb", tetra}});
    const std::string right = sha1_of(tetra), wrong(40, 'a'), wrongMd5(32, 'b');
    const std::vector<std::tuple<std::string, std::string, std::string, size_t>> table = {
        {alone, right, "", 0}, {alone, wrong, "", 1}, {alone, "", wrongMd5, 1}, {alone, "", "", 0},
        {zip, sha1_of(bytes(900, 1)), "", 0},  // of the largest, which isn't the game
    };
    for (const auto& [content, sha1, md5, lines] : table) {
        Zips world;
        Item item = item_of(world.http, 1, "gb", {{"Tetra.zip", content}});
        item.place.files[0].first.sha1 = sha1;
        item.place.files[0].first.md5 = md5;
        world->queue.add({item});
        world->run();
        CHECK(world->state("1") == State::Ready && !world->item("1").sizeOnly && world.drive() == (Drive{{tetraFile, tetra}}));
        CHECK(world.log.size() == lines);
        for (const std::string& line : world.log) CHECK(line == "CRC right but not RomM's hash, unpacked files:");
    }
}

TEST(a_damaged_zip_is_downloaded_again_once) {
    const std::string good = zip_of({{"a.gb", tetra}});
    std::string cut = good, wrong = zip_of({{"a.gb", tetra, 8, false, true}});
    cut[cut.size() - 22] = 'x';  // no end
    for (const std::string& bad : {cut, wrong}) {
        CHECK(bad.size() == good.size());
        for (const bool stays : {false, true}) {
            Zips world;
            const Item item = item_of(world.http, 1, "gb", {{"Tetra.zip", bad}});
            world.http.onFetch = [&] {
                if (world.http.fetches.size() == 2 && !stays) serve(world.http, item, good);
            };
            world->onWait = [] { CHECK(false); };
            const std::string found = world.problem(item);
            CHECK(world.http.fetches.size() == 2 && world.http.fetches.at(1).offset == 0);
            if (!stays) {
                CHECK(world->state("1") == State::Ready && world.drive() == (Drive{{tetraFile, tetra}}));
                continue;
            }
            CHECK(found == "This zip is damaged on the server" && world.drive().empty());
            // The player's own try is worth two again.
            world.http.onFetch = nullptr;
            world->queue.resume("1");
            world->run();
            CHECK(world.http.fetches.size() == 4 && world->state("1") == State::NeedsAttention);
            serve(world.http, item, good);
            world->queue.resume("1");
            world->run();
            CHECK(world->state("1") == State::Ready && world.drive() == (Drive{{tetraFile, tetra}}));
        }
    }
}

TEST(the_second_download_is_remembered) {
    // The app starts again before each fetch.
    Zips world;
    const Item item = item_of(world.http, 1, "gb", {{"Tetra.zip", zip_of({{"a.gb", tetra, 8, false, true}})}});
    world->queue.add({item});
    for (int i = 0; i < 5; ++i) {
        size_t before = world.http.fetches.size();
        world.http.onChunk = [&, before](size_t) {
            if (world.http.fetches.size() > before + 1) world->stop = true;
        };
        world->run();
        world.restart();
    }
    CHECK(world->state("1") == State::NeedsAttention && world.http.fetches.size() <= 3);
}

TEST(a_zip_that_is_gone_is_downloaded_again) {
    Zips world;
    const Item item = gb_game(world.http);
    world->queue.add({item});
    int gone = 0;
    world.files.before = [&](std::string_view, const std::string& path) {
        if (gone > 0 || path != tetraZip + ".part" || world->state("1") != State::Unpacking) return;
        gone += static_cast<int>(world.files.files.erase(path));
    };
    world->run();
    CHECK(gone == 1 && world.http.fetches.size() == 2 && world->state("1") == State::Ready);
    CHECK(world.drive() == (Drive{{tetraFile, tetra}}));
}

TEST(a_drive_that_cannot_be_read_costs_no_download) {
    Zips world;
    const Item item = gb_game(world.http);
    world->queue.add({item});
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "read" && path == tetraZip + ".part" && world->state("1") == State::Unpacking) world.files.failAt = world.files.calls + 1;
    };
    world->run();
    CHECK(world->reason("1") == "The PS3's drive couldn't be read" && world.has(tetraZip + ".part"));
    world.files.before = nullptr;
    world->queue.resume("1");
    world->run();
    CHECK(world->state("1") == State::Ready && world.http.fetches.size() == 1);
}

TEST(room_for_the_zip_and_the_game) {
    Zips world;
    const std::string large = std::string(5000, 'x'), zip = zip_of({{"a.gb", large}});
    const Item item = item_of(world.http, 1, "gb", {{"Tetra.zip", zip}});
    world.files.space = rb::spareBytes + 4000;
    bool wrote = false;
    world.files.before = [&](std::string_view call, const std::string& path) { wrote = wrote || (call == "append" && path.starts_with(gbaFolder)); };
    CHECK(world.problem(item) == "Not enough space" && !wrote);
    CHECK(world.drive() == (Drive{{tetraZip + ".part", zip}}));
    world.files.space += 5000;
    world->queue.resume("1");
    world->run();
    CHECK(world->state("1") == State::Ready && world.http.fetches.size() == 1 && world.drive() == (Drive{{tetraFile, large}}));
}

TEST(a_game_that_is_there) {
    for (const bool replace : {false, true}) {
        for (const bool late : {false, true}) {  // it came while the zip was unpacked
            Zips world;
            Item item = gb_game(world.http);
            item.replace = replace;
            if (!late) world.put(tetraFile, oldGame);
            world.files.before = [&](std::string_view call, const std::string& path) {
                if (late && call == "flush" && path == tetraFile + ".part") world.put(tetraFile, oldGame);
            };
            world->queue.add({item});
            world->run();
            if (replace) {
                CHECK(world->state("1") == State::Ready && world.drive() == (Drive{{tetraFile, tetra}}));
                continue;
            }
            CHECK(world->state("1") == State::NeedsAttention && world->reason("1") == "Already on this PS3");
            CHECK(world.drive().size() == 2 && world.content(tetraFile) == oldGame && world.has(tetraZip + ".part"));
            world->queue.remove("1");
            world->run();
            CHECK(world.drive() == (Drive{{tetraFile, oldGame}}));
        }
    }
    Zips world;
    world.put(tetraFile + "/file", "in a folder");
    CHECK(world.problem(gb_game(world.http)) == "A folder with this game's file name is in the way");
}

TEST(games_of_two_consoles_in_one_folder) {
    // The same name for all three, whatever is inside.
    Zips world;
    const Item gb = gb_game(world.http), gbc = item_of(world.http, 2, "gbc", {{"Tetra.zip", zip_of({{"b.gbc", "colour"}})}}),
               gba = item_of(world.http, 3, "gba", {{"Tetra.gba", "advance"}}), other = gb_game(world.http, 4, "Other");
    world->queue.add({gb, gbc, gba, other});
    CHECK(world->state("2") == State::NeedsAttention && world->state("3") == State::NeedsAttention);
    CHECK(world->reason("2") == "Another game in the queue has the same file name");
    world->run();
    CHECK(world->state("1") == State::Ready && world->state("4") == State::Ready && world.drive().size() == 2);
    // Later they can stand beside each other.
    for (const char* id : {"2", "3"}) {
        world->queue.resume(id);
        world->run();
        CHECK(world->state(id) == State::Ready);
    }
    CHECK(world.drive() == (Drive{{tetraFile, tetra}, {gbaFolder + "Tetra.gbc", "colour"}, {gbaFolder + "Tetra.gba", "advance"}, {gbaFolder + "Other.gb", tetra}}));
}

TEST(several_files_and_zips_in_one_game) {
    Zips world;
    const Item item = item_of(world.http, 1, "snes",
                              {{"One.zip", zip_of({{"a.sfc", "first"}})}, {"One.sfc", "plain"}, {"Two.zip", zip_of({{"b.smc", tetra}})}});
    world->queue.add({item});
    world->run();
    CHECK(world->state("1") == State::Ready && world->item("1").total == 10 + tetra.size());
    CHECK(world.drive() == (Drive{{roms + "One.sfc", "plain"}, {roms + "One (2).sfc", "first"}, {roms + "Two.smc", tetra}}));
}

TEST(pause_stop_and_remove_while_unpacking) {
    enum Act { Pause, PauseAll, Stop, Remove };
    for (const Act act : {Pause, PauseAll, Stop, Remove}) {
        for (const bool keep : {false, true}) {
            int places = 0;
            for (int at = 0;; ++at) {  // before each call to the drive while unpacking
                Zips world;
                world.keep = keep;
                Item item = gb_game(world.http);
                item.replace = true;
                world.put(tetraFile, oldGame);
                world->queue.add({item});
                int calls = 0;
                bool acted = false;
                world.files.before = [&](std::string_view, const std::string&) {
                    ++world.clock;
                    if (acted || world->state("1") != State::Unpacking || calls++ != at) return;
                    acted = true;
                    if (act == Pause) world->queue.pause("1");
                    if (act == PauseAll) world->queue.pause_all();
                    if (act == Stop) world->stop = true;
                    if (act == Remove) world->queue.remove("1");
                };
                world->run();
                world.files.before = nullptr;
                if (!acted) break;
                ++places;
                const bool finished = world.content(tetraFile) == tetra;
                if (act == Remove) {
                    CHECK(world->queue.items().empty());
                    Drive wanted = {{tetraFile, finished ? tetra : oldGame}};
                    if (finished && keep) wanted[tetraZip] = world.http.served.at(address(item)).content;
                    CHECK(world.drive() == wanted);
                } else {
                    CHECK(finished || (world.content(tetraFile) == oldGame && world.has(tetraZip + ".part")));
                    CHECK(finished || world->state("1") == (act == Stop ? State::Waiting : State::Paused));
                    world.restart();
                    world->queue.resume("1");
                    world->queue.resume_all();
                    world->run();
                    CHECK(world->state("1") == State::Ready && world.content(tetraFile) == tetra && world.drive().size() == (keep ? 2 : 1));
                }
                CHECK(world.http.fetches.size() == 1);
                if (check::failed) return std::printf("  act %d, call %d, keep %d\n", act, at, keep), void();
            }
            CHECK(places > 15);
        }
    }
}

TEST(a_lost_lease_while_unpacking) {
    Zips world;
    const Item item = gb_game(world.http);
    world->queue.add({item});
    bool lost = false;
    world.files.before = [&](std::string_view call, const std::string& path) {
        ++world.clock;
        if (lost) CHECK(call == "size" || call == "read" || call == "exists" || call == "drop");
        if (lost || call != "append" || path != tetraFile + ".part" || world.content(path).empty()) return;
        world.put(leaseFile, "helper\t" + std::to_string(world.clock) + "\t999\theld\n");
        lost = true;
    };
    world->run();
    CHECK(lost && world->state("1") == State::Waiting);
    world.files.before = nullptr;
    world.files.files.erase(leaseFile);
    world->run();
    CHECK(world->state("1") == State::Ready && world.drive() == (Drive{{tetraFile, tetra}}) && world.http.fetches.size() == 1);
}

TEST(zips_of_the_version_before) {
    // What that version wrote: a finished zip, and one that isn't finished. Neither is ever unpacked or deleted.
    const std::string zip = zip_of({{"a.gb", tetra}}), size = std::to_string(zip.size());
    const auto record = [&](const std::string& id, const std::string& state, const std::string& stage, const std::string& done) {
        const std::string name = "Old" + id + ".zip";
        return "\nitem\t" + id + "\tA game\tgb\t\tOpen it from your emulator.\t" + server + "\t\t" + id + "\t" + state + "\t" + stage +
               "\t0\t1\t0\t0\t1\t0\nfile\t" + name + "\t\t\t2026\t" + std::string(40, 'a') + "\t\t/dev_hdd0/ROMS/gb\t" + name + "\t\t\t" + id +
               "0\t" + size + "\t" + (done == "1" ? size : "0") + "\tsize\t" + done + "\t0\n";
    };
    const std::string start = "RomMBridge queue\t1\npaused\t0\t";
    // The check number of the second line, from an empty queue.
    Zips empty;
    empty->queue.pause("0");
    empty->run();
    const std::string head = empty.content(queueFile).substr(0, empty.content(queueFile).find("end\n"));
    CHECK(head.starts_with(start));

    Zips world;
    world.put(queueFile, with_checks(head + record("1", "ready", "placed", "1") + record("2", "waiting", "fetching", "0") + "end\n"));
    world.put(ownFolder + "gb/Old1.zip", zip);
    world.http.served[address(2, 20, "Old2.zip")].content = zip;
    world.restart();
    CHECK(world->queue.items().size() == 2 && world->state("1") == State::Ready && world->state("2") == State::Waiting);
    world->run();
    CHECK(world->all_ready() && world->item("1").total == zip.size() && world->item("2").total == zip.size());
    CHECK(world.drive() == (Drive{{ownFolder + "gb/Old1.zip", zip}, {ownFolder + "gb/Old2.zip", zip}}));
    world->queue.remove("1");
    world->queue.remove("2");
    world->run();
    CHECK(world.drive().size() == 2 && !world.has(data + "/queue.bad.tsv"));
}

TEST(changes_from_another_thread_while_unpacking) {
    Zips world;
    std::vector<Item> games;
    std::atomic<bool> keep = false, done = false;
    for (int id = 1; id <= 4; ++id) games.push_back(gb_game(world.http, id, "Tetra" + std::to_string(id)));
    Console own(world.files, world.http, world.clock, 100, "app", rb::Unpacking{.keepZips = [&] { return keep.load(); }});
    own.queue.add(games);
    std::thread runner([&] {
        while (!done) own.run();
        own.run();
    });
    int seen = 0;
    // By time and not by rounds: on a busy PC the other thread gets little of it.
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    for (int round = 0; round < 400 || (seen < 20 && std::chrono::steady_clock::now() < give_up); ++round) {
        const std::string id = std::to_string(round % 4 + 1);
        for (const Item& item : own.queue.items()) seen += item.state == State::Unpacking && item.checked <= item.unpackWork;
        keep = round % 3 == 0;
        if (round % 2 == 0) own.queue.pause(id);
        if (round % 5 == 0) own.queue.remove(id);
        Item again = games[static_cast<size_t>(round % 4)];
        again.replace = true;
        own.queue.add({again});
        own.queue.resume_all();
        own.queue.resume(id);
    }
    done = true;
    runner.join();
    CHECK(seen > 0);
    for (int id = 1; id <= 4; ++id) {
        CHECK(own.state(std::to_string(id)) == State::Ready);
        CHECK(world.content(gbaFolder + "Tetra" + std::to_string(id) + ".gb") == tetra);
    }
    for (const auto& [path, content] : world.drive()) CHECK(!path.ends_with(".part") && !path.ends_with(".old"));
}

// ---- Zips that stay

TEST(a_kept_zip_stands_in_its_own_folder) {
    const std::vector<std::pair<std::string, std::string>> places = {
        {"gb", gbaFolder + "Tetra.gb"}, {"nds", "/dev_hdd0/salsads/Tetra.nds"}, {"snes", roms + "Tetra.sfc"}};
    for (const auto& [slug, game] : places) {
        Zips world;
        world.keep = true;
        const std::string zip = zip_of({{"a." + game.substr(game.rfind('.') + 1), tetra}});
        world->queue.add({item_of(world.http, 1, slug, {{"Tetra.zip", zip}})});
        world->run();
        const Drive both = {{game, tetra}, {ownFolder + slug + "/Tetra.zip", zip}};
        CHECK(world.drive() == both && world->state("1") == State::Ready && world->item("1").total == tetra.size());
        // Never deleted later, whatever the setting is then.
        world.keep = false;
        world.restart();
        world->run();
        world->queue.remove("1");
        world->run();
        CHECK(world.drive() == both && world->queue.items().empty());
    }
}

TEST(the_setting_counts_when_the_unpacking_ends) {
    for (const bool keep : {false, true}) {
        Zips world;
        world.keep = !keep;
        const Item item = gb_game(world.http);
        world->queue.add({item});
        bool changed = false;
        world.files.before = [&](std::string_view call, const std::string& path) {
            if (call == "append" && path == tetraFile + ".part") changed = true;
            if (changed) world.keep = keep;
        };
        world->run();
        CHECK(changed && world.has(tetraZip) == keep && world.content(tetraFile) == tetra && world.drive().size() == (keep ? 2 : 1));
    }
}

TEST(a_zip_that_is_there_is_replaced_only_by_choice) {
    for (const bool keep : {false, true}) {
        for (const bool replace : {false, true}) {
            Zips world;
            world.keep = keep;
            world.put(tetraZip, oldZip);
            Item item = gb_game(world.http);
            item.replace = replace;
            const std::string zip = world.http.served.at(address(item)).content, found = world.problem(item);
            if (keep && !replace) {
                CHECK(found == "Already on this PS3" && world.drive() == (Drive{{tetraZip, oldZip}}) && world.http.fetches.empty());
                world.keep = false;
                world->queue.resume("1");
                world->run();
            }
            CHECK(world->state("1") == State::Ready);
            CHECK(world.drive() == (Drive{{tetraFile, tetra}, {tetraZip, keep && replace ? zip : oldZip}}));
        }
    }
}

// ---- Interruptions at every call

namespace {

struct Loss {
    bool done;
    uint64_t kept;
    bool vanish;
};
std::vector<Loss> all_losses() {
    std::vector<Loss> losses;
    for (const bool done : {false, true})
        for (const uint64_t kept : {0ull, 17ull, ~0ull}) losses.push_back({done, kept, kept == 0});
    return losses;
}

struct Shape {
    bool replace, keep, disc;
};
std::vector<Shape> all_shapes() {
    std::vector<Shape> shapes;
    for (const bool replace : {false, true})
        for (const bool keep : {false, true})
            for (const bool disc : {false, true}) shapes.push_back({replace, keep, disc});
    return shapes;
}

// One zip on its way, and what may be on the drive at any moment.
struct Way {
    Zips world;
    const Shape shape;
    Item item;
    std::string zip, zipPath;
    Drive games, old;  // the new ones and those that they replace
    bool good = true;

    explicit Way(Shape s) : shape(s) {
        world.keep = shape.keep;
        world.http.chunk = 200;
        world.restart(400);
        if (shape.disc) {
            const std::string cue = "FILE \"T.bin\" BINARY\n", folder = ownFolder + "segacd/";
            zip = zip_of({{"d.cue", cue}, {"T.bin", tetra}});
            item = item_of(world.http, 1, "segacd", {{"Disc.zip", zip}});
            games = {{folder + "T.bin", tetra}, {folder + "Disc.cue", cue}};
            if (shape.replace) old = {{folder + "T.bin", "old track"}, {folder + "Disc.cue", cue + "REM old"}};
        } else {
            item = gb_game(world.http);
            zip = world.http.served.at(address(item)).content;
            games = {{tetraFile, tetra}};
            if (shape.replace) old = {{tetraFile, oldGame}};
        }
        const rb::Place& place = item.place.files[0].second;
        zipPath = place.folder + "/" + place.name;
        if (shape.replace && shape.keep) old[zipPath] = oldZip;
        item.replace = shape.replace;
        for (const auto& [path, content] : old) world.put(path, content);
        world.http.onChunk = [this](size_t sent) { world.clock += sent % 400 == 0 ? 3 : 0; };
        world.files.before = [this](std::string_view, const std::string&) { look(); };
    }
    void fail(const char* what) {
        if (good) std::printf("  %s\n", what);
        good = false;
    }
    void look() {
        int whole = 0, before = 0;
        for (const auto& [path, content] : games) {
            const std::string now = world.content(path);
            const bool isOld = old.contains(path) && now == old.at(path);
            if (world.has(path) && now != content && !isOld) fail("a wrong file has the final name");
            whole += now == content;
            before += isOld || (old.contains(path) && world.content(path + ".old") == old.at(path));
        }
        const int all = static_cast<int>(games.size());
        if (shape.replace && whole < all && before < all) fail("an old game is gone");
        // From its download on, the zip is there until all of its games are.
        if (world.own && world->state("1") == State::Unpacking && whole < all && world.content(zipPath + ".part") != zip && world.content(zipPath) != zip)
            fail("the zip is gone before its game is there");
        const std::string named = world.content(zipPath);
        if (world.has(zipPath) && named != zip && !(old.contains(zipPath) && named == oldZip)) fail("a wrong zip has the final name");
    }
    void power_loss(int at, const Loss& loss) {
        world.files.losePowerAt = at;
        world.files.lastCallDone = loss.done;
        world.files.unflushedKept = loss.kept;
        world.files.newFilesVanish = loss.vanish;
    }
    void restart() {
        world.files.restart();
        look();
        world.restart(400);
        if (world->state("1") == State::Ready)
            for (const auto& [path, content] : games)
                if (world.content(path) != content) fail("ready too early");
    }
    void add() {
        if (world->queue.items().empty()) world->queue.add({item});
    }
    void run_until_ready() {
        add();
        for (int i = 0; i < 4; ++i) world->run();
    }
    bool finished(bool kept) {
        Drive wanted = games;
        if (kept) wanted[zipPath] = zip;
        else if (old.contains(zipPath)) wanted[zipPath] = oldZip;
        const bool right = world.drive() == wanted && world->state("1") == State::Ready;
        if (!right) {
            std::printf("  %s\n", world->reason("1").c_str());
            for (const auto& [path, content] : world.drive()) std::printf("  %s, %zu\n", path.c_str(), content.size());
        }
        return good && right;
    }
    bool given_up() const {
        Drive finishedOnes = games;
        if (shape.keep) finishedOnes[zipPath] = zip;
        return good && world.own->queue.items().empty() && (world.drive() == old || world.drive() == finishedOnes);
    }
    // Whether the record says that the names are being given: from then on the setting can't matter.
    bool decided() const {
        const std::string text = world.content(queueFile);
        return text.contains("\tplacing\t") || text.contains("\tplaced\t");
    }
    std::string name() const {
        return std::string(shape.replace ? "replace " : "") + (shape.keep ? "keep " : "") + (shape.disc ? "disc" : "");
    }
};

int calls_of(Shape shape) {
    Way way(shape);
    way.add();
    way.world->run();
    CHECK(way.finished(shape.keep));
    return way.world.files.calls;
}

}  // namespace

TEST(power_loss_everywhere) {
    for (const Shape& shape : all_shapes()) {
        const int calls = calls_of(shape);
        CHECK(calls > 40);
        for (const Loss& loss : all_losses())
            for (int at = 2; at <= calls; ++at)
                // With the setting changed meanwhile, the record decides.
                for (const bool change : {false, true}) {
                    if (change && loss.kept == 17) continue;
                    Way way(shape);
                    way.add();
                    way.power_loss(at, loss);
                    way.world->run();
                    way.restart();
                    const bool kept = change && !way.decided() ? !shape.keep : shape.keep;
                    if (change && kept && !shape.keep && shape.replace) way.world.files.files.erase(way.zipPath);
                    way.world.keep = change ? !shape.keep : shape.keep;
                    way.run_until_ready();
                    if (way.finished(kept)) continue;
                    std::printf("  %s: call %d of %d, done %d, kept %llu, vanish %d, setting changed %d\n", way.name().c_str(), at, calls,
                                loss.done, static_cast<unsigned long long>(loss.kept), loss.vanish, change);
                    CHECK(false);
                    return;
                }
    }
}

TEST(second_power_loss) {
    for (const Shape& shape : all_shapes()) {
        const int calls = calls_of(shape);
        for (const Loss& loss : {Loss{false, 17, false}, Loss{true, 0, true}})
            for (int first = 2; first <= calls; first += 5)
                for (int second = 1 + first % 4; second <= 60; second += 7) {
                    Way way(shape);
                    way.add();
                    way.power_loss(first, loss);
                    way.world->run();
                    way.restart();
                    way.add();
                    way.power_loss(way.world.files.calls + second, loss);
                    way.world->run();
                    way.restart();
                    way.run_until_ready();
                    if (way.finished(shape.keep)) continue;
                    std::printf("  %s: calls %d and %d\n", way.name().c_str(), first, second);
                    CHECK(false);
                    return;
                }
    }
}

TEST(removed_after_a_power_loss) {
    for (const Shape& shape : all_shapes()) {
        const int calls = calls_of(shape);
        for (const Loss& loss : all_losses())
            for (int at = 2; at <= calls; ++at) {
                Way way(shape);
                way.add();
                way.power_loss(at, loss);
                way.world->run();
                way.restart();
                way.world->queue.remove("1");
                way.power_loss(way.world.files.calls + 1 + at % 40, loss);
                way.world->run();
                way.restart();
                way.world->queue.remove("1");
                for (int i = 0; i < 2; ++i) way.world->run();
                if (way.given_up()) continue;
                std::printf("  %s: call %d of %d\n", way.name().c_str(), at, calls);
                for (const auto& [path, content] : way.world.drive()) std::printf("  %s, %zu\n", path.c_str(), content.size());
                CHECK(false);
                return;
            }
    }
}

TEST(any_failed_call_is_survived) {
    for (const Shape& shape : all_shapes()) {
        const int calls = calls_of(shape);
        for (const bool remove : {false, true})
            for (int at = 2; at <= calls + 10; ++at) {
                Way way(shape);
                way.add();
                way.world.files.failAt = at;
                way.world->run();
                if (remove) way.world->queue.remove("1");
                for (int i = 0; i < 4; ++i) {
                    way.world->queue.resume("1");
                    way.world->run();
                }
                if (remove ? way.given_up() : way.finished(shape.keep)) continue;
                std::printf("  %s: call %d of %d fails, removed %d\n", way.name().c_str(), at, calls, remove);
                CHECK(false);
                return;
            }
    }
}

TEST(short_memory_at_every_call) {
    for (const Shape& shape : all_shapes()) {
        const int calls = calls_of(shape);
        for (int at = 2; at <= calls; ++at) {
            Way way(shape);
            way.add();
            bool thrown = false, atDrop = false;
            way.world.files.before = [&](std::string_view call, const std::string&) {
                way.look();
                if (thrown || way.world.files.calls + 1 < at) return;
                atDrop = call == "drop";
                if (atDrop) return;
                thrown = true;
                throw std::bad_alloc();
            };
            way.world->run();
            CHECK(way.world->state("1") == State::Ready || way.world->state("1") == State::Waiting);
            for (int i = 0; i < 2; ++i) way.world->run();
            if (way.finished(shape.keep) && !check::failed) continue;
            std::printf("  %s: call %d of %d\n", way.name().c_str(), at, calls);
            CHECK(false);
            return;
        }
    }
}

TEST(short_memory_at_every_allocation_while_unpacking) {
    for (const Shape& shape : {Shape{false, false, false}, Shape{true, true, true}}) {
        bool done = false;
        int good = 0;
        for (; !done && good < 5000; ++good) {
            Way way(shape);
            way.add();
            // Up to the unpacking, with all the memory it wants.
            way.world.files.before = [&](std::string_view, const std::string& path) {
                if (way.world->state("1") == State::Unpacking && path == way.zipPath + ".part") way.world->stop = true;
            };
            way.world->run();
            way.world->stop = false;
            way.world.files.before = nullptr;
            way.world.http.onChunk = nullptr;
            CHECK(way.world->state("1") == State::Waiting);
            {
                const ShortMemory memory(good);
                way.world->run();
            }
            done = !ShortMemory::failed();
            for (int i = 0; i < 3; ++i) way.world->run();
            if (way.finished(shape.keep)) continue;
            std::printf("  %s: allocation %d\n", way.name().c_str(), good);
            CHECK(false);
            return;
        }
        CHECK(done && good > 100);
    }
}

TEST(finished_games_in_a_folder) {
    Zips zips;
    const std::string folder = gbaFolder.substr(0, gbaFolder.size() - 1);
    const auto names = [&] {
        std::vector<std::string> found;
        for (const rb::Finished& one : zips->queue.finished_in(folder)) found.push_back(one.name);
        return found;
    };
    using Found = std::vector<std::string>;
    zips.keep = true;
    zips.put(gbaFolder + "Tetra.GB", oldGame);
    Item zipped = gb_game(zips.http), plain = item_of(zips.http, 2, "gba", {{"Other.gba", bytes(90, 4)}});
    zipped.replace = true;
    zipped.rom.cover = "/a.png";
    zips->queue.add({zipped, plain, item_of(zips.http, 3, "snes", {{"Third.sfc", bytes(80, 6)}})});
    CHECK(names().empty());  // none is finished
    zips->run();
    CHECK(names() == (Found{"Tetra.GB", "Other.gba"}));
    zips.restart();
    CHECK(names() == (Found{"Tetra.GB", "Other.gba"}));
    const rb::Finished first = zips->queue.finished_in(folder).at(0);
    CHECK(first.cover == "/a.png" && first.origin == server);
    zips->queue.remove("1");
    CHECK(names() == Found{"Other.gba"});
}

// Each finished download is asked for by its cover, which isn't the same for two games with one name.
TEST(only_the_download_that_finished_last_has_a_name) {
    Zips zips;
    const std::string folder = gbaFolder.substr(0, gbaFolder.size() - 1);
    using Found = std::vector<std::string>;
    const auto covers = [&] {
        Found found;
        for (const rb::Finished& one : zips->queue.finished_in(folder)) found.push_back(one.cover);
        return found;
    };
    Item one = gb_game(zips.http, 1), two = gb_game(zips.http, 2);
    one.replace = two.replace = true;
    one.rom.cover = "/1.png";
    two.rom.cover = "/2.png";
    zips->queue.add({one, two});  // the second one has to wait for the player
    zips->queue.remove("1");
    zips->queue.add({one});
    zips->run();
    CHECK(zips->state("1") == State::Ready && zips->state("2") == State::NeedsAttention);
    CHECK(covers().empty());  // it can still be replaced
    zips->queue.resume("2");
    CHECK(covers().empty());
    zips->run();
    CHECK(zips->queue.items().at(1).id == "2" && covers() == Found{"/2.png"});
    zips.restart();
    CHECK(covers() == Found{"/2.png"});
    zips->queue.remove("2");
    zips->run();
    CHECK(zips.restart().queue.items().size() == 1 && covers().empty());  // the game on the drive isn't the first one's
    zips->queue.add({one});
    zips->run();
    CHECK(covers() == Found{"/1.png"});
}

// A cover can still be on its way when the list is cleared.
TEST(cleared_games_are_known_until_another_one_replaces_them) {
    for (const bool clearBoth : {false, true}) {
        Zips zips;
        const std::string folder = gbaFolder.substr(0, gbaFolder.size() - 1);
        using Found = std::vector<std::string>;
        const auto covers = [&] {
            Found found;
            for (const rb::Finished& one : zips->queue.finished_in(folder)) found.push_back(one.cover);
            return found;
        };
        Item one = gb_game(zips.http, 1), two = gb_game(zips.http, 2);
        one.rom.cover = "/1.png";
        two.rom.cover = "/2.png";
        two.replace = true;
        zips->queue.add({one});
        zips->run();
        zips->queue.clear_finished({"1"});
        CHECK(zips->queue.items().empty() && covers() == Found{"/1.png"});
        zips->run();
        zips->run();
        CHECK(covers() == Found{"/1.png"});
        const rb::Finished known = zips->queue.finished_in(folder).at(0);
        CHECK(known.id == "1" && known.name == "Tetra.gb" && known.origin == server);

        zips->queue.add({two});
        CHECK(covers().empty());
        zips->run();
        CHECK(zips->state("2") == State::Ready && covers() == Found{"/2.png"});
        if (clearBoth) {
            zips->queue.clear_finished({"2"});
            zips->run();
            CHECK(covers() == Found{"/2.png"});
        } else {
            zips->queue.remove("2");
            CHECK(covers().empty());  // the game on the drive isn't the first one's
        }
        CHECK(zips.drive() == (Drive{{tetraFile, tetra}}));
    }
}

// Its tracks have the names of a finished download that is being cleared.
TEST(finished_downloads_cleared_while_their_game_is_replaced) {
    for (const bool clear : {false, true}) {
        const std::string cue = "FILE \"Track 01.bin\" BINARY\n", folder = ownFolder + "segacd/";
        const std::string zip = zip_of({{"d.cue", cue}, {"Track 01.bin", "track"}});
        Zips world;
        world->queue.add({item_of(world.http, 1, "segacd", {{"Disc.zip", zip}})});
        world->run();
        Item again = item_of(world.http, 2, "segacd", {{"Disc.zip", zip}});
        again.replace = true;
        world->queue.add({again});
        world.http.onFetch = [&] {
            if (clear) world->queue.clear_finished({"1"});
            else world->queue.remove("1");
        };
        world->run();
        CHECK(world->state("2") == State::Ready && world->queue.items().size() == 1);
        CHECK(world.drive() == (Drive{{folder + "Disc.cue", cue}, {folder + "Track 01.bin", "track"}}));
    }
}

// Two finished ones, of which one still has its zip and an old file to be deleted, and a paused one.
TEST(clear_finished_with_a_fault_at_every_call) {
    struct Fault {
        bool power, done;
    };
    for (const Fault fault : {Fault{false, false}, Fault{true, false}, Fault{true, true}}) {
        bool over = false;
        int before = 0, cleared = 0;
        for (int at = 1; at < 200 && !over; ++at) {
            Zips world;
            world.put(tetraFile, oldGame);
            Item one = gb_game(world.http, 1), three = gb_game(world.http, 3, "Third");
            const Item two = item_of(world.http, 2, "snes", {{"Other.sfc", bytes(90, 4)}});
            one.replace = true;
            world->queue.add({one, two, three});
            world->queue.pause("3");
            world.files.before = [&](std::string_view call, const std::string& path) {
                if (call == "remove" && (path == tetraZip + ".part" || path == tetraFile + ".old")) world.files.failAt = world.files.calls + 1;
            };
            world->run();
            world.files.before = nullptr;
            const Drive done = {{tetraFile, tetra}, {ownFolder + "snes/Other.sfc", bytes(90, 4)}};
            CHECK(world->state("1") == State::Ready && world.has(tetraZip + ".part") && world.has(tetraFile + ".old"));

            world->queue.clear_finished({"1", "2"});
            world.files.lastCallDone = fault.done;
            (fault.power ? world.files.losePowerAt : world.files.failAt) = world.files.calls + at;
            const int last = world.files.calls + at;
            world->run();
            over = world.files.calls < last;
            world.files.failAt = 0;
            world.files.restart();
            if (fault.power) {
                world.restart();
                const size_t left = world->queue.items().size();
                CHECK(left == 3 || left == 1);
                (left == 3 ? before : cleared) += 1;
                CHECK(left == 1 || (world->state("1") == State::Ready && world->state("2") == State::Ready));
                world->queue.clear_finished({"1", "2"});
            }
            for (const Item& item : world->queue.items()) CHECK(item.id == "3" && item.state == State::Paused);
            world->run();
            world->run();
            CHECK(world.drive() == done);
            CHECK(world.restart().queue.items().size() == 1 && world->state("3") == State::Paused);
            CHECK(world.content(queueFile).find("Other.sfc") == std::string::npos);
            if (check::failed) return std::printf("  call %d, power %d, done %d\n", at, fault.power, fault.done), void();
        }
        CHECK(over && (!fault.power || (before > 0 && cleared > 3)));
    }
}

TEST_MAIN
