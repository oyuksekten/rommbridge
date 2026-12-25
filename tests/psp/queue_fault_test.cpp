// What a PSP's queue does when nothing arrives: whether it is the game's fault, the server's or the network's.
#include "queue_tools.hpp"

#include <chrono>
#include <cstdlib>
#include <future>
#include <new>
#include <thread>

namespace {

using rb::Net;
using Strings = std::vector<std::string>;
const std::string folder = "ms0:/ROMs/snes/", refusedText = "The server couldn't send this game";

Item small_game(FakeHttp& http, int id, size_t size = 1000) {
    return game(http, id, {{"game" + std::to_string(id) + ".sfc", bytes(size, id)}}, folder);
}
std::vector<int> all_waits(size_t count) {
    std::vector<int> result = {5, 10, 20, 40};
    result.resize(count, 60);
    return result;
}

// A console whose server gives `net` and `status` to the question for something small.
struct Night : World {
    Net net = Net::Ok;
    long status = 200;
    std::vector<rb::Request> asked;
    std::function<void(const rb::Request&)> onAsk;
    std::vector<size_t> rejoins;  // how many downloads had failed at each

    Night() {
        http.onSend = [this](const rb::Request& request, rb::Reply& reply) {
            asked.push_back(request);
            if (onAsk) onAsk(request);
            if (request.keepGoing && !request.keepGoing()) return Net::Stopped;
            reply = {status, ""};
            return net;
        };
        again();
    }
    void again() {
        start();
        console->queue.on_rejoin([this] { rejoins.push_back(http.fetches.size()); });
    }
    void stalls(const Item& item) { http.refuses[address(item)] = FetchEnd::Offline; }
    Strings order() {
        Strings ids;
        for (const Item& item : console->queue.items()) ids.push_back(item.id);
        return ids;
    }
    Strings fetched() const {
        Strings ids;
        for (const rb::Fetch& fetch : http.fetches) {
            const size_t at = fetch.url.find("/api/roms/") + 10;
            ids.push_back(fetch.url.substr(at, fetch.url.find('/', at) - at));
        }
        return ids;
    }
    bool gave_up(const std::string& id) {
        return console->state(id) == State::NeedsAttention && console->reason(id) == refusedText;
    }
};

}  // namespace

// ---- The game's fault

TEST(a_game_that_never_comes_goes_behind_the_others) {
    Night night;
    const std::vector<Item> games = {small_game(night.http, 1), small_game(night.http, 2), small_game(night.http, 3)};
    night.stalls(games[0]);
    night->queue.add(games);
    night->onWait = [&] { CHECK(night->queue.line() == Line::Running); };  // the server has just answered
    night->run();
    night->onWait = {};
    CHECK(night.fetched() == (Strings{"1", "2", "3", "1", "1"}));
    CHECK(night.complete(games[1]) && night.complete(games[2]) && night.gave_up("1"));
    CHECK(night.asked.size() == 3 && night.rejoins.empty());
    for (const rb::Request& request : night.asked)
        CHECK(request.method == "GET" && request.url == server + "/api/heartbeat" && request.bearer.empty() && request.body.empty());
    // With only that left, the stick is left alone.
    night->run();
    const int calls = night.files.calls;
    for (int i = 0; i < 600; ++i) {
        ++night.clock;
        night->run();
    }
    CHECK(night.files.calls == calls && night.http.fetches.size() == 5);
    // The player can try again, with three new turns.
    night->queue.resume("1");
    night->run();
    CHECK(night.gave_up("1") && night.http.fetches.size() == 8);
    night.http.refuses.clear();
    night->queue.resume("1");
    night->run();
    CHECK(night.complete(games[0]));
}

TEST(behind_all_others_small_or_large_also_from_the_top) {
    Night night;
    Item large = small_game(night.http, 2), bad = small_game(night.http, 1);
    large.place.files[0].first.size = bad.place.files[0].first.size = 100ull << 20;
    night.stalls(bad);
    night->queue.add({large, bad});
    night->queue.to_top("1");
    CHECK(night.order() == (Strings{"1", "2"}));
    bool added = false;
    night->onWait = [&] {
        if (added) return;
        added = true;
        CHECK(night.order() == (Strings{"2", "1"}) && night->state("1") == State::Waiting);
        night->queue.add({small_game(night.http, 3)});
        night->stop = true;
    };
    night->run();
    // Its place at the top is lost, so a later small game goes before it.
    CHECK(night.order() == (Strings{"3", "2", "1"}));
}

