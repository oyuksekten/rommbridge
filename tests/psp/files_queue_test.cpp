// The queue on the PSP's Files on a real folder: with a power loss at every single call to the memory stick, and with a stick that
// is taken out, put back or exchanged.
#include "stick_files.hpp"

namespace {

// The queue on these files, as in queue_power_test.cpp.
struct Download {
    Psp psp;
    FakeHttp http;
    uint64_t clock = 1000;
    std::unique_ptr<Console> console;
    const bool replace;
    Item item;

    explicit Download(bool replaces)
        : replace(replaces), item(game(http, 1, {{"a.bin", bytes(330, 1)}, {"a.cue", cueText}}, games)) {
        item.replace = replace;
        psp.disk.put(data + "/install-id.txt", std::string(32, 'a'));
        if (replace) {
            psp.disk.put(games + "a.bin", "the old track");
            psp.disk.put(games + "a.cue", "the old cue");
        }
        start();
    }
    void start() { console = std::make_unique<Console>(*psp.files, http, clock); }
    void restart() {
        console = nullptr;
        psp.restart();
        clock += 60;
        start();
    }
    void run() {
        if (console->queue.items().empty()) console->queue.add({item});
        for (int i = 0; i < 4 && !console->all_ready(); ++i) console->run();
        console->run();
    }
    // Never a wrong or half file under a game's name.
    bool names_are_right() const {
        const std::string bin = psp.disk.content(games + "a.bin"), cue = psp.disk.content(games + "a.cue");
        const std::string oldBin = replace ? "the old track" : "nothing there";
        const std::string oldCue = replace ? "the old cue" : "nothing there";
        return (bin == bytes(330, 1) || bin == oldBin || bin == "nothing there") &&
               (cue == cueText || cue == oldCue || cue == "nothing there") && (cue != cueText || bin == bytes(330, 1));
    }
    bool finished() const {
        std::vector<std::string> names;
        for (const auto& entry : std::filesystem::directory_iterator(psp.disk.real(games)))
            names.push_back(entry.path().filename());
        std::ranges::sort(names);
        return console->all_ready() && psp.disk.content(games + "a.bin") == bytes(330, 1) &&
               psp.disk.content(games + "a.cue") == cueText && names == std::vector<std::string>{"a.bin", "a.cue"};
    }
};

void download_with_a_power_loss_at_each_call(bool replace) {
    int calls = 0;
    {
        Download whole(replace);
        whole.run();
        CHECK(whole.finished());
        calls = whole.psp.disk.calls;
    }
    CHECK(calls > 50);
    int wrong = 0;
    constexpr int variants[] = {0, 7, 11, 13, 14};  // each kind of loss with and without each other one
    for (int at = 1; at <= calls; ++at) {
        const int variant = variants[at % 5];
        Download download(replace);
        lose_power(download.psp.disk, at, variant);
        download.run();
        const bool right = download.names_are_right();
        download.restart();
        download.run();
        if (right && download.finished()) continue;
        if (++wrong < 5) std::printf("  call %d, variant %d: %s\n", at, variant, download.console->reason("1").c_str());
    }
    CHECK(wrong == 0);
}

}  // namespace

TEST(no_late_bytes_after_a_lost_lease) {
    Download one(false);
    one.console->queue.add({one.item});
    const std::string part = games + "a.bin.part";
    one.http.onChunk = [&](size_t sent) {
        if (sent != 80) return;
        one.clock += 10;  // blocked for so long that the other program could take it
        one.psp.disk.put(leaseFile, "helper\t" + std::to_string(one.clock) + "\t99\theld\n");
    };
    one.console->run();
    CHECK(one.console->state("1") == State::Waiting && one.psp.disk.handles.empty());
    // The other program goes on with the file.
    one.psp.disk.put(part, "of the helper");
    uint64_t size = 0;
    CHECK(one.psp.files->append("ms0:/other", "x") && one.psp.files->flush("ms0:/other"));
    CHECK(one.psp.files->size(part, size) == FileResult::Ok);
    CHECK(one.psp.disk.content(part) == "of the helper");
}

TEST(download_and_a_power_loss_at_each_call) { download_with_a_power_loss_at_each_call(false); }
TEST(replacement_and_a_power_loss_at_each_call) { download_with_a_power_loss_at_each_call(true); }

// ---- The queue while the stick is out

