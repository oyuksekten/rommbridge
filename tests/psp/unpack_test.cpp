// Zips that are unpacked on a PSP: its folders, its endings, its space and its memory. The rest is in ../unpack_test.cpp.
#include "app_tools.hpp"
#include "rb/batch.hpp"
#include "rb/console.hpp"
#include "rb/places.hpp"
#include "zips.hpp"

#include <malloc.h>

#include <new>
#include <tuple>

// The memory that this thread takes while `on`. What stands for the memory stick isn't counted.
struct Counted {
    inline static thread_local bool on = false;
    inline static thread_local long long now = 0, most = 0;
    static void* take(std::size_t size) {
        void* const memory = std::malloc(size > 0 ? size : 1);
        if (on && memory) most = std::max(most, now += static_cast<long long>(malloc_usable_size(memory)));
        return memory;
    }
    static void give(void* memory) {
        if (on && memory) now -= static_cast<long long>(malloc_usable_size(memory));
        std::free(memory);
    }
};
// Not inlined, because the compiler warns when it sees free for memory from new.
[[gnu::noinline]] void* operator new(std::size_t size) {
    if (void* memory = Counted::take(size)) return memory;
    throw std::bad_alloc();
}
[[gnu::noinline]] void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return Counted::take(size); }
[[gnu::noinline]] void* operator new[](std::size_t size) { return operator new(size); }
[[gnu::noinline]] void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return Counted::take(size); }
[[gnu::noinline]] void operator delete(void* memory) noexcept { Counted::give(memory); }
[[gnu::noinline]] void operator delete(void* memory, std::size_t) noexcept { Counted::give(memory); }
[[gnu::noinline]] void operator delete(void* memory, const std::nothrow_t&) noexcept { Counted::give(memory); }
[[gnu::noinline]] void operator delete[](void* memory) noexcept { Counted::give(memory); }
[[gnu::noinline]] void operator delete[](void* memory, std::size_t) noexcept { Counted::give(memory); }
[[gnu::noinline]] void operator delete[](void* memory, const std::nothrow_t&) noexcept { Counted::give(memory); }

namespace {

using Strings = std::vector<std::string>;
using Drive = std::map<std::string, std::string>;

const std::string gba = "ms0:/ROMs/gba/", gameFile = gba + "Game.gba", zipFile = gba + "Game.zip";
const std::string alpha = bytes(700, 3), oldGame = "the old game";
const std::string noneText = "This zip has no game for this console.", severalText = "This zip has several games. Unpack it on a PC.";

std::string sha1_of(const std::string& content) {
    rb::Sha1 sha1;
    sha1.add(content.data(), content.size());
    const auto hash = sha1.done();
    return rb::hex(hash.data(), hash.size());
}

// The files as FAT32 has them: a name finds its file in any case of its letters. Not counted as memory.
class Stick32 final : public rb::Files {
public:
    explicit Stick32(MemoryFiles& files) : files_(files) {}
    template <typename Call>
    static auto apart(Call call) {
        const struct Pause {
            const bool before = std::exchange(Counted::on, false);
            ~Pause() { Counted::on = before; }
        } pause;
        return call();
    }
    using R = rb::FileResult;
    using S = const std::string&;
    bool exists(S p) override { return apart([&] { return files_.exists(own(p)); }); }
    R size(S p, uint64_t& b) override { return apart([&] { return files_.size(own(p), b); }); }
    R read(S p, uint64_t o, char* d, size_t n, size_t& g) override { return apart([&] { return files_.read(own(p), o, d, n, g); }); }
    bool write_atomic(S p, std::string_view c) override { return apart([&] { return files_.write_atomic(own(p), c); }); }
    bool append(S p, std::string_view d) override { return apart([&] { return files_.append(own(p), d); }); }
    bool append_at(S p, uint64_t o, std::string_view d) override { return apart([&] { return files_.append_at(own(p), o, d); }); }
    bool flush(S p) override { return apart([&] { return files_.flush(own(p)); }); }
    void drop() override { apart([&] { files_.drop(); }); }
    bool rename(S f, S t) override { return apart([&] { return files_.rename(own(f), own(t)); }); }
    bool remove(S p) override { return apart([&] { return files_.remove(own(p)); }); }
    bool remove_folder(S p) override { return apart([&] { return files_.remove_folder(p); }); }
    R free_bytes(S p, uint64_t& b) override { return apart([&] { return files_.free_bytes(p, b); }); }
    R list(S p, std::vector<std::string>& n) override { return apart([&] { return files_.list(p, n); }); }

private:
    // The path with the case that its file has on the stick.
    std::string own(const std::string& path) const {
        for (const auto& [there, file] : files_.files)
            if (rb::same_text(there, path)) return there;
        return path;
    }
    MemoryFiles& files_;
};

// As the app makes it for a zip on the server.
Item item_of(FakeHttp& http, int id, const std::string& slug, const std::string& name, const std::string& content) {
    Item item;
    item.id = std::to_string(id);
    item.rom = {id, "Alpha", slug, "", {{id * 10, name, "", "game", content.size(), "2026", "", "", false}}};
    item.place = rb::place(item.rom, {});
    CHECK(item.place.refused.empty() && item.place.files.size() == 1);
    http.served[address(item)].content = content;
    return item;
}

struct Psp {
    MemoryFiles files;
    Stick32 stick{files};
    FakeHttp http;
    uint64_t clock = 1000;
    Strings log;
    std::unique_ptr<Console> console;

