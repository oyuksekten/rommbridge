// The queue of a PSP Go: the app on its own storage, and games on a stick that is taken out, put back or exchanged.
#include "games.hpp"
#include "rb/room.hpp"
#include "stick_files.hpp"
#include "zips.hpp"

namespace {

struct Go {
    const std::string before = rb::data_folder();
    Psp psp;
    FakeHttp http;
    uint64_t clock = 1000;
    std::unique_ptr<Console> console;
    std::vector<std::string> marked;  // games that needed attention at some time

    Go() {
        rb::set_data_folder("ef0:/PSP/GAME/ROMMBRIDGE/data");
        psp.disk.put(rb::data_folder() + "/install-id.txt", std::string(32, 'a'));
        start();
    }
    ~Go() {
        console = nullptr;
        rb::set_data_folder(before);
    }
    void start() { console = std::make_unique<Console>(*psp.files, http, clock); }
    void seconds(int count) {
        for (int i = 0; i < count; ++i) {
            console->run();
            ++clock;
            for (const Item& item : console->queue.items())
                if (item.state == State::NeedsAttention) marked.push_back(item.reason);
        }
    }
    bool waits(const std::string& id) const { return console->state(id) == State::Waiting && console->reason(id) == awayText; }
    // On the call with this number the stick goes.
    void eject_at(int at) {
        psp.disk.calls = 0;
        psp.disk.before = [this, at, done = false](std::string_view) mutable {
            if (done || psp.disk.calls < at) return;
            done = true;
            psp.disk.eject();
        };
    }
    bool out() const { return !psp.disk.has("ms0:"); }
};
Item one_file(FakeHttp& http, int id, const std::string& folder) {
    return game(http, id, {{"g" + std::to_string(id) + ".sfc", bytes(330, id)}}, folder);
}

}  // namespace

TEST(games_on_the_other_drive_wait_for_it) {
    Go go;
    go.psp.disk.eject();
    go.console->queue.add({one_file(go.http, 1, games), one_file(go.http, 2, "ef0:/ROMs/snes/"), one_file(go.http, 3, games)});
    go.seconds(2);
    CHECK(go.waits("1") && go.waits("3") && go.console->state("2") == State::Ready && go.http.fetches.size() == 1);
    const int calls = go.psp.disk.calls, waited = go.console->waited;
    go.seconds(600);
    CHECK(go.waits("1") && go.waits("3") && go.psp.disk.calls - calls <= 600 * 2 && go.console->waited == waited);
    go.console->queue.pause("3");
    go.seconds(1);
    CHECK(go.console->state("3") == State::Paused && go.console->reason("3").empty());
    go.psp.disk.insert();
    go.seconds(2);
    CHECK(go.console->state("1") == State::Ready && go.psp.disk.content(games + "g1.sfc") == bytes(330, 1) && go.marked.empty());
}

// Back while another game is downloaded: the text goes at once.
TEST(the_other_drive_is_back_during_another_download) {
    Go go;
    go.psp.disk.eject();
    go.console->queue.add({one_file(go.http, 1, games), one_file(go.http, 2, "ef0:/ROMs/snes/")});
    go.http.onChunk = [&](size_t sent) {
        if (go.http.fetches.size() > 1) return;
        ++go.clock;
        if (sent == 80) CHECK(go.waits("1"));
        if (sent == 80) go.psp.disk.insert();
        if (sent == 200) CHECK(go.console->state("1") == State::Waiting && go.console->reason("1").empty());
    };
    go.console->run();
    CHECK(go.console->all_ready());
}

namespace {

// Three kinds of games: with two files, in a zip, and one that needs the space of a ticked one.
struct Kind {
    Item item;
    std::vector<std::pair<std::string, std::string>> right;  // the files in the end
};
Kind add_kind(Go& go, int kind) {
    Kind made;
    if (kind == 0) {
        made.item = game(go.http, 1, {{"a.bin", bytes(330, 1)}, {"a.cue", cueText}}, games);
        made.right = {{games + "a.bin", bytes(330, 1)}, {games + "a.cue", cueText}};
    } else {
        const std::string content = bytes(300, 7);
        made.item = game(go.http, 1, {{"a.zip", zip_of({{"a.sfc", content}})}}, games);
        made.item.place.files[0].second.gameFolder = games.substr(0, games.size() - 1);
        made.right = {{games + "a.sfc", content}};
    }
    go.console->queue.add({made.item});
    return made;
}

}  // namespace