namespace {

// The app goes on running, and looks at the queue once a second.
struct Outside : Download {
    explicit Outside(bool replaces = false) : Download(replaces) {
        console->queue.add({item});
    }
    void seconds(int count) {
        for (int i = 0; i < count; ++i) {
            console->run();
            ++clock;
        }
    }
    bool waits_for_it() const { return console->state("1") == State::Waiting && console->reason("1") == awayText; }
    // Nothing of the queue is on the stick that is there now.
    bool untouched() const { return !psp.disk.has(games) && !psp.disk.has(leaseFile) && !psp.disk.has(queuePath + ".new"); }
};

}  // namespace

TEST(the_stick_is_out_in_the_middle_of_a_download) {
    for (const size_t chunk : {size_t{0}, size_t{200}}) {
        Outside one;
        one.http.onChunk = [&](size_t sent) {
            if (sent == chunk) one.psp.disk.take_out();
        };
        one.seconds(1);
        one.http.onChunk = {};
        const size_t fetches = one.http.fetches.size();
        CHECK(one.waits_for_it() && one.psp.disk.handles.empty());
        const int waited = one.console->waited, calls = one.psp.disk.calls;
        one.seconds(600);
        CHECK(one.waits_for_it() && one.http.fetches.size() == fetches && one.console->waited == waited);
        CHECK(one.psp.disk.calls - calls < 600 * 12);
        one.psp.disk.put_in();
        one.seconds(1);
        CHECK(one.finished());
        CHECK(one.http.fetches.at(fetches).offset == (chunk > 0 ? 120 : 0));  // from the last record
    }
}

// Out at every single call, for a while or only for a moment.
TEST(the_stick_is_out_at_each_call) {
    for (const bool replace : {false, true}) {
        int calls = 0;
        {
            Outside whole(replace);
            whole.psp.disk.calls = 0;
            whole.seconds(4);
            CHECK(whole.finished());
            calls = whole.psp.disk.calls;
        }
        int wrong = 0;
        for (const bool moment : {false, true})
            for (int at = 1; at <= calls; ++at) {
                constexpr int variants[] = {0, 7, 11, 13, 14};
                const int variant = variants[at % 5];
                Outside one(replace);
                one.psp.disk.goneLooksMissing = at % 2;
                one.psp.disk.calls = 0;
                lose_power(one.psp.disk, at, variant);
                if (moment)
                    one.psp.disk.before = [&](std::string_view) {
                        if (one.psp.disk.calls >= at + 2) one.psp.disk.put_in();
                    };
                one.seconds(4);
                const bool right = one.names_are_right() && (moment || one.waits_for_it() || one.console->state("1") == State::Ready);
                const State then = one.console->state("1");
                one.psp.disk.before = {};
                one.psp.disk.put_in();
                one.seconds(12);
                if (right && one.finished() && then != State::NeedsAttention) continue;
                if (++wrong < 5)
                    std::printf("  call %d, variant %d, moment %d, replace %d: %d %s\n", at, variant, moment, replace,
                                static_cast<int>(then), one.console->reason("1").c_str());
            }
        CHECK(wrong == 0);
    }
}

TEST(the_player_changes_things_while_the_stick_is_out) {
    Outside one;
    const Item second = game(one.http, 2, {{"b.sfc", bytes(200, 2)}}, games), third = game(one.http, 3, {{"c.sfc", bytes(200, 3)}}, games);
    one.console->queue.add({second});
    one.http.onChunk = [&](size_t sent) {
        if (sent == 200) one.psp.disk.take_out();
    };
    one.seconds(2);
    one.http.onChunk = {};
    one.console->queue.remove("2");
    one.console->queue.add({third});
    one.console->queue.pause("1");
    one.seconds(2);
    CHECK(one.console->state("1") == State::Paused && one.console->reason("1").empty());
    CHECK(one.console->item("2").id.empty() && one.console->state("3") == State::Waiting && one.console->reason("3") == awayText);
    one.console->queue.pause_all();
    one.seconds(1);
    CHECK(one.console->state("3") == State::Paused && one.console->reason("3").empty());
    one.console->queue.resume_all();
    one.psp.disk.put_in();
    one.seconds(2);
    CHECK(one.console->state("1") == State::Paused && one.console->state("3") == State::Ready && one.console->reason("1").empty());
    CHECK(one.console->item("2").id.empty() && one.psp.disk.content(games + "c.sfc") == bytes(200, 3));
    one.console->queue.resume("1");
    one.seconds(2);
    CHECK(one.console->all_ready() && one.psp.disk.content(games + "a.bin") == bytes(330, 1));
}