    Psp() { restart(); }
    // Zips are never kept on a PSP, so nothing is given that says so.
    Console& restart(uint64_t saveEvery = 100) {
        console.reset();
        console = std::make_unique<Console>(stick, http, clock, saveEvery, "app",
                                            rb::Unpacking{.log = [this](const char* what, long long) { log.push_back(what); }});
        return *console;
    }
    Console* operator->() { return console.get(); }
    void put(const std::string& path, const std::string& content) { files.files[path] = {content, content.size(), true}; }
    // Everything on the stick but the app's own files.
    Drive drive() const {
        Drive found;
        for (const auto& [path, file] : files.files)
            if (!path.starts_with(data)) found[path] = file.data;
        return found;
    }
    // Downloads it. The reason why it needs attention, "ready", or its state's number.
    std::string get(const Item& item) {
        console->queue.add({item});
        console->run();
        const State state = console->state(item.id);
        return state == State::NeedsAttention ? console->reason(item.id) : state == State::Ready ? "ready" : std::to_string(static_cast<int>(state));
    }
};

}  // namespace

TEST(a_zip_becomes_a_game) {
    Psp psp;
    CHECK(psp.get(item_of(psp.http, 1, "gba", "Game.zip", zip_of({{"inner name.gba", alpha}, {"readme.txt", "text"}}))) == "ready");
    CHECK(psp.drive() == (Drive{{gameFile, alpha}}));
    CHECK(psp->item("1").total == alpha.size() && !psp->item("1").sizeOnly);
}

TEST(only_the_endings_of_the_psps_table) {
    const std::vector<std::tuple<std::string, std::vector<Zipped>, std::string>> table = {
        {"gba", {{"a.nds", alpha}}, noneText},
        {"gba", {{"a.gb", alpha}}, noneText},
        {"gba", {{"a.gba", alpha}, {"b.GBA", alpha}}, severalText},
        {"gba", {{"../../PSP/GAME/a.GBA", alpha}}, "ms0:/ROMs/gba/Game.gba"},
        {"gbc", {{"a.gb", alpha}}, "ms0:/ROMs/gbc/Game.gb"},
        {"famicom", {{"a.unf", alpha}}, "ms0:/ROMs/famicom/Game.unf"},
        {"snes", {{"a.swc", alpha}}, noneText},
        {"genesis", {{"a.smd", alpha}, {"b.32x", alpha}}, "ms0:/ROMs/genesis/Game.smd"},
        {"tg16", {{"a.cue", "FILE \"a.bin\" BINARY\n"}, {"a.bin", alpha}}, noneText},
    };
    for (const auto& [slug, files, wanted] : table) {
        Psp psp;
        const std::string zip = zip_of(files), found = psp.get(item_of(psp.http, 1, slug, "Game.zip", zip));
        const bool good = wanted.starts_with("ms0:");
        if (found != (good ? "ready" : wanted)) std::printf("  %s: %s\n", slug.c_str(), found.c_str());
        CHECK(found == (good ? "ready" : wanted));
        CHECK(psp.drive() == (good ? Drive{{wanted, alpha}} : Drive{{"ms0:/ROMs/" + slug + "/Game.zip.part", zip}}));
    }
}