TEST(the_other_drive_is_out_at_each_call) {
    for (const int kind : {0, 1}) {
        int calls = 0, wrong = 0;
        for (int at = 0; at <= calls; ++at) {
            Go go;
            const Kind made = add_kind(go, kind);
            go.psp.disk.calls = 0;
            if (at > 0) go.eject_at(at);
            go.seconds(4);
            if (at == 0) calls = go.psp.disk.calls;
            bool right = go.console->state("1") == State::Ready || go.waits("1");
            if (go.out()) go.psp.disk.insert();
            go.seconds(4);
            for (const auto& [path, content] : made.right) right = right && go.psp.disk.content(path) == content;
            if (right && go.console->all_ready() && go.marked.empty()) continue;
            if (++wrong < 5)
                std::printf("  kind %d, call %d: %d '%s'\n", kind, at, static_cast<int>(go.console->state("1")),
                            go.console->reason("1").c_str());
        }
        CHECK(wrong == 0 && calls > 50);
    }
}

// Nobody can tell the sticks apart. The other one has files with the same names and sizes, and the game may only be Ready when
// it is right on the stick that is there.
TEST(another_stick_in_the_other_drive_never_makes_a_wrong_game_ready) {
    for (const int kind : {0, 1})
        for (const bool named : {false, true}) {  // under the .part or the final name
            int calls = 0, wrong = 0;
            for (int at = 0; at <= calls; ++at) {
                Go go;
                const Kind made = add_kind(go, kind);
                go.psp.disk.calls = 0;
                if (at > 0) go.eject_at(at);
                go.seconds(2);
                if (at == 0) calls = go.psp.disk.calls;
                if (at == 0 || !go.out() || go.console->state("1") == State::Ready) continue;
                go.psp.disk.insert("other");
                for (const auto& [path, content] : made.right)
                    go.psp.disk.put(path + (named ? "" : ".part"), std::string(content.size(), 'x'));
                go.seconds(5);
                bool whole = true, kept = true;
                for (const auto& [path, content] : made.right) {
                    whole = whole && go.psp.disk.content(path) == content;
                    kept = kept && go.psp.disk.content(path) == std::string(content.size(), 'x');
                }
                // A game that the other stick had stays as it is.
                if ((go.console->state("1") != State::Ready || whole) && (!named || kept)) continue;
                if (++wrong < 5)
                    std::printf("  kind %d, named %d, call %d: %d '%s'\n", kind, named, at, static_cast<int>(go.console->state("1")),
                                go.console->reason("1").c_str());
            }
            CHECK(wrong == 0 && calls > 50);
        }
}

// So fast that only the call that failed tells it: the first rename of the game's files.
TEST(another_stick_in_the_other_drive_during_a_rename) {
    Go go;
    const std::string part = games + "g1.sfc.part";
    go.console->queue.add({one_file(go.http, 1, games)});
    bool out = false, other = false;
    go.psp.disk.before = [&](std::string_view call) {
        if (out && !std::exchange(other, true)) {
            go.psp.disk.insert("other");
            go.psp.disk.put(part, std::string(330, 'x'));
        }
        bool saves = false;
        for (const auto& entry : std::filesystem::directory_iterator(go.psp.disk.real(rb::data_folder())))
            saves = saves || entry.path().extension() == ".tmp" || entry.path().extension() == ".new";
        if (call != "rename" || saves || out || !go.psp.disk.has(part)) return;
        out = true;
        go.psp.disk.eject();
    };
    go.seconds(10);
    CHECK(other);
    CHECK(go.console->state("1") != State::Ready && !go.psp.disk.has(games + "g1.sfc"));
}

namespace {

const std::string firstGame = "ms0:/ISO/first.iso", secondGame = "ms0:/ISO/second.iso";

// Two games on the stick, of which the first is ticked. The stick is full until that one is gone.
struct Ticked : Go {
    std::vector<rb::Deletion> ticked;
    std::function<void()> atCall;