TEST(another_stick_is_left_alone) {
    // Empty, or with this app and a queue of its own.
    for (const bool hasApp : {false, true})
        for (const bool quick : {false, true}) {
            Outside one;
            one.http.onChunk = [&](size_t sent) {
                if (sent != 200) return;
                if (quick) one.psp.disk.exchange("other");
                else one.psp.disk.take_out();
            };
            const std::string otherQueue = "RomMBridge queue\t1\nnot this one";
            one.seconds(1);
            one.http.onChunk = {};
            if (!quick) one.psp.disk.exchange("other");
            if (hasApp) {
                one.psp.disk.put(data + "/install-id.txt", std::string(32, 'b'));
                one.psp.disk.put(queuePath, otherQueue);
            }
            one.console->queue.add({game(one.http, 2, {{"b.sfc", bytes(200, 2)}}, games)});
            one.seconds(100);
            CHECK(one.waits_for_it() && one.console->state("2") == State::Waiting && one.console->reason("2") == awayText);
            CHECK(one.untouched() && one.psp.disk.content(queuePath) == (hasApp ? otherQueue : "nothing there"));
            one.psp.disk.exchange("own");
            one.seconds(3);
            CHECK(one.console->all_ready() && one.console->queue.items().size() == 2);
            CHECK(one.psp.disk.content(games + "a.bin") == bytes(330, 1) && one.psp.disk.content(games + "b.sfc") == bytes(200, 2));
        }
}

// While the queue has nothing to do it doesn't look at the stick, and while it waits for the network it has no file open.
TEST(another_stick_comes_unnoticed) {
    Outside one;
    one.seconds(5);
    CHECK(one.finished());
    one.psp.disk.exchange("other");
    one.seconds(5);
    one.console->queue.add({game(one.http, 2, {{"b.sfc", bytes(200, 2)}}, games)});
    one.seconds(5);
    CHECK(one.console->state("1") == State::Ready && one.console->reason("2") == awayText && one.untouched());
    one.psp.disk.exchange("own");
    one.http.next = {3, FetchEnd::Offline};
    int waits = 0;
    one.console->onWait = [&] {
        if (++waits == 2) one.psp.disk.exchange("other");
    };
    one.seconds(1);
    CHECK(waits <= 4 && one.console->reason("2") == awayText && one.untouched());
    one.console->onWait = {};
    one.http.next.clear();
    one.psp.disk.exchange("own");
    one.seconds(2);
    CHECK(one.console->all_ready() && one.psp.disk.content(games + "b.sfc") == bytes(200, 2));
}

TEST(a_download_goes_on_after_sleep) {
    for (const bool sized : {false, true}) {
        Outside one;
        one.http.onChunk = [&](size_t sent) {
            if (sent == 200) one.psp.disk.sleep(sized);
        };
        one.seconds(5);
        CHECK(one.finished());
    }
}