TEST(the_player_changes_the_order_right_after_a_turn) {
    for (const bool alone : {false, true}) {
        Night night;
        Item bad = small_game(night.http, 1), large = small_game(night.http, 2);
        large.place.files[0].first.size = bad.place.files[0].first.size = 100ull << 20;
        night.stalls(bad);
        night->queue.add({bad});
        if (!alone) night->queue.add({large});
        night->onWait = [&] {
            if (night->waited > 1) return;
            if (!alone) {
                CHECK(night.order() == (Strings{"2", "1"}));
                night->queue.to_top("1");
                CHECK(night.order() == (Strings{"1", "2"}));
            }
            night->queue.add({small_game(night.http, 3)});
            CHECK(night.order() == (alone ? Strings{"3", "1"} : Strings{"1", "3", "2"}));
        };
        night->run();
        CHECK(night.fetched().at(1) == (alone ? "3" : "1") && night.gave_up("1") && night->state("3") == State::Ready);
    }
}

TEST(the_only_game_needs_attention_after_three_turns) {
    Night night;
    const Item one = small_game(night.http, 1);
    night.stalls(one);
    night->queue.add({one});
    night->run();
    CHECK(night.gave_up("1") && night.http.fetches.size() == 3 && night.asked.size() == 3);
    CHECK((night->waits == std::vector{5, 10}));
}

TEST(when_no_game_comes_the_waits_grow) {
    // Something is wrong with all downloads at once. The queue doesn't use up all turns within seconds.
    Night night;
    std::vector<Item> games;
    for (int id = 1; id <= 5; ++id) games.push_back(small_game(night.http, id));
    night.http.next = {9, FetchEnd::Offline};
    night->queue.add(games);
    night->run();
    CHECK(night->waits == all_waits(9) && night->all_ready());
}

TEST(a_server_that_sends_no_game_does_not_mark_all_at_once) {
    Night night;
    for (int id = 1; id <= 3; ++id) {
        const Item bad = small_game(night.http, id);
        night.stalls(bad);
        night->queue.add({bad});
    }
    night->onWait = [&] {
        CHECK(night->queue.line() == Line::Running);
        for (const Item& item : night->queue.items())
            CHECK(item.state == State::Waiting || (item.state == State::NeedsAttention && item.file == -1));
    };
    night->run();
    CHECK(night.fetched() == (Strings{"1", "2", "3", "1", "2", "3", "1", "2", "3"}));
    CHECK(night.gave_up("1") && night.gave_up("2") && night.gave_up("3") && night->waits == all_waits(8));
}

TEST(the_player_during_the_wait_after_the_last_turn) {
    // What is left to wait for is the other game.
    const std::vector<std::function<void(Night&)>> ways = {
        [](Night& night) { night->stop = true; }, [](Night& night) { night->queue.pause_all(); },
        [](Night& night) { night->queue.pause("2"); }, [](Night& night) { night->queue.remove("2"); }};
    for (const auto& way : ways) {
        Night night;
        for (int id = 1; id <= 2; ++id) {
            const Item bad = small_game(night.http, id);
            night.stalls(bad);
            night->queue.add({bad});
        }
        int waited = 0;
        night->onWait = [&] {
            if (night.http.fetches.size() < 5) return;
            CHECK(night.gave_up("1"));
            if (++waited == 3) way(night);
        };
        night->run();
        CHECK(waited == 3 && night.http.fetches.size() == 5);
    }
    // The game itself can be tried again at once.
    Night night;
    const Item one = small_game(night.http, 1), two = small_game(night.http, 2);
    night.stalls(one);
    night.stalls(two);
    night->queue.add({one, two});
    night->onWait = [&] {
        if (!night.gave_up("1")) return;
        night.http.refuses.clear();
        night->queue.resume("1");
        night->queue.to_top("1");
        CHECK(night->state("1") == State::Waiting && night.order() == (Strings{"1", "2"}));
    };
    night->run();
    CHECK(night.complete(one) && night.complete(two) && night.fetched().at(5) == "1");
}