    Ticked() {
        psp.disk.put(firstGame, an_iso("ULUS-00001", 50'000));
        psp.disk.put(secondGame, an_iso("ULUS-00002", 50'000));
        rb::Stick stick(*psp.files);
        const std::atomic<bool> never = false;
        CHECK(stick.scan({{}, "ms0:"}, never) && stick.games().size() == 2);
        for (const rb::Installed& one : stick.games())
            if (one.path == firstGame) ticked.push_back(rb::deletion_of(one));
        psp.disk.before = [this](std::string_view call) {
            if (call == "free_bytes") {
                // The other drive has enough.
                const bool full = (psp.disk.has(firstGame) || out()) && console->state("2") != State::Downloading;
                psp.disk.space = rb::spareBytes + (full ? 100 : 60'000);
            }
            if (atCall) atCall();
        };
        psp.disk.calls = 0;
    }
    void add(bool second) {
        std::vector<Item> items = {one_file(http, 1, games)};
        if (second) items.push_back(one_file(http, 2, "ef0:/ROMs/snes/"));
        console->queue.add(items, ticked);
    }
    // The stick comes back while the second one arrives.
    void insert_during_second() {
        http.onChunk = [this](size_t sent) {
            if (http.fetches.back().url.find("g2.sfc") == std::string::npos) return;
            ++clock;
            if (sent >= 200 && out()) psp.disk.insert();
        };
    }
    bool started() const {
        const std::string record = psp.disk.content(rb::data_folder() + "/queue.tsv");
        return record.find("first.iso") != std::string::npos && record.find("\tstarted\t") != std::string::npos;
    }
    bool right() const {
        return marked.empty() && console->all_ready() && !psp.disk.has(firstGame) && psp.disk.has(secondGame) &&
               psp.disk.content(games + "g1.sfc") == bytes(330, 1) && console->queue.deletions().empty();
    }
};

}  // namespace

// Half renamed: what has its final name is read before it goes, because it could be another stick's.
TEST(a_removal_while_a_file_is_read_again) {
    Go go;
    const std::string big = bytes(3'000'000, 5);
    go.console->queue.add({game(go.http, 1, {{"big.sfc", big}, {"small.sfc", bytes(330, 1)}}, games)});
    go.http.chunk = 1'000'000;
    bool out = false;
    int reads = 0;
    go.psp.disk.before = [&](std::string_view call) {
        if (!out && go.psp.disk.has(games + "big.sfc")) {
            out = true;
            go.psp.disk.eject();
        } else if (out && !go.out() && call == "read" && ++reads == 8) {
            go.console->queue.remove("1");
        }
    };
    go.seconds(1);
    CHECK(out && go.waits("1") && go.http.fetches.size() == 2);
    go.psp.disk.insert();
    go.seconds(3);
    CHECK(reads > 8 && go.console->queue.items().empty() && !go.psp.disk.has(games + "big.sfc") && !go.psp.disk.has(games + "big.sfc.part"));
    CHECK(!go.psp.disk.has(games + "small.sfc") && !go.psp.disk.has(games + "small.sfc.part"));
}

TEST(a_ticked_game_on_the_other_drive) {
    for (const bool second : {false, true}) {
        std::vector<int> outs = {0};  // the calls at which the stick goes; first a run in which it stays
        int wrong = 0;
        for (size_t run = 0; run < outs.size(); ++run) {
            const int at = outs[run];
            Ticked go;
            go.add(second);
            if (second) go.insert_during_second();
            go.atCall = [&, done = false]() mutable {
                // With a second game only while the deletion is on record: the rest is the same.
                if (at == 0 && go.clock < 1003 && (!second || go.started())) outs.push_back(go.psp.disk.calls);
                if (at == 0 || done || go.psp.disk.calls < at) return;
                done = true;
                go.psp.disk.eject();
            };
            go.seconds(3);
            const bool waited = go.console->state("1") == State::Ready || go.waits("1");
            if (go.out()) go.psp.disk.insert();
            go.seconds(5);
            if (waited && go.right()) continue;
            if (++wrong < 5)
                std::printf("  second %d, call %d: %d '%s'\n", second, at, static_cast<int>(go.console->state("1")),
                            go.console->reason("1").c_str());
        }
        CHECK(wrong == 0 && outs.size() > (second ? 10 : 50));
    }
}

// The app starts with a deletion that was started, and without the stick.
TEST(a_started_deletion_and_a_start_without_the_stick) {
    Ticked go;
    go.add(true);
    go.insert_during_second();
    go.atCall = [&] {
        if (!go.out() && go.started()) go.psp.disk.eject();
        if (go.out()) go.console->stop = true;
    };
    go.seconds(1);
    CHECK(go.out() && go.started());
    go.atCall = {};
    go.psp.restart();
    go.start();
    go.clock += 60;
    go.seconds(1);
    CHECK(!go.out() && go.right() && go.console->waited == 0);  // in the same run, and at once
}

// Out and back before the queue looks: only the failed calls tell it. A game that couldn't be deleted is ticked as before, and
// then the item can say that there isn't enough space. It is never left started, so resuming always works.
TEST(a_ticked_game_and_the_stick_out_for_a_moment) {
    std::vector<int> outs = {0};
    int wrong = 0;
    for (size_t run = 0; run < outs.size(); ++run)
        for (const int length : {1, 2, 3, 4}) {
            const int at = outs[run];
            Ticked go;
            go.add(false);
            go.atCall = [&, done = false]() mutable {
                const int call = go.psp.disk.calls;
                if (at == 0 && length == 1 && (go.started() || go.psp.disk.has(firstGame))) outs.push_back(call);
                if (go.out() && call >= at + length) go.psp.disk.insert();
                if (at == 0 || done || call < at) return;
                done = true;
                go.psp.disk.eject();
            };
            bool left = false;
            for (int i = 0; i < 8; ++i) {
                go.seconds(1);
                left = left || (go.console->state("1") == State::NeedsAttention && go.started());
            }
            if (go.console->reason("1") == "Not enough space" && go.psp.disk.has(firstGame) && !go.started() &&
                go.console->queue.deletions().size() == 1) {
                go.console->queue.resume("1");
                go.marked.clear();
                go.seconds(8);
            }
            if (!left && go.right()) continue;
            if (++wrong < 5)
                std::printf("  call %d, length %d: %d '%s'\n", at, length, static_cast<int>(go.console->state("1")),
                            go.console->reason("1").c_str());
        }
    CHECK(wrong == 0 && outs.size() > 10);
}

// A pause or removal while a file is read again after the stick was out.
TEST(reading_a_file_again_can_be_paused_and_removed) {
    for (const int how : {0, 1, 2}) {  // pause, pause all, remove
        Go go;
        const std::string big = bytes(3'000'000, 5);
        go.console->queue.add({game(go.http, 1, {{"big.sfc", big}}, games)});
        go.http.chunk = 1'000'000;
        bool out = false, pressed = false;
        int reads = 0;
        go.psp.disk.before = [&](std::string_view call) {
            // Out at the renaming, when the file has been checked.
            const std::string record = go.psp.disk.content(rb::data_folder() + "/queue.tsv");
            if (!out && call == "rename" && go.psp.disk.has(games + "big.sfc.part") && record.find("placing") != std::string::npos &&
                !go.psp.disk.has(rb::data_folder() + "/queue.tsv.tmp") && !go.psp.disk.has(rb::data_folder() + "/queue.tsv.new")) {
                out = true;
                go.psp.disk.eject();
                return;
            }
            if (!out || go.out() || call != "read") return;
            if (++reads != 8) return;
            pressed = true;
            if (how == 0) go.console->queue.pause("1");
            if (how == 1) go.console->queue.pause_all();
            if (how == 2) go.console->queue.remove("1");
        };
        go.seconds(1);
        CHECK(out && go.out() && go.waits("1"));
        go.psp.disk.insert();
        go.seconds(3);
        CHECK(pressed && reads < 8 + 20 && !go.psp.disk.has(games + "big.sfc"));
        if (how == 2) {
            CHECK(go.console->queue.items().empty() && !go.psp.disk.has(games + "big.sfc.part"));
            continue;
        }
        CHECK(go.console->state("1") == State::Paused && go.psp.disk.has(games + "big.sfc.part"));
        if (how == 0) go.console->queue.resume("1");
        else go.console->queue.resume_all();
        go.seconds(3);
        CHECK(go.console->all_ready() && go.psp.disk.content(games + "big.sfc") == big && go.http.fetches.size() == 1);
    }
}

TEST_MAIN
