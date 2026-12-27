// An interrupted download on a PSP goes on from its record. A PSP can't make a file shorter, so the .part file can have more
// bytes than that, and they stay until they are written over. Here they are always wrong ones.
#include "games.hpp"
#include "rb/batch.hpp"
#include "rb/room.hpp"
#include "stick_files.hpp"
#include "zips.hpp"

#include <set>

namespace {

constexpr uint64_t KB = 1 << 10, MB = 1 << 20;
const std::string part = games + "a.bin.part";

// One game whose download was stopped at its record, and then has more bytes behind that.
struct Interrupted {
    Psp psp;
    FakeHttp http;
    uint64_t clock = 1000;
    const uint64_t saveEvery;
    std::string content;
    Item item;
    std::unique_ptr<Console> console;
    std::vector<std::pair<std::string, long long>> log;
    std::set<std::string> attention;  // the reasons that the player saw at some time

    Interrupted(size_t size, uint64_t record, uint64_t more, uint64_t save = 100 * MB, size_t chunk = 40'000)
        : saveEvery(save), content(bytes(size, 1)), item(game(http, 1, {{"a.bin", content}}, games)) {
        psp.disk.put(data + "/install-id.txt", std::string(32, 'a'));
        http.chunk = chunk;
        start();
        console->queue.add({item});
        stop_at(record);
        CHECK(psp.disk.content(part) == content.substr(0, record) && console->item("1").done == record);
        longer(record, more);
    }
    void start() {
        console = std::make_unique<Console>(*psp.files, http, clock, saveEvery, "app",
                                            rb::Unpacking{.log = [this](const char* what, long long value) { log.emplace_back(what, value); }});
    }
    void restart() {
        console = nullptr;
        psp.restart();
        clock += 60;
        start();
    }
    // Stops the app's downloads after so many bytes of a request.
    void stop_at(uint64_t sent) {
        http.onChunk = [this, sent](size_t now) {
            if (now >= sent) console->stop = true;
        };
        console->run();
        http.onChunk = {};
        console->stop = false;
    }
    void longer(uint64_t record, uint64_t more) { psp.disk.put(part, content.substr(0, record) + std::string(more, 'x')); }
    void seconds(int count) {
        for (int i = 0; i < count; ++i) {
            console->run();
            ++clock;
            for (const Item& one : console->queue.items())
                if (one.state == State::NeedsAttention) attention.insert(one.reason);
        }
    }
    bool finished() const {
        return console->all_ready() && psp.disk.content(games + "a.bin") == content && !psp.disk.has(part) && attention.empty();
    }
    // Under the game's name there is nothing or all of it.
    bool name_is_right() const {
        const std::string there = psp.disk.content(games + "a.bin");
        return there == "nothing there" || there == content;
    }
};

}  // namespace

TEST(more_bytes_than_the_record) {
    constexpr uint64_t size = 4 * MB + 123, record = 1 * MB;
    for (const uint64_t more : {uint64_t{0}, uint64_t{1}, 64 * KB, 2 * MB + 7, size - record})
        for (const bool restarts : {false, true}) {
            Interrupted one(size, record, more, 100 * MB, 1 * MB);
            if (restarts) one.restart();
            uint64_t shown = 0;
            one.http.onFetch = [&] { shown = one.console->item("1").done; };
            one.seconds(1);
            CHECK(one.finished() && one.console->waited == 0 && shown == record);
            CHECK(one.http.fetches.size() == 2 && one.http.fetches.back().offset == record);
        }
}

// After a power cut the log proves that the download went on.
TEST(the_log_says_where_a_request_starts) {
    using Lines = std::vector<std::pair<std::string, long long>>;
    Interrupted one(4 * MB + 123, 1 * MB, 100'000, 100 * MB, 1 * MB);
    CHECK(one.log == Lines{{"download request goes on from KB:", 0}, {"of a file of KB:", 4096}});
    one.log.clear();
    one.restart();
    one.seconds(3);
    CHECK(one.finished() && one.log == Lines{{"download request goes on from KB:", 1024}, {"of a file of KB:", 4096}});
}

// It can't be made shorter, so it never becomes the game.
TEST(more_bytes_than_the_game) {
    for (const uint64_t record : {uint64_t{120'000}, uint64_t{300'000}}) {
        Interrupted one(300'000, record == 300'000 ? 280'000 : record, 0);
        one.longer(record, 300'001 - record);
        one.seconds(1);
        CHECK(one.finished() && one.http.fetches.size() == 2 && one.http.fetches.back().offset == 0);
    }
}

TEST(going_on_and_a_power_cut_at_each_step) {
    constexpr uint64_t size = 330'000, record = 80'000;
    int calls = 0, wrong = 0;
    for (const uint64_t more : {uint64_t{70'000}, size - record})
        for (int at = 0; at <= calls; ++at) {
            constexpr int variants[] = {0, 7, 11, 13, 14};
            Interrupted one(size, record, more, 130'000);
            one.psp.disk.calls = 0;
            lose_power(one.psp.disk, at, variants[at % 5]);
            one.seconds(1);
            if (at == 0) calls = one.psp.disk.calls;
            const bool right = one.name_is_right();
            one.restart();
            one.seconds(8);
            bool goesOn = true;
            for (size_t i = 1; i < one.http.fetches.size(); ++i) goesOn = goesOn && one.http.fetches[i].offset >= record;
            if (right && goesOn && one.finished()) continue;
            if (++wrong < 5) std::printf("  more %d, call %d: %s\n", static_cast<int>(more), at, one.console->reason("1").c_str());
        }
    CHECK(wrong == 0 && calls > 50);
}

// Twice before anything new is recorded.
TEST(a_second_power_cut_before_the_first_new_record) {
    constexpr uint64_t size = 330'000, record = 80'000;
    int wrong = 0, runs = 0;
    for (const uint64_t sent : {uint64_t{80'000}, uint64_t{160'000}}) {  // the first is still in memory by then
        int calls = 0;
        for (int at = 0; at <= calls; ++at) {
            Interrupted one(size, record, 150'000);
            one.http.onChunk = [&](size_t now) {
                if (now >= sent) one.psp.disk.take_out();
            };
            one.psp.disk.unsyncedKept = static_cast<uint64_t>(at % 3) * 30'000;
            one.seconds(1);
            one.http.onChunk = {};
            one.restart();
            CHECK(one.console->item("1").done == record);
            one.psp.disk.calls = 0;
            lose_power(one.psp.disk, at, at % 16);
            one.seconds(1);
            if (at == 0) calls = one.psp.disk.calls;
            const bool right = one.name_is_right();
            one.restart();
            one.seconds(8);
            ++runs;
            if (right && one.finished() && one.http.fetches.at(1).offset == record && one.http.fetches.back().offset >= record) continue;
            if (++wrong < 5) std::printf("  sent %d, call %d: %s\n", static_cast<int>(sent), at, one.console->reason("1").c_str());
        }
    }
    CHECK(wrong == 0 && runs > 60);
}

// The file is as long as before, so its size doesn't tell that new bytes are missing.
TEST(open_files_die_while_old_bytes_are_written_over) {
    int wrong = 0;
    for (const uint64_t more : {uint64_t{200'000}, uint64_t{380'000}})
        for (int how = 0; how < 3; ++how)  // sleep without and with what was written, and out for a moment
            for (size_t sent = 0; sent < 380'000; sent += 40'000) {
                Interrupted one(500'000, 120'000, more, 150'000);
                one.http.onChunk = [&, done = false](size_t now) mutable {
                    if (now < sent || std::exchange(done, true)) return;
                    if (how < 2) return one.psp.disk.sleep(how == 1);
                    one.psp.disk.take_out();
                    one.psp.disk.put_in();
                };
                one.seconds(12);
                bool goesOn = true;
                for (size_t i = 1; i < one.http.fetches.size(); ++i) goesOn = goesOn && one.http.fetches[i].offset >= 120'000;
                if (goesOn && one.finished() && one.http.fetches.size() <= 3) continue;
                if (++wrong < 5)
                    std::printf("  more %d, how %d, at %d: %d fetches %s\n", static_cast<int>(more), how, static_cast<int>(sent),
                                static_cast<int>(one.http.fetches.size()), one.console->reason("1").c_str());
            }
    CHECK(wrong == 0);
}

// All blocks are written, and nothing but closing the file is left. The record may not name what went with the sleep.
TEST(sleep_just_before_a_record_over_old_bytes) {
    for (const bool sized : {false, true})
        for (const size_t sent : {0 * KB, 64 * KB, 128 * KB, 192 * KB, 256 * KB}) {
            Interrupted one(1 * MB, 128 * KB, 512 * KB, 128 * KB, 64 * KB);
            one.http.onChunk = [&, done = false](size_t now) mutable {
                if (now == sent && !std::exchange(done, true)) one.psp.disk.sleepBeforeClose = sized;
            };
            one.seconds(12);
            CHECK(!one.psp.disk.sleepBeforeClose && one.finished() && one.http.fetches.size() <= 3);
            for (size_t i = 1; i < one.http.fetches.size(); ++i) CHECK(one.http.fetches[i].offset >= 128 * KB);
        }
}

// It costs nothing that is recorded: after one failure it is tried again, and after more the player can resume it.
TEST(a_stick_that_can_not_be_written_there) {
    for (const bool once : {true, false}) {
        Interrupted one(500'000, 120'000, 130'000, 150'000);
        bool fails = true;
        one.psp.disk.before = [&](std::string_view call) {
            const bool now = fails && call == "open_at";
            if (once && now) fails = false;
            one.psp.disk.failAt = now ? one.psp.disk.calls + 1 : 0;
        };
        one.seconds(12);
        CHECK(one.attention.size() == (once ? 0 : 1));
        if (!once) {
            CHECK(one.attention.contains("The memory stick couldn't save this game") && one.console->item("1").done == 120'000);
            one.attention.clear();
            fails = false;
            one.console->queue.resume("1");
            one.seconds(2);
        }
        CHECK(one.finished());
        for (size_t i = 1; i < one.http.fetches.size(); ++i) CHECK(one.http.fetches[i].offset == 120'000);
    }
}

// The old bytes have their space already.
TEST(old_bytes_are_not_asked_for_twice) {
    constexpr uint64_t size = 500'000, record = 120'000, more = 230'000, rest = size - record - more;
    for (const bool enough : {true, false}) {
        Interrupted one(size, record, more, 150'000);
        // The app's own files take a little too.
        one.psp.disk.space = rb::spareBytes + rest + (enough ? 10'000 : 0) - 1;
        one.psp.disk.before = [&, space = one.psp.disk.space](std::string_view) {
            if (!enough) one.psp.disk.space = space;
        };
        one.restart();
        CHECK(one.console->item("1").done == record && rb::bytes_needed(one.console->item("1")) == rest);
        one.http.onChunk = [&](size_t sent) {
            const Item now = one.console->item("1");
            CHECK(now.done == record + sent && rb::bytes_needed(now) == std::min<uint64_t>(rest, size - now.done));
        };
        one.seconds(1);
        CHECK(enough ? one.finished() : one.attention == std::set<std::string>{"Not enough space"} && one.http.fetches.size() == 1);
        if (enough) CHECK(one.console->item("1").oldBytes == 0);
    }
}

// So a game goes for it only when it has to.
TEST(old_bytes_delete_no_game) {
    constexpr uint64_t size = 500'000, record = 120'000, more = 230'000;
    Interrupted one(size, record, more, 150'000);
    one.psp.disk.put("ms0:/ISO/first.iso", an_iso("ULUS-00001", 50'000));
    rb::Stick stick(*one.psp.files);
    const std::atomic<bool> never = false;
    CHECK(stick.scan({{}, "ms0:"}, never) && stick.games().size() == 1);
    one.console->queue.add({}, {rb::deletion_of(stick.games().at(0))});
    one.psp.disk.space = rb::spareBytes + size - record - more + 10'000;
    one.seconds(1);
    CHECK(one.finished() && one.psp.disk.has("ms0:/ISO/first.iso"));
}

// Each block is shown, also when it isn't in the item yet, and after a failure what is recorded.
TEST(the_shown_amount_is_right) {
    constexpr uint64_t size = 3 * MB, record = 120'000, more = 2 * MB;
    Interrupted one(size, record, more, 100 * MB, 10'000);
    one.restart();
    CHECK(one.console->item("1").done == record);
    bool fails = true, writing = false;  // the game's bytes, not the queue's files
    size_t last = 0;
    one.http.beforeSink = [&](size_t) { writing = true; };
    one.http.onRefusal = [&] { writing = false; };
    one.http.onChunk = [&](size_t sent) {
        writing = false;
        const Item now = one.console->item("1");
        last = sent;
        CHECK(now.done == record + sent && now.fileDone[0] == now.done);
        CHECK(rb::bytes_needed(now) == size - std::max(now.done, record + more));
    };
    int asked = 0;
    one.psp.disk.before = [&](std::string_view call) {
        // The second attempt asks for space before it has the server's first bytes.
        if (call == "free_bytes" && one.console->waited == 5 && one.http.fetches.size() == 2) {
            const Item now = one.console->item("1");
            CHECK(++asked > 0 && now.done == record && rb::bytes_needed(now) == size - record - more);
        }
        one.psp.disk.failAt = fails && writing && last >= 1'500'000 && call == "write" ? one.psp.disk.calls + 1 : 0;
    };
    // After the first failure it is tried again. What had arrived is shown until then.
    one.console->onWait = [&] {
        const Item now = one.console->item("1");
        CHECK(last >= 1'500'000 && now.state == State::Waiting && now.done == record + last && now.fileDone[0] == now.done);
    };
    one.console->run();
    CHECK(one.console->waited == 5 && one.http.fetches.size() == 3 && one.http.fetches.back().offset == record);
    const Item failed = one.console->item("1");
    CHECK(asked > 0 && failed.state == State::NeedsAttention && failed.done == record && failed.fileDone[0] == record);
    CHECK(rb::bytes_needed(failed) == size - record - more);
    fails = false;
    one.console->queue.resume("1");
    one.seconds(1);
    CHECK(one.finished() && one.console->item("1").done == size && one.http.fetches.back().offset == record);
}

// Only the second file of three was interrupted. firstGone: the first one has to come again before that.
TEST(a_game_with_several_files) {
    constexpr uint64_t a = 200'000, b = 500'000, c = 100'000, all = a + b + c, record = 120'000, more = 230'000;
    for (const bool firstGone : {false, true}) {
        Interrupted one(100'000, 40'000, 0);
        one.seconds(1);
        CHECK(one.finished());
        const std::vector<Made> files = {{"a.cue.bin", bytes(a, 2)}, {"b.bin", bytes(b, 3)}, {"c.bin", bytes(c, 4)}};
        one.console->queue.add({game(one.http, 2, files, games)});
        const size_t before = one.http.fetches.size();
        const auto fetched = [&] { return one.http.fetches.size() - before; };
        one.http.onChunk = [&](size_t sent) {
            if (fetched() == 2 && sent >= record) one.console->stop = true;
        };
        one.console->run();
        one.console->stop = false;
        const std::string second = games + "b.bin.part";
        CHECK(fetched() == 2 && one.console->item("2").done == a + record && one.psp.disk.content(second).size() == record);
        one.psp.disk.put(second, files[1].content.substr(0, record) + std::string(more, 'x'));
        one.restart();
        CHECK(rb::bytes_needed(one.console->item("2")) == all - a - record - more);
        if (firstGone) std::filesystem::remove(one.psp.disk.real(games + "a.cue.bin.part"));

        one.http.onChunk = [&](size_t sent) {
            const Item now = one.console->item("2");
            const uint64_t first = now.file == 0 ? sent : a, third = now.file == 2 ? sent : 0;
            const uint64_t middle = now.file == 0 ? record : now.file == 1 ? record + sent : b;
            CHECK(now.done == first + middle + third && now.fileDone == (std::vector<uint64_t>{first, middle, third}));
            const uint64_t needed = all - first - third - std::max(middle, record + more);
            // While the first one comes again, what the second one has is not known yet. Then it is too much, never too little.
            CHECK(now.file == 0 ? rb::bytes_needed(now) >= needed : rb::bytes_needed(now) == needed);
        };
        one.seconds(2);
        CHECK(one.console->all_ready() && one.attention.empty() && fetched() == (firstGone ? 5 : 4));
        CHECK(one.http.fetches.at(one.http.fetches.size() - 2).offset == record);
        for (const Made& file : files) CHECK(one.psp.disk.content(games + file.name) == file.content);
    }
}

TEST(the_game_changed_on_the_server) {
    for (const size_t size : {size_t{200'000}, size_t{260'000}, size_t{900'000}}) {
        Interrupted one(500'000, 120'000, 130'000);
        one.content = bytes(size, 9);
        one.http.served.at(address(one.item)) = {one.content, "\"v2\""};
        one.seconds(2);
        CHECK(one.console->state("1") == State::NeedsAttention && !one.psp.disk.has(games + "a.bin"));
        one.attention.clear();
        one.console->queue.add({game(one.http, 1, {{"a.bin", one.content}}, games)});
        one.seconds(2);
        CHECK(one.finished() && one.http.fetches.back().offset == 0);
    }
}

// Another version of the same size: the part of the old one is never mixed with it.
TEST(the_same_size_with_another_content) {
    Interrupted one(500'000, 120'000, 130'000);
    one.content = bytes(500'000, 9);
    one.http.served.at(address(one.item)) = {one.content, "\"v2\""};
    one.seconds(2);
    CHECK(one.console->state("1") == State::NeedsAttention && one.name_is_right());
    one.attention.clear();
    one.console->queue.add({game(one.http, 1, {{"a.bin", one.content}}, games)});
    one.seconds(2);
    CHECK(one.finished());
}

TEST(a_zip_goes_on_and_is_unpacked) {
    std::string made;
    for (uint64_t seed = 1; made.size() < 400'000; seed = seed * 6364136223846793005u + 1442695040888963407u)
        made += static_cast<char>(seed >> 56);  // hardly gets smaller in a zip
    int calls = 0, wrong = 0;
    for (int at = 0; at <= calls; at += at < 20 ? 1 : 3) {
        Psp psp;
        FakeHttp http;
        http.chunk = 40'000;
        uint64_t clock = 1000;
        psp.disk.put(data + "/install-id.txt", std::string(32, 'a'));
        const std::string zip = zip_of({{"a.sfc", made}});
        Item item = game(http, 1, {{"a.zip", zip}}, games);
        item.place.files[0].second.gameFolder = games.substr(0, games.size() - 1);
        auto console = std::make_unique<Console>(*psp.files, http, clock, 150'000);
        console->queue.add({item});
        http.onChunk = [&](size_t sent) {
            if (sent >= 120'000) console->stop = true;
        };
        console->run();
        http.onChunk = {};
        psp.disk.put(games + "a.zip.part", zip.substr(0, 120'000) + std::string(zip.size() - 120'000, 'x'));
        psp.disk.calls = 0;
        lose_power(psp.disk, at, at % 16);
        for (const bool again : {false, true}) {
            if (again) {
                console = nullptr;
                psp.restart();
            }
            clock += 60;
            console = std::make_unique<Console>(*psp.files, http, clock, 150'000);
            for (int i = 0; i < 8; ++i, ++clock) console->run();
            if (at == 0) calls = std::max(calls, psp.disk.calls);
        }
        if (console->all_ready() && psp.disk.content(games + "a.sfc") == made && http.fetches.at(1).offset == 120'000 &&
            http.fetches.back().offset >= 120'000 && !psp.disk.has(games + "a.zip.part"))
            continue;
        if (++wrong < 5) std::printf("  call %d: %s\n", at, console->reason("1").c_str());
    }
    CHECK(wrong == 0 && calls > 50);
}

TEST_MAIN