TEST(new_bytes_begin_the_turns_again) {
    Night night;
    const Item one = small_game(night.http, 1);
    night->queue.add({one});
    night.http.dropAfter = 100;
    night.http.onFetch = [&] {
        if (night.http.fetches.size() % 3 != 0) night.http.next = {FetchEnd::Offline};
    };
    night->run();
    CHECK(night.complete(one) && night.http.fetches.size() == 27);
    CHECK(night.asked.size() == 26);  // after all but the last
}

TEST(a_restart_forgets_the_turns) {
    Night night;
    const Item one = small_game(night.http, 1);
    night.stalls(one);
    night->queue.add({one});
    night->onWait = [&] {
        if (night.http.fetches.size() == 2) night->stop = true;
    };
    night->run();
    night.again();
    night->run();
    CHECK(night.gave_up("1") && night.http.fetches.size() == 5);
}

// ---- Nobody's or the network's

TEST(without_any_answer_the_game_stays_first) {
    Night night;
    night.net = Net::Offline;
    night.http.next = {200, FetchEnd::Offline};
    night->queue.add({small_game(night.http, 1), small_game(night.http, 2)});
    int writes = 0;
    night.files.before = [&](std::string_view call, const std::string& path) {
        const bool look = call == "exists" || call == "size" || call == "read" || call == "free_bytes" || call == "list";
        if (!look && path != leaseFile && night.http.fetches.size() > 0 && night.http.fetches.size() <= 200) ++writes;
    };
    night->onWait = [&] {
        CHECK(night.order() == (Strings{"1", "2"}) && night->state("1") == State::Waiting && night->reason("1").empty());
        CHECK(night->queue.line() == Line::WaitingForNetwork);
    };
    night->run();
    CHECK(night->all_ready() && night.asked.size() == 200 && night->waits == all_waits(200));
    CHECK(writes == 0);
    CHECK(night.rejoins.size() == 66);
    for (size_t i = 0; i < night.rejoins.size(); ++i) CHECK(night.rejoins[i] == 3 * (i + 1));
}

// The server answers the question, but the download before it failed only because the network was still away.
TEST(a_network_that_returns_during_the_question_blames_nobody) {
    for (const size_t away : {1, 2, 3, 4}) {  // 3: directly after joining again
        Night night;
        const Item one = small_game(night.http, 1), two = small_game(night.http, 2);
        night->queue.add({one, two});
        night->queue.to_top("2");
        night.http.next = {away + 1, FetchEnd::Offline};
        night.onAsk = [&](const rb::Request&) { night.net = night.asked.size() > away ? Net::Ok : Net::Offline; };
        night->onWait = [&] {
            CHECK(night.order() == (Strings{"2", "1"}));
            CHECK((night->queue.line() == Line::Running) == (night.asked.size() > away));
        };
        night->run();
        Strings wanted(away + 2, "2");
        wanted.push_back("1");
        CHECK(night.fetched() == wanted);
        std::vector<int> waits = all_waits(away);
        waits.push_back(5);
        CHECK(night->waits == waits && night->all_ready() && night.rejoins.size() == away / 3);
    }
}

TEST(a_returning_network_costs_no_turn_and_no_place_at_the_top) {
    Night night;
    Item large = small_game(night.http, 1);
    large.place.files[0].first.size = 100ull << 20;
    night.stalls(large);
    night->queue.add({large});
    night->queue.to_top("1");
    night.onAsk = [&](const rb::Request&) { night.net = night.asked.size() > 3 ? Net::Ok : Net::Offline; };
    night->onWait = [&] {
        if (night.asked.size() == 4) night->stop = true;
    };
    night->run();
    night->queue.add({small_game(night.http, 2)});
    CHECK(night.order() == (Strings{"1", "2"}));

    // All three turns are still there, and then the next game has its turn.
    Night other;
    const Item bad = small_game(other.http, 1), good = small_game(other.http, 2);
    other.stalls(bad);
    other->queue.add({bad, good});
    other.onAsk = [&](const rb::Request&) { other.net = other.asked.size() > 3 ? Net::Ok : Net::Offline; };
    other->run();
    CHECK(other.fetched() == (Strings{"1", "1", "1", "1", "1", "2", "1", "1"}));
    CHECK(other.gave_up("1") && other.complete(good));
}