// The zip's own CRC-32 decides. RomM's hash can be of the largest file in it, of the zip or of an older one: no game is
// refused for it, and only the log says that it isn't the largest file's.
TEST(romms_hash_never_refuses_a_whole_zip) {
    const std::string notes = bytes(900, 1), zip = zip_of({{"a.gba", alpha}, {"notes.txt", notes}}), alone = zip_of({{"a.gba", alpha}});
    const std::vector<std::tuple<std::string, std::string, size_t>> table = {
        {alone, sha1_of(alpha), 0}, {alone, sha1_of(alone), 1}, {alone, std::string(40, 'a'), 1}, {alone, "", 0},
        {zip, sha1_of(notes), 0},   {zip, sha1_of(zip), 0},
    };
    for (const auto& [content, sha1, lines] : table) {
        Psp psp;
        Item item = item_of(psp.http, 1, "gba", "Game.zip", content);
        item.place.files[0].first.sha1 = sha1;
        CHECK(psp.get(item) == "ready" && psp.drive() == (Drive{{gameFile, alpha}}));
        CHECK(static_cast<size_t>(std::ranges::count(psp.log, "CRC right but not RomM's hash, unpacked files:")) == lines);
    }
}

TEST(a_damaged_zip_or_one_that_lies_about_its_size) {
    // Whatever RomM's hash says. A game that is larger than the zip says is never written further than that.
    const std::vector<Zipped> table = {{"a.gba", alpha, 8, false, true}, {"a.gba", std::string(1 << 20, 'x'), 8, false, false, 1000}};
    for (const Zipped& file : table) {
        Psp psp;
        const std::string zip = zip_of({file});
        Item item = item_of(psp.http, 1, "gba", "Game.zip", zip);
        item.place.files[0].first.sha1 = sha1_of(zip);
        psp.files.before = [&](std::string_view, const std::string&) {
            const auto part = psp.files.files.find(gameFile + ".part");
            CHECK(part == psp.files.files.end() || part->second.data.size() <= 1000);
        };
        CHECK(psp.get(item) == "This zip is damaged on the server" && psp.http.fetches.size() == 2 && psp.drive().empty());
    }
}

// FAT32's largest file is one byte smaller than 4 GiB.
TEST(a_file_too_large_for_the_stick_is_refused_before_it_is_written) {
    for (const auto& [stated, wanted] : std::vector<std::pair<uint64_t, std::string>>{
             {0x100000000, "This zip holds more than 4 GB. Unpack it on a PC."}, {0xffffffff, "This zip is damaged on the server"}}) {
        Psp psp;
        const std::string zip = zip_of({{"a.gba", alpha, 8, false, false, stated}});
        bool written = false;
        psp.files.before = [&](std::string_view call, const std::string& path) {
            written = written || (call == "append" && path == gameFile + ".part");
        };
        CHECK(psp.get(item_of(psp.http, 1, "gba", "Game.zip", zip)) == wanted && written == (stated == 0xffffffff));
    }
}

// ---- Space

TEST(a_batch_counts_three_times_a_zips_size) {
    const auto rom = [](int id, const std::string& ending) {
        const std::string name = "Game " + std::to_string(id);
        return rb::Rom{id, name, "gba", "", {{id * 10, name + ending, "", "game", 100, "", "", "", false}}};
    };
    const auto names = [](const std::vector<rb::Rom>& roms) {
        Strings all;
        for (const rb::Rom& one : roms) all.push_back(one.name);
        return all;
    };
    const auto plan = [&](uint64_t space, const std::vector<rb::Rom>& roms, const std::vector<Item>& queued = {}) {
        MemoryFiles files;
        files.space = rb::spareBytes + space;
        return rb::plan_batch(roms, {}, files, queued, false);
    };
    CHECK(plan(299, {rom(1, ".zip")}).start.empty() && plan(299, {rom(1, ".zip")}).noSpace.size() == 1);
    rb::BatchPlan both = plan(400, {rom(1, ".zip"), rom(2, ".zip"), rom(3, ".gba")});
    CHECK(both.start.size() == 2 && names(both.noSpace) == Strings{"Game 2"});
    // What the player reads is what is downloaded.
    CHECK(both.bytes == 200 && both.start.at(0).total == 100);
    CHECK(plan(100, {rom(3, ".gba")}).start.size() == 1);

    // One in the queue keeps the space for its game too, also when it is downloaded already.
    Item queued = both.start.at(0);
    for (const auto& [state, done, needed] : std::vector<std::tuple<State, uint64_t, uint64_t>>{
             {State::Waiting, 0, 300}, {State::Downloading, 60, 240}, {State::Unpacking, 100, 200}, {State::Ready, 100, 0}}) {
        queued.state = state;
        queued.done = done;
        CHECK(plan(needed + 100, {rom(3, ".gba")}, {queued}).start.size() == 1);
        CHECK(plan(needed + 99, {rom(3, ".gba")}, {queued}).noSpace.size() == 1);
    }
    // Its own failed download gives back only what is there of it.
    queued.state = State::NeedsAttention;
    queued.done = 60;
    CHECK(plan(240, {rom(1, ".zip")}, {queued}).start.size() == 1 && plan(239, {rom(1, ".zip")}, {queued}).noSpace.size() == 1);
}