// More than one block was written since the last record, so the PSP can have lost some of it.
TEST(a_download_whose_last_bytes_were_lost) {
    for (const bool out : {false, true}) {
        Psp psp;
        FakeHttp http;
        http.chunk = 16'000;
        psp.disk.put(data + "/install-id.txt", std::string(32, 'a'));
        uint64_t clock = 1000;
        Console console(*psp.files, http, clock, 400'000);
        const Item item = game(http, 1, {{"a.bin", bytes(700'000, 1)}}, games);
        console.queue.add({item});
        http.onChunk = [&](size_t sent) {
            if (sent != 560'000) return;
            if (out) {  // and back before anybody looks
                psp.disk.take_out();
                psp.disk.put_in();
            } else {
                psp.disk.sleep(false);
            }
        };
        console.run();
        CHECK(console.all_ready() && psp.disk.content(games + "a.bin") == bytes(700'000, 1));
        CHECK(http.fetches.size() == 2 && http.fetches.at(1).offset == 400'000);
    }
}

// A drive that is there and fails is something for the player to know about.
TEST(a_stick_that_keeps_failing_needs_attention) {
    Outside one;
    one.psp.disk.space = 1 << 20;
    one.psp.disk.before = [&](std::string_view call) {
        if (call == "write" && one.console->state("1") == State::Downloading) one.psp.disk.space = 0;
        else one.psp.disk.space = 1ull << 30;
    };
    one.seconds(3);
    CHECK(one.console->state("1") == State::NeedsAttention && one.console->reason("1") == "The memory stick couldn't save this game");
}

TEST(closing_the_app_while_the_stick_is_out) {
    Outside one;
    one.http.onChunk = [&](size_t sent) {
        if (sent == 200) one.psp.disk.take_out();
    };
    one.seconds(3);
    one.http.onChunk = {};
    const int calls = one.psp.disk.calls;
    one.console->stop = true;
    one.seconds(1);
    CHECK(one.psp.disk.calls == calls);
    one.restart();
    one.seconds(30);
    CHECK(one.finished());
}

// ---- When the PSP can't cut a file

namespace {

void never_cuts(Outside& one) {
    one.psp.disk.before = [&disk = one.psp.disk](std::string_view call) { disk.failAt = call == "cut" ? disk.calls + 1 : 0; };
}

}  // namespace

TEST(a_download_goes_on_without_cut) {
    Outside one;
    never_cuts(one);
    one.http.onChunk = [&, done = false](size_t sent) mutable {
        if (sent != 200 || std::exchange(done, true)) return;
        one.psp.disk.put(games + "a.bin.part", bytes(330, 1).substr(0, 160));
        one.psp.disk.sleep(true);
    };
    one.console->run();
    CHECK(one.finished());
    // From the last record at first, and the file in question again from its beginning.
    CHECK(one.http.fetches.size() == 3 && one.http.fetches.at(1).offset == 0 && one.http.fetches.at(1).url == address(one.item));
}

// The finished one of its files stays.
TEST(only_the_file_that_cannot_be_cut_starts_again) {
    Outside one;
    never_cuts(one);
    const Item two = game(one.http, 2, {{"b1.bin", bytes(330, 2)}, {"b2.bin", bytes(330, 3)}}, games);
    one.console->queue.add({two});
    one.http.onChunk = [&, done = false](size_t sent) mutable {
        if (one.http.fetches.back().url != address(two, 1) || sent != 200 || std::exchange(done, true)) return;
        one.psp.disk.put(games + "b2.bin.part", bytes(330, 3).substr(0, 160));
        one.psp.disk.sleep(true);
    };
    one.console->run();
    CHECK(one.console->all_ready() && one.psp.disk.content(games + "b2.bin") == bytes(330, 3));
    const auto times = [&](size_t file) {
        return std::ranges::count_if(one.http.fetches, [&](const auto& fetch) { return fetch.url == address(two, file); });
    };
    CHECK(times(0) == 1 && times(1) == 2);
}

TEST(starting_again_does_not_repeat_without_end) {
    Outside one;
    bool full = true;
    one.psp.disk.before = [&](std::string_view call) {
        const Item item = one.console->item("1");
        // Each time after the first record a part of the next bytes comes to the stick.
        const bool fails = full && call == "write" && item.state == State::Downloading && item.done >= 200;
        if (fails) one.psp.disk.put(games + "a.bin.part", bytes(330, 1).substr(0, 120) + "more");
        one.psp.disk.failAt = call == "cut" || fails ? one.psp.disk.calls + 1 : 0;
    };
    one.seconds(3);
    CHECK(one.console->state("1") == State::NeedsAttention && one.http.fetches.size() == 2);
    full = false;
    one.console->queue.resume("1");
    one.seconds(3);
    CHECK(one.finished());
}

// Out or failing for a moment is no reason to lose what is there.
TEST(a_cut_that_fails_once_costs_nothing) {
    for (const bool out : {false, true}) {
        Outside one;
        one.http.onChunk = [&](size_t sent) {
            if (sent == 200) one.console->stop = true;
        };
        one.console->run();
        one.http.onChunk = {};
        one.console->stop = false;
        one.psp.disk.put(games + "a.bin.part", bytes(330, 1).substr(0, 200) + "more");
        bool done = false;
        one.psp.disk.before = [&](std::string_view call) {
            if (call != "cut" || std::exchange(done, true)) return;
            if (out) one.psp.disk.take_out();
            else one.psp.disk.failAt = one.psp.disk.calls + 1;
        };
        one.seconds(3);
        if (out) CHECK(one.waits_for_it());
        one.psp.disk.put_in();
        one.seconds(2);
        CHECK(one.finished() && one.http.fetches.at(1).offset == 200);
    }
}

// It worked in between, so a later failure is a first one again.
TEST(a_cut_that_works_again_is_forgotten) {
    Outside one;
    one.http.onChunk = [&](size_t sent) {
        if (sent == 200) one.console->stop = true;
    };
    one.console->run();
    one.http.onChunk = {};
    one.console->stop = false;
    const std::string longer = bytes(330, 1).substr(0, 200) + "more";
    one.psp.disk.put(games + "a.bin.part", longer);
    int cuts = 0;
    bool wrote = false;
    one.psp.disk.before = [&](std::string_view call) {
        bool fails = false;
        if (call == "cut") fails = ++cuts != 2 && cuts < 6;  // 3 and 4 are after the failed write, 5 is the next attempt
        if (call == "write" && cuts == 2 && !wrote && one.console->state("1") == State::Downloading && one.http.fetches.size() == 2) {
            fails = wrote = true;
            one.psp.disk.put(games + "a.bin.part", longer);
        }
        one.psp.disk.failAt = fails ? one.psp.disk.calls + 1 : 0;
    };
    one.seconds(5);
    CHECK(wrote && cuts >= 6 && one.finished());
    CHECK(one.http.fetches.size() > 2 && one.http.fetches.at(1).offset == 200 && one.http.fetches.at(2).offset == 200);
}

TEST(starting_again_and_a_power_loss_at_each_call) {
    int calls = 0, wrong = 0;
    for (int at = 0; at <= calls; ++at) {
        Outside one;
        one.http.onChunk = [&](size_t sent) {
            if (sent == 200) one.console->stop = true;
        };
        one.console->run();
        one.http.onChunk = {};
        one.console->stop = false;
        one.psp.disk.put(games + "a.bin.part", bytes(330, 1).substr(0, 200) + "more");
        never_cuts(one);
        one.psp.disk.calls = 0;
        lose_power(one.psp.disk, at, at % 16);
        one.seconds(1);
        if (at == 0) calls = one.psp.disk.calls;
        const bool right = one.names_are_right();
        one.restart();
        one.seconds(5);
        if (right && one.finished()) continue;
        if (++wrong < 5) std::printf("  call %d: %s\n", at, one.console->reason("1").c_str());
    }
    CHECK(wrong == 0 && calls > 50);
}

// ---- The extra try

TEST(the_extra_try_waits_for_the_stick_and_not_for_other_games) {
    Outside one;
    one.console->queue.add({game(one.http, 2, {{"b.sfc", bytes(200, 2)}}, games)});
    uint64_t ready = 0;
    one.psp.disk.before = [&](std::string_view call) {
        // Files can't be written for 3 seconds after sleep.
        const bool working = one.console->state("1") == State::Downloading;
        if (call == "write" && working && one.http.fetches.size() == 1 && ready == 0) ready = one.clock + 3;
        one.psp.disk.failAt = call == "write" && working && one.clock < ready ? one.psp.disk.calls + 1 : 0;
    };
    one.console->run();
    CHECK(one.console->all_ready() && one.console->waited >= 3 && one.console->waited <= 6);
    CHECK(one.http.fetches.at(1).url.find("b.sfc") != std::string::npos);

    Outside stopped;
    stopped.psp.disk.before = [&](std::string_view call) {
        stopped.psp.disk.failAt = call == "write" && stopped.console->state("1") == State::Downloading ? stopped.psp.disk.calls + 1 : 0;
    };
    stopped.console->onWait = [&] { stopped.console->stop = true; };
    stopped.console->run();
    CHECK(stopped.console->waited == 1 && stopped.console->state("1") == State::Waiting);
}

// ---- Which stick it is

TEST(exchanged_before_the_first_run) {
    for (const bool hasApp : {false, true}) {
        Outside one;
        one.psp.disk.exchange("other");
        if (hasApp) one.psp.disk.put(data + "/install-id.txt", std::string(32, 'b'));
        one.seconds(3);
        CHECK(one.waits_for_it() && one.untouched() && !one.psp.disk.has(queuePath));
        one.psp.disk.exchange("own");
        one.seconds(2);
        CHECK(one.finished());
    }
}

// Without an id the queue works while the stick stays in. Once it was out, no stick is taken for it until the app starts again.
TEST(a_stick_without_an_id) {
    for (const int other : {0, 1, 2, 3}) {  // 3: exchanged between two looks
        Outside one;
        CHECK(one.psp.files->remove(data + "/install-id.txt"));
        one.start();
        one.console->queue.add({one.item});
        one.seconds(3);
        CHECK(one.finished());
        one.seconds(3);  // nothing to do
        if (other < 3) {
            one.psp.disk.take_out();
            one.seconds(1);
            one.psp.disk.put_in();
        }
        if (other > 0) one.psp.disk.exchange("other");
        if (other > 1) one.psp.disk.put(data + "/install-id.txt", std::string(32, 'b'));
        one.console->queue.add({game(one.http, 2, {{"b.sfc", bytes(200, 2)}}, games)});
        one.seconds(20);
        CHECK(one.console->reason("2") == awayText && !one.psp.disk.has(games + "b.sfc") && (other == 0 || one.untouched()));
        if (other > 0) one.psp.disk.exchange("own");
        one.restart();
        one.console->queue.add({game(one.http, 2, {{"b.sfc", bytes(200, 2)}}, games)});
        one.seconds(3);
        CHECK(one.psp.disk.content(games + "b.sfc") == bytes(200, 2) && one.console->state("1") == State::Ready);
    }
}


TEST_MAIN