TEST(a_returning_network_does_not_blame_the_next_game) {
    Night night;
    const Item one = small_game(night.http, 1), two = small_game(night.http, 2), three = small_game(night.http, 3);
    night->queue.add({one, two, three});
    night.http.next = {2, FetchEnd::Offline};
    night.onAsk = [&](const rb::Request&) { night.net = night.asked.size() > 1 ? Net::Ok : Net::Offline; };
    night->onWait = [&] {
        if (night->waited == 1) night->queue.pause("1");
    };
    night->run();
    CHECK(night.fetched() == (Strings{"1", "2", "2", "3"}) && night.complete(two) && night.complete(three));
}

TEST(a_game_that_is_cut_is_tried_again_first) {
    for (const bool away : {false, true}) {
        Night night;
        const Item one = small_game(night.http, 1, 200), two = small_game(night.http, 2, 100);
        night.http.dropAfter = 100;
        night->queue.add({one, two});
        // The first attempt gets some bytes, the second none. Only when nothing answered in between is that no turn.
        night.onAsk = [&](const rb::Request&) { night.net = away && night.asked.size() == 1 ? Net::Offline : Net::Ok; };
        night.http.onFetch = [&] {
            if (night.http.fetches.size() == 2) night.http.next = {FetchEnd::Offline};
        };
        night->run();
        CHECK(night.fetched() == (away ? Strings{"1", "1", "1", "2"} : Strings{"1", "1", "2", "1"}));
        CHECK(night->all_ready() && night->waits.at(0) == 5);
    }
}

TEST(only_a_good_answer_blames_the_game) {
    struct Case {
        Net net;
        long status;
        bool rejoins;
    };
    for (const auto& [net, status, rejoins] : std::vector<Case>{{Net::Offline, 0, true},
                                                               {Net::BadCertificate, 0, true},
                                                               {Net::Offline, 200, true},
                                                               {Net::Ok, 502, false},
                                                               {Net::Ok, 503, false},
                                                               {Net::Ok, 404, false},
                                                               {Net::Ok, 401, false},
                                                               {Net::Redirected, 302, false},
                                                               {Net::TooLarge, 200, false},
                                                               {Net::NoMemory, 0, false}}) {
        Night night;
        night.net = net;
        night.status = status;
        night.http.next = {30, FetchEnd::Offline};
        night->queue.add({small_game(night.http, 1), small_game(night.http, 2)});
        night->run();
        CHECK(night->all_ready() && night.fetched().at(29) == "1" && night->waits == all_waits(30));
        CHECK(night.rejoins.size() == (rejoins ? 10u : 0u));
    }
}

TEST(short_memory_for_the_question_blames_nobody) {
    Night night;
    night.http.next = {10, FetchEnd::Offline};
    night.onAsk = [](const rb::Request&) { throw std::bad_alloc(); };
    night->queue.add({small_game(night.http, 1)});
    night->run();
    CHECK(night->all_ready() && night.rejoins.empty() && night->waits == all_waits(10));
}

TEST(any_answer_starts_the_count_for_joining_again) {
    Night night;
    night->queue.add({small_game(night.http, 1)});
    night.http.next = {6, FetchEnd::Offline};
    night.onAsk = [&](const rb::Request&) {
        night.net = night.asked.size() == 3 ? Net::Ok : Net::Offline;
        night.status = 502;
    };
    night->run();
    CHECK(night.rejoins == std::vector<size_t>{6} && night->all_ready());

    // An answer to the download counts too, and so do bytes.
    for (const bool withBytes : {false, true}) {
        Night other;
        other.net = Net::Offline;
        other->queue.add({small_game(other.http, 1)});
        other.http.dropAfter = 100;
        other.http.next = {FetchEnd::Offline, FetchEnd::Offline};
        if (!withBytes) other.http.next.push_back(FetchEnd::ServerBusy);
        other.http.onFetch = [&] {
            const size_t now = other.http.fetches.size();
            if (now == 4 || now == 5) other.http.next = {FetchEnd::Offline};
        };
        other->run();
        // With bytes the third one is lost in the middle, and is itself the first of the next three.
        if (withBytes) CHECK(other.rejoins == std::vector<size_t>{5});
        else CHECK(other.rejoins.empty());
        CHECK(other->all_ready());
    }
}