TEST(too_little_space_for_the_game) {
    Psp psp;
    const std::string large(5000, 'x'), zip = zip_of({{"a.gba", large}});
    const Item item = item_of(psp.http, 1, "gba", "Game.zip", zip);
    // Enough for the zip and the app's own files, and with the 64 MB for the game too.
    psp.files.space = rb::spareBytes + 4000;
    bool wrote = false;
    psp.files.before = [&](std::string_view, const std::string& path) { wrote = wrote || (path == gameFile + ".part" && psp.files.files.contains(path)); };
    CHECK(psp.get(item) == "Not enough space" && !wrote);
    CHECK(psp.drive() == (Drive{{zipFile + ".part", zip}}));
    psp.files.space += 5000;
    psp->queue.resume("1");
    psp->run();
    CHECK(psp->state("1") == State::Ready && psp.http.fetches.size() == 1 && psp.drive() == (Drive{{gameFile, large}}));
}

// ---- Memory

TEST(a_large_game_needs_little_memory) {
    const std::string large = bytes(32 << 20, 9);
    Psp psp;
    psp.restart(1 << 20);
    psp.http.chunk = 1 << 20;
    const Item item = item_of(psp.http, 1, "gba", "Game.zip", zip_of({{"a.gba", large}}));
    psp->queue.add({item});
    psp.files.before = [&](std::string_view, const std::string& path) {
        if (psp->state("1") == State::Unpacking && path == zipFile + ".part") psp->stop = true;
    };
    psp->run();
    CHECK(psp->state("1") == State::Waiting && psp.http.fetches.size() == 1);
    // Only the unpacking is left to do, and is counted.
    psp->stop = false;
    psp.files.before = nullptr;
    Counted::now = Counted::most = 0;
    Counted::on = true;
    psp->run();
    Counted::on = false;
    CHECK(psp->state("1") == State::Ready && psp.http.fetches.size() == 1 && psp.drive() == (Drive{{gameFile, large}}));
    if (Counted::most >= 1 << 20) std::printf("  %lld bytes\n", Counted::most);
    CHECK(Counted::most > 1 << 16 && Counted::most < 1 << 20);
}

// ---- Which games are there

TEST(a_game_from_a_zip_is_on_this_psp) {
    Psp psp;
    const Item item = item_of(psp.http, 1, "gba", "Game.zip", zip_of({{"inner name.GBA", alpha}}));
    const auto plan = [&](const std::string& onServer) {
        rb::Rom rom = item.rom;
        rom.files[0].name = onServer;
        return rb::plan_batch({rom}, {}, psp.files, {}, false);
    };
    CHECK(plan("Game.zip").start.size() == 1);
    CHECK(psp.get(item) == "ready" && psp.drive() == (Drive{{gameFile, alpha}}));
    for (const char* name : {"Game.zip", "GAME.ZIP", "game.gba"}) CHECK(plan(name).existing.size() == 1 && plan(name).start.empty());
    CHECK(plan("Game 2.zip").start.size() == 1);
}

TEST(a_game_with_other_capitals_is_the_same_file) {
    for (const bool replace : {false, true}) {
        Psp psp;
        Item item = item_of(psp.http, 1, "gba", "Game.zip", zip_of({{"a.gba", alpha}}));
        item.replace = replace;
        psp.put(gba + "GAME.GBA", oldGame);
        CHECK(psp.get(item) == (replace ? "ready" : "Already on this PSP"));
        if (replace) CHECK(psp.drive().size() == 1 && psp.drive().begin()->second == alpha);
        else CHECK(psp.drive().at(gba + "GAME.GBA") == oldGame && !psp.files.files.contains(gameFile));
    }
    // Two in the queue: the second one waits for the player, and never writes over the first.
    Psp psp;
    psp->queue.add({item_of(psp.http, 1, "gba", "Game.zip", zip_of({{"a.gba", alpha}})), item_of(psp.http, 2, "gba", "GAME.gba", "another")});
    psp->run();
    CHECK(psp->state("1") == State::Ready && psp->reason("2") == "Another game in the queue has the same file name");
    CHECK(psp.drive() == (Drive{{gameFile, alpha}}));
}

// ---- Through the app

TEST(the_app_never_keeps_a_zip) {
    // Also when a file says so, and when that one can't be read.
    for (const bool unreadable : {false, true}) {
        Ps3 psp;
        const std::string keepFile = data + "/keep-zips.txt", zip = zip_of({{"inner name.gba", alpha}});
        psp.files.files[keepFile] = {"keep\n", 5, true};
        bool used = false;
        psp.files.before = [&](std::string_view, const std::string& path) {
            used = used || path == keepFile;
            if (unreadable && path == keepFile) psp.files.failAt = psp.files.calls + 1;
        };
        psp.site.platforms = R"([{"id":7,"slug":"gba","name":"Game Boy Advance","rom_count":1}])";
        psp.site.games = {{11, "Alpha", "gba", {{111, "Game.zip", zip.size()}}}};
        psp.serve_as(psp.site.games[0], zip);
        psp.start().open_settings();
        CHECK(!has(all_text(psp.view()), "zips") && psp.view().rows.size() == 6);
        psp.start().open_platform("Game Boy Advance").press(Key::Ok);
        CHECK(row(psp.view(), "Download").text == "Download");
        psp.press(Key::Ok).download().download();
        CHECK(psp.view().title == "Downloads" && psp.view().rows.at(0).note.starts_with("Ready"));
        CHECK(psp.files.files.contains(gameFile) && !psp.files.files.contains(zipFile) && !psp.files.files.contains(zipFile + ".part"));
        // The library knows the game again by the name of the zip.
        psp.start().open_platform("Game Boy Advance").press(Key::Ok);
        CHECK(row(psp.view(), "Download").text == "Download again");
        psp.app->stop();
        psp.settle();
        CHECK(!used && psp.files.files.at(keepFile).data == "keep\n");
    }
}

// ---- Interruptions

TEST(power_loss_everywhere) {
    const std::string zip = zip_of({{"inner name.gba", alpha}});
    for (const bool replace : {false, true}) {
        // One zip on its way. The game's name only ever has a whole game, the old one or the new one.
        struct Way : Psp {
            Item item;
            bool good = true;
            Way(const std::string& zip, bool replace) : item(item_of(http, 1, "gba", "Game.zip", zip)) {
                item.replace = replace;
                if (replace) put(gameFile, oldGame);
                http.chunk = 200;
                files.before = [this, replace](std::string_view, const std::string&) { look(replace); };
            }
            void look(bool replace) {
                const auto game = files.files.find(gameFile);
                if (game != files.files.end() && game->second.data != alpha && !(replace && game->second.data == oldGame)) good = false;
            }
            void run() {
                if (console->queue.items().empty()) console->queue.add({item});
                console->run();
            }
        };
        int calls = 0;
        {
            Way way(zip, replace);
            way.run();
            CHECK(way.good && way->state("1") == State::Ready && way.drive() == (Drive{{gameFile, alpha}}));
            calls = way.files.calls;
        }
        CHECK(calls > 40);
        for (const bool done : {false, true})
            for (const uint64_t kept : {0ull, 17ull, ~0ull})
                for (int at = 1; at <= calls; ++at) {
                    Way way(zip, replace);
                    way.files.losePowerAt = at;
                    way.files.lastCallDone = done;
                    way.files.unflushedKept = kept;
                    way.files.newFilesVanish = kept == 0;
                    way.run();
                    way.files.restart();
                    way.look(replace);
                    const auto game = way.drive().contains(gameFile) ? way.drive().at(gameFile) : "";
                    way.restart();
                    if (!way->queue.items().empty() && way->state("1") == State::Ready) CHECK(game == alpha);
                    for (int i = 0; i < 4; ++i) way.run();
                    if (way.good && way->state("1") == State::Ready && way.drive() == (Drive{{gameFile, alpha}})) continue;
                    std::printf("  replace %d: call %d of %d, done %d, kept %llu: %s\n", replace, at, calls, done,
                                static_cast<unsigned long long>(kept), way->reason("1").c_str());
                    CHECK(false);
                    return;
                }
    }
}

TEST_MAIN