TEST(a_busy_server_and_a_certificate_are_as_on_the_ps3) {
    {
        Night night;
        const std::vector<Item> games = {small_game(night.http, 1), small_game(night.http, 2), small_game(night.http, 3)};
        night.http.refuses[address(games[0])] = FetchEnd::ServerBusy;
        night->queue.add(games);
        night->run();
        CHECK(night.complete(games[1]) && night.complete(games[2]) && night.gave_up("1"));
        CHECK(night.http.fetches.size() == 5 + 2 + 5 && night.asked.empty());
    }
    for (const FetchEnd end : {FetchEnd::ServerBusy, FetchEnd::BadCertificate}) {
        Night night;
        night.http.next = {60, end};
        night->queue.add({small_game(night.http, 1)});
        night->onWait = [&] { CHECK(night->reason("1").empty() == (end == FetchEnd::ServerBusy)); };
        night->run();
        CHECK(night->all_ready() && night->waits == all_waits(60) && night.asked.empty() && night.rejoins.empty());
    }
}

// ---- Joining again, and the player meanwhile

TEST(the_queue_can_be_used_while_the_network_is_joined) {
    Night night;
    night.net = Net::Offline;
    const Item two = small_game(night.http, 2);
    night->queue.add({small_game(night.http, 1), two});
    night.http.next = {3, FetchEnd::Offline};
    int joined = 0;
    night->queue.on_rejoin([&] {
        ++joined;
        std::promise<void> answered;
        std::future<void> all = answered.get_future();
        std::thread other([&] {
            CHECK(night->queue.items().size() == 2);
            night->queue.to_top("2");
            night->queue.pause("1");
            (void)night->queue.line();
            answered.set_value();
        });
        if (all.wait_for(std::chrono::seconds(20)) != std::future_status::ready) {
            std::printf("  the queue's lock was held\n");
            std::_Exit(1);
        }
        other.join();
    });
    night->run();
    CHECK(joined == 1 && night->state("1") == State::Paused && night.complete(two));
    CHECK((night->waits == std::vector{5, 10}));  // the pause ended it at once
}

TEST(a_joined_network_ends_the_wait) {
    Night night;
    night.net = Net::Offline;
    night->queue.add({small_game(night.http, 1)});
    night.http.next = {4, FetchEnd::Offline};
    night->queue.on_rejoin([&] { night->queue.network_back(); });
    night->run();
    CHECK(night->all_ready() && (night->waits == std::vector{5, 10, 1, 5}));
}

namespace {
const std::vector<std::function<void(Night&)>> interruptions = {
    [](Night& night) { night->stop = true; }, [](Night& night) { night->queue.pause_all(); },
    [](Night& night) { night->queue.pause("1"); }, [](Night& night) { night->queue.remove("1"); }};
}  // namespace

TEST(interrupted_while_the_server_is_asked) {
    for (const Net net : {Net::Ok, Net::Offline})
        for (const auto& interrupt : interruptions) {
            Night night;
            night.net = net;
            night->queue.add({small_game(night.http, 1)});
            night.http.next = {9, FetchEnd::Offline};
            int looks = 0;
            night.onAsk = [&](const rb::Request& request) {
                if (night.asked.size() < 3) {
                    night.net = Net::Offline;
                    return;
                }
                night.net = net;
                CHECK(request.keepGoing && request.keepGoing());
                interrupt(night);
                while (request.keepGoing() && looks < 100) ++looks;
            };
            night->run();
            CHECK(looks == 0 && night.asked.size() == 3 && night.rejoins.empty());
            CHECK((night->waits == std::vector{5, 10}));
            for (const Item& item : night->queue.items()) CHECK(item.state == State::Waiting || item.state == State::Paused);
        }
}

TEST(interrupted_while_the_queue_waits) {
    for (const Net net : {Net::Ok, Net::Offline})
        for (const auto& interrupt : interruptions) {
            Night night;
            night.net = net;
            const Item one = small_game(night.http, 1);
            night.stalls(one);
            night->queue.add({one});
            night->onWait = [&] {
                if (night->waited == 8) interrupt(night);
            };
            night->run();
            CHECK(night->waited == 8 && night.http.fetches.size() == 2);
        }
}

TEST(the_lease_is_kept_while_the_server_is_asked) {
    Night night;
    night.net = Net::Offline;
    night->queue.add({small_game(night.http, 1)});
    night.http.next = {FetchEnd::Offline};
    std::string before;
    night.onAsk = [&](const rb::Request& request) {
        for (int second = 0; second < 40; ++second) {
            ++night.clock;
            CHECK(request.keepGoing());
            if (second % 4 != 3) continue;
            CHECK(night.content(leaseFile) != before);
            before = night.content(leaseFile);
        }
    };
    night->run();
    CHECK(night->all_ready());
}

// ---- The real connection

// The PSP can sleep in the middle of the look, and another program has the lease when it wakes up.
TEST(a_lease_lost_during_the_look_at_the_stick) {
    for (const bool beforeBlock : {false, true}) {
        World world(1 << 30);
        const Item one = small_game(world.http, 1);
        world->queue.add({one});
        std::string lease;
        bool sleeps = false;
        world.files.before = [&](std::string_view call, const std::string& path) {
            if (!sleeps || call != "read" || path != data + "/install-id.txt") return;
            sleeps = false;
            world.clock += 20;
            lease = "helper\t" + std::to_string(world.clock) + "\t99\theld\n";
            world.put(leaseFile, lease);
        };
        (beforeBlock ? world.http.beforeSink : world.http.onChunk) = [&](size_t sent) {
            if (sent != 400) return;
            ++world.clock;
            sleeps = true;
        };
        world->run();
        CHECK(!lease.empty() && world.content(leaseFile) == lease);
        CHECK(world.content(folder + "game1.sfc.part").size() == 400 && world->state("1") != State::Ready);
    }
}

TEST(a_real_question_can_be_stopped) {
    CHECK(rb::noDataSeconds == 20);
    const char* const port = std::getenv("RB_PORT_MAIN");
    CHECK(port != nullptr);
    if (!port) return;
    const auto http = rb::curl_http("");
    rb::Request request;
    request.method = "GET";
    request.url = "http://127.0.0.1:" + std::string(port) + "/silent/file/10/question";
    int looks = 0;
    request.keepGoing = [&] { return ++looks < 5; };
    rb::Reply reply;
    const auto start = std::chrono::steady_clock::now();
    CHECK(http->send(request, reply) == Net::Stopped && looks == 5);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
}

// The same with what the log needs. The question's own keepGoing and the app's stop each end it.
TEST(a_stopped_question_is_noted) {
    const char* const port = std::getenv("RB_PORT_MAIN");
    CHECK(port != nullptr);
    if (!port) return;
    std::atomic<bool> stop = false;
    rb::Activity activity;
    const auto http = rb::curl_http("", &stop, &activity);
    rb::Request request;
    request.method = "GET";
    request.url = "http://127.0.0.1:" + std::string(port) + "/silent/file/10/noted";
    rb::Reply reply;
    int number = 0;
    for (const bool byStop : {false, true}) {
        // Only once the server is the one that is waited for.
        request.keepGoing = [&] {
            const bool waits = activity.now().step == rb::Step::FirstByte;
            if (waits && byStop) stop = true;
            return byStop || !waits;
        };
        CHECK(http->send(request, reply) == Net::Stopped);
        const rb::Activity::Request last = activity.ended();
        CHECK(activity.now().step == rb::Step::None);
        CHECK(last.number == ++number && last.step == rb::Step::FirstByte && last.code == 42);  // CURLE_ABORTED_BY_CALLBACK
    }
}

TEST_MAIN
