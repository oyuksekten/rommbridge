#include "../core/source/lock.hpp"
#include "queue_tools.hpp"
#include "short_memory.hpp"

#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace {
const std::string partOf1 = roms + "game1.sfc.part";
std::vector<int> all_waits(size_t count) {
    std::vector<int> result = {5, 10, 20, 40};
    result.resize(count, 60);
    return result;
}
}  // namespace

namespace {
// The app and the menu helper on the same disk.
struct Both {
    MemoryFiles files;
    FakeHttp appHttp, helperHttp;
    uint64_t clock = 1'700'000'000;
    Console app{files, appHttp, clock, 100, "app"};
    Console helper{files, helperHttp, clock, 100, "helper"};
    std::string content(const std::string& path) { return files.files.contains(path) ? files.files[path].data : ""; }
};
}  // namespace

// ---- What the player can see of the file that is on its way

TEST(says_which_file_is_on_its_way) {
    World world;
    const Item one = game(world.http, 1, {{"a.sfc", bytes(300'000, 1)}, {"b.sfc", bytes(200'000, 2)}});
    world.http.chunk = 100'000;
    CHECK(one.file == -1);
    world->queue.add({one});
    std::vector<int> fetched;
    world.http.onFetch = [&] {
        fetched.push_back(world->item("1").file);
        CHECK(world->item("1").checked == 0);
    };
    struct Seen {
        int file;
        uint64_t checked;
        bool operator==(const Seen&) const = default;
    };
    std::vector<Seen> seen;
    int saves = 0, savesBefore = 0;
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "write_atomic" && path == queueFile) ++saves;
        if (call != "read" || !path.ends_with(".part")) return;
        const Item now = world->item("1");
        CHECK(now.state == State::Checking && now.done >= 300'000);
        if (!seen.empty() && seen.back().file == now.file) CHECK(saves == savesBefore);  // not for progress alone
        savesBefore = saves;
        seen.push_back({now.file, now.checked});
        if (seen.size() % 2 == 0) ++world.clock;
    };
    world->run();
    CHECK((fetched == std::vector{0, 1}));
    // At most once a second.
    constexpr uint64_t piece = 64 * 1024;
    CHECK((seen == std::vector<Seen>{{0, 0}, {0, 0}, {0, 2 * piece}, {0, 2 * piece}, {0, 4 * piece}, {1, 0}, {1, piece}, {1, piece}, {1, 3 * piece}}));
    CHECK(world->all_ready() && world->item("1").file == -1 && world->item("1").checked == 0);
}

TEST(no_file_is_on_its_way_after_a_pause) {
    World world;
    world.http.chunk = 100'000;
    world->queue.add({game(world.http, 1, {{"a.sfc", bytes(300'000, 1)}, {"b.sfc", bytes(300, 2)}})});
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "read" || !path.ends_with(".part")) return;
        ++world.clock;
        if (world->item("1").checked > 0) world->queue.pause("1");
    };
    world->run();
    CHECK(world->state("1") == State::Paused && world->item("1").file == -1 && world->item("1").checked == 0);
}

// ---- Order and server answers

TEST(runs_all_in_order) {
    World world;
    const std::vector<Item> games = {game(world.http, 3), game(world.http, 1), game(world.http, 2)};
    world->queue.add(games);
    CHECK(world->item("3").total == 1000 && world->item("3").done == 0);
    world->run();
    CHECK(world->all_ready());
    CHECK(world->queue.line() == Line::Idle);
    CHECK(world.http.fetches.size() == 3);
    for (size_t i = 0; i < 3; ++i) {
        CHECK(world.complete(games[i]));
        CHECK(world.http.fetches[i].url == address(games[i]));
        CHECK(world.http.fetches[i].bearer == token);
        CHECK(!world->item(games[i].id).sizeOnly);
    }
}

TEST(one_404_does_not_stop_the_rest) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2), game(world.http, 3)};
    world.http.served.erase(address(games[1]));
    world->queue.add(games);
    world->run();
    CHECK(world.complete(games[0]) && world.complete(games[2]));
    CHECK(world->state("2") == State::NeedsAttention && world->reason("2") == "No longer on the server");
}

TEST(server_restart) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2), game(world.http, 3)};
    world.http.next = {4, FetchEnd::ServerBusy};
    world->onWait = [&] {
        CHECK(world->queue.line() == Line::WaitingForNetwork);
        CHECK(world->state("1") == State::Waiting);
    };
    world->queue.add(games);
    world->run();
    CHECK(world->all_ready());
    CHECK(world->waits == (std::vector<int>{5, 10, 20, 40}));
}

TEST(offline_never_fails_items) {
    World world;
    world.http.next = {50, FetchEnd::Offline};
    world->queue.add({game(world.http, 1), game(world.http, 2), game(world.http, 3)});
    world->onWait = [&] {
        for (const Item& item : world->queue.items())
            CHECK((item.state == State::Waiting || item.state == State::Downloading) && item.reason.empty());
        CHECK(world->queue.line() == Line::WaitingForNetwork);
    };
    world->run();
    CHECK(world->waits == all_waits(50));
    CHECK(world->all_ready());
}

TEST(received_bytes_start_the_waits_again) {
    World world;
    world.http.next = {3, FetchEnd::Offline};
    world.http.dropAfter = 400;
    const Item one = game(world.http, 1);
    world->queue.add({one});
    world->run();
    CHECK(world->waits == (std::vector<int>{5, 10, 20, 5, 5}));
    CHECK(world.http.fetches[4].offset == 400 && world.http.fetches[5].offset == 800);
    CHECK(world.complete(one));
}

TEST(short_memory_in_a_callback_waits) {
    // Before the first byte, and later on, where the waits begin again.
    for (const int good : {0, 5}) {
        World world(1 << 20);
        const Item one = game(world.http, 1);
        world->queue.add({one});
        int left = good, thrown = 0;
        world.files.before = [&](std::string_view call, const std::string& path) {
            if (call != "append" || path != partOf1 || thrown == 4 || left-- > 0) return;
            ++thrown;
            throw std::bad_alloc();
        };
        world->onWait = [&] { CHECK(world->state("1") == State::Waiting && world->reason("1").empty()); };
        world->run();
        CHECK(thrown == 4 && (world->waits == std::vector{5, 10, 20, 40}));
        CHECK(world.http.fetches.size() == 5 && world.complete(one));
        CHECK(world.http.fetches[1].offset == static_cast<uint64_t>(good) * 40);
    }
}

TEST(short_memory_while_saving_waits) {
    World world(1 << 20);
    const Item one = game(world.http, 1);
    world->queue.add({one});
    world.http.dropAfter = 400;
    bool thrown = false;
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (thrown || call != "write_atomic" || path != queueFile || world.http.fetches.empty()) return;
        thrown = true;
        throw std::bad_alloc();
    };
    world->run();
    CHECK(thrown && world.complete(one) && world->waits.size() == world.http.fetches.size() - 1);
}

namespace {
bool of_the_queue(const std::string& path) { return path == queueFile || path == leaseFile || path == data + "/queue.ask"; }
}  // namespace

TEST(short_memory_while_asked_to_go_on_changes_nothing) {
    // The lease is renewed and the player's changes are saved while bytes arrive, and while they are checked.
    for (const std::string call : {"write_atomic", "read"}) {
        for (const bool checking : {false, true}) {
            World world(1 << 20);
            const Item one = game(world.http, 1, 200'000), two = game(world.http, 2);
            world.http.chunk = 20'000;
            world->queue.add({one});
            int thrown = 0;
            world.http.onChunk = [&](size_t sent) {
                if (sent == 100'000) world->queue.add({two});
                ++world.clock;
            };
            world.files.before = [&](std::string_view now, const std::string& path) {
                if (now == "read" && path == partOf1) ++world.clock;
                const bool here = world->state("1") == (checking ? State::Checking : State::Downloading);
                if (!here || now != call || !of_the_queue(path) || world.http.fetches.empty() || thrown == 3) return;
                ++thrown;
                throw std::bad_alloc();
            };
            world->run();
            CHECK(thrown == 3 && world.complete(one) && world.complete(two) && world->all_ready());
            CHECK(world.http.fetches.size() == 2 && world->waited == 0);  // nothing was interrupted
        }
    }
}

TEST(short_memory_for_long_gives_the_lease_up) {
    // Another program may have the lease after 10 seconds without a sign.
    World world(1 << 20);
    const Item one = game(world.http, 1);
    world->queue.add({one});
    bool shortOfMemory = true;
    world.http.onChunk = [&](size_t) { ++world.clock; };
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (shortOfMemory && call == "write_atomic" && path == leaseFile && !world.http.fetches.empty()) throw std::bad_alloc();
    };
    const uint64_t begin = world.clock;
    world->run();
    CHECK(world.clock - begin <= 10 && world->state("1") == State::Waiting && world->reason("1").empty());
    shortOfMemory = false;
    world->run();
    CHECK(world.complete(one) && world->all_ready());
}

TEST(short_memory_in_the_fetch_itself_waits) {
    World world;
    const Item one = game(world.http, 1);
    world->queue.add({one});
    int thrown = 0;
    world.http.onFetch = [&] {
        if (thrown++ < 2) throw std::bad_alloc();
    };
    world->run();
    CHECK((world->waits == std::vector{5, 10}) && world.http.fetches.size() == 3 && world.complete(one));
}

TEST(short_memory_anywhere_ends_only_the_run) {
    // Each call to the drive in turn, whatever it is for.
    const std::string final = roms + "game1.sfc";
    int places = 0;
    for (int at = 0; at < 500; ++at) {
        World world;
        Item one = game(world.http, 1, {{"game1.sfc", bytes(300, 1)}, {"game1.srm", bytes(120, 2)}});
        one.replace = true;
        world.put(final, "old");
        world->queue.add({one});
        int calls = 0;
        bool thrown = false, open = false, openAtLease = false;
        world.files.before = [&](std::string_view call, const std::string& path) {
            if (call == "append") open = true;
            if (call == "drop") open = false;
            if (path == leaseFile) openAtLease = open;
            if (calls++ != at || call == "drop") return;
            thrown = true;
            throw std::bad_alloc();
        };
        world->run();
        CHECK(!open && !openAtLease);  // no bytes can come after the lease is given back
        if (!thrown && calls <= at) break;
        if (!thrown) continue;
        ++places;
        const Item now = world->item("1");
        CHECK(now.state == State::Ready || (now.state == State::Waiting && now.reason.empty() && now.file == -1));
        // It has waited, and another program could have the lease meanwhile.
        if (now.state != State::Ready) CHECK(world->waited >= 5);
        for (int run = 0; run < 2; ++run) world->run();
        CHECK(world.complete(one) && world->all_ready());
        CHECK(world.content(leaseFile).ends_with("free\n"));
        if (check::failed) {
            std::printf("  call %d\n", at);
            break;
        }
    }
    CHECK(places > 40 && places < 500);
}

TEST(ready_only_once_it_is_saved) {
    // The record of the finished game can't be saved, for want of memory or because of the drive.
    for (const bool memory : {true, false}) {
        World world;
        const Item one = game(world.http, 1);
        world->queue.add({one});
        bool placed = false, failed = false;
        world.files.before = [&](std::string_view call, const std::string& path) {
            placed = placed || (call == "rename" && path == partOf1);
            if (placed && !failed) CHECK(world->state("1") != State::Ready);
            if (!placed || failed || call != "write_atomic" || path != queueFile) return;
            failed = true;
            if (memory) throw std::bad_alloc();
            world.files.failAt = world.files.calls + 1;
        };
        world->onWait = [&] { CHECK(world->state("1") == State::Waiting && world->reason("1").empty()); };
        world->run();
        CHECK(failed && world->state("1") == State::Waiting);
        world->run();
        CHECK(world.complete(one) && world->all_ready());
        world->queue.remove("1");
        world->run();
        CHECK(world.content(roms + "game1.sfc") == bytes(1000, 1));
    }
}

TEST(a_change_without_memory_changes_nothing) {
    // Each allocation of a change in turn. What the player sees and what the next run reads always agree.
    using Act = void (*)(World&, const Item&);
    const Act acts[] = {[](World& world, const Item& added) { world->queue.add({added}); },
                        [](World& world, const Item&) { world->queue.add({world->item("a longer id than fits")}); },
                        [](World& world, const Item&) { world->queue.pause("1"); },
                        [](World& world, const Item&) { world->queue.resume("2"); },
                        [](World& world, const Item&) { world->queue.remove("a longer id than fits"); },
                        [](World& world, const Item&) { world->queue.pause_all(); }};
    const auto seen = [](World& world) {
        std::string text;
        for (const Item& item : world->queue.items())
            text += item.id + " " + std::to_string(static_cast<int>(item.state)) + " " + item.reason + "\n";
        return text;
    };
    for (const Act act : acts) {
        bool done = false;
        for (int good = 0; good < 200 && !done; ++good) {
            World world;
            Item first = game(world.http, 1), second = game(world.http, 2), clash = game(world.http, 3);
            clash.id = "a longer id than fits";
            clash.place = first.place;
            Item licence = only_licence(store_game(world.http, 4)), whole = store_game(world.http, 4);
            world->queue.add({first, second, clash, licence});
            // With these there are 8 changes, so that one more needs memory.
            for (int i = 0; i < 4; ++i) world->queue.pause("2");
            const std::string before = seen(world);
            bool threw = false;
            try {
                const ShortMemory memory(good);
                act(world, whole);
            } catch (const std::bad_alloc&) {
                threw = true;
            }
            done = !ShortMemory::failed();
            CHECK(threw != done);
            const std::string after = seen(world);
            CHECK(threw == (after == before));
            world->account.token.clear();  // so that a run only reads and saves
            world->run();
            CHECK(seen(world) == after);
            world.start();
            CHECK(seen(world) == after);
        }
        CHECK(done);
    }
}

TEST(stops_while_it_waits_for_memory) {
    World world;
    world->queue.add({game(world.http, 1)});
    world.files.before = [&](std::string_view call, const std::string&) {
        if (call == "rename") throw std::bad_alloc();
    };
    world->onWait = [&] { world->stop = true; };
    world->run();
    CHECK(world->waited == 1);
}

TEST(knows_the_bytes_of_each_file) {
    World world;
    const Item one = game(world.http, 1, {{"a.sfc", bytes(400, 1)}, {"b.sfc", bytes(400, 2)}});
    world->queue.add({one});
    CHECK((world->item("1").fileDone == std::vector<uint64_t>{0, 0}));
    const auto pause_at = [&](const char* name, size_t at) {
        world.http.beforeSink = [&world, name, at](size_t sent) {
            if (world.http.fetches.back().url.find(name) != std::string::npos && sent == at) world->queue.pause("1");
        };
        world->run();
        world.http.beforeSink = {};
    };
    pause_at("b.sfc", 200);
    CHECK((world->item("1").fileDone == std::vector<uint64_t>{400, 200}));
    // The first one is lost, and starts again.
    world.files.files.erase(roms + "a.sfc.part");
    world->queue.resume("1");
    pause_at("a.sfc", 80);
    CHECK((world->item("1").fileDone == std::vector<uint64_t>{80, 200}) && world->item("1").done == 280);
    world->queue.resume("1");
    world->run();
    CHECK(world.complete(one) && (world->item("1").fileDone == std::vector<uint64_t>{400, 400}));
}

TEST(time_at_the_drive_is_not_the_servers) {
    World world(1 << 20);
    const Item one = game(world.http, 1);
    world->queue.add({one});
    const auto silent = [&] { return world->item("1").silent; };
    const auto quiet = [&](int seconds) {
        for (int i = 0; i < seconds; ++i) {
            ++world.clock;
            world.http.idle();
        }
    };
    bool slow = false;
    int slowCalls = 0;
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (!slow || (call != "append" && call != "flush" && call != "write_atomic")) return;
        if (path != partOf1 && path != leaseFile && path != queueFile) return;
        const int before = silent();
        world.clock += 5;
        CHECK(silent() == before);  // also while it lasts
        ++slowCalls;
    };
    world.http.onChunk = [&](size_t sent) {
        if (sent == 0) {
            quiet(4);
            CHECK(silent() == 4);  // since the request
        } else if (sent == 400) {
            CHECK(silent() == 0);
            quiet(4);
            CHECK(silent() == 4);
            slow = true;
            quiet(1);  // the lease takes 5 seconds
            slow = false;
            world.http.idle();
            CHECK(silent() == 5 && slowCalls == 1);
        } else if (sent == 440) {
            CHECK(silent() == 0);
            slow = true;  // this chunk takes long to write
        } else if (sent == 480) {
            slow = false;
            CHECK(slowCalls >= 2 && silent() == 0);
            quiet(2);
            CHECK(silent() == 2);
        }
    };
    world->run();
    CHECK(world.complete(one) && silent() == 0);
}

TEST(always_refused_file_does_not_block_the_night) {
    for (const FetchEnd end : {FetchEnd::ServerBusy, FetchEnd::Redirected}) {
        World world;
        const std::vector<Item> games = {game(world.http, 1), game(world.http, 2), game(world.http, 3)};
        world.http.refuses[address(games[0])] = end;
        world->queue.add(games);
        world->run();
        CHECK(world.complete(games[1]) && world.complete(games[2]));
        CHECK(world->state("1") == State::NeedsAttention && world->reason("1") == "The server couldn't send this game");
        CHECK(world.http.fetches.size() == 5 + 2 + 5);
        CHECK(world.http.fetches[5].url == address(games[1]));
        CHECK(world->waited < 200);
    }
}

TEST(refused_item_waits_for_bytes_not_for_local_work) {
    // The second game has arrived and only needs its check. That says nothing about the server.
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2, 100'000), game(world.http, 3)};
    world->queue.add({games[1]});
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "read" && path.ends_with(".part")) world->queue.pause("2");
    };
    world->run();
    world.files.before = {};
    CHECK(world->item("2").done == 100'000 && world->state("2") == State::Paused);
    world->queue.add({games[0], games[2]});
    world.http.next = {25, FetchEnd::ServerBusy};
    world->onWait = [&] {
        if (world->waited == 60) world->queue.resume("2");
        CHECK(world->state("1") != State::NeedsAttention && world->state("3") != State::NeedsAttention);
    };
    world->run();
    CHECK(world->all_ready());
}

TEST(long_server_restart_fails_nobody) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2), game(world.http, 3)};
    world.http.next = {40, FetchEnd::ServerBusy};
    world->queue.add(games);
    world->run();
    CHECK(world->all_ready());
}

TEST(refused_alone_is_tried_without_end) {
    World world;
    const Item one = game(world.http, 1);
    world.http.next = {60, FetchEnd::ServerBusy};
    world->queue.add({one});
    world->run();
    CHECK(world.complete(one));
    CHECK(world->waits == all_waits(60));
}

TEST(bad_certificate_waits_and_explains) {
    World world;
    world.http.next = {7, FetchEnd::BadCertificate};
    world->queue.add({game(world.http, 1), game(world.http, 2)});
    world->onWait = [&] {
        CHECK(world->reason("1") == "Check the PS3's date and time, then the server's certificate");
        CHECK(world->state("1") == State::Waiting && world->queue.line() == Line::WaitingForNetwork);
    };
    world->run();
    CHECK(world->all_ready() && world->reason("1").empty());
    CHECK(world->waits == all_waits(7));
}

TEST(signed_out_stops_line) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2), game(world.http, 3)};
    world.http.dropAfter = 320;
    world->queue.add(games);
    world->onWait = [&] { world.http.next = {FetchEnd::Unauthorized}; };
    world->run();
    CHECK(world->queue.line() == Line::SignedOut);
    CHECK(world.content(partOf1) == bytes(1000, 1).substr(0, 320));
    CHECK(world.http.fetches.size() == 2);
    for (const Item& item : world->queue.items()) CHECK(item.state == State::Waiting);

    world->run();
    CHECK(world->queue.line() == Line::SignedOut && world.http.fetches.size() == 2);
    world->account.token.clear();
    world->run();
    CHECK(world->queue.line() == Line::SignedOut && world.http.fetches.size() == 2);

    world->account.token = "no server";
    world->account.origin.clear();
    world->run();
    CHECK(world->queue.line() == Line::SignedOut && world.http.fetches.size() == 2);

    world->account.origin = server;
    world->account.token = "another";
    world->onWait = {};
    world.http.next.clear();
    world->run();
    CHECK(world.http.fetches[2].offset == 320 && world.http.fetches[2].bearer == "another");
    CHECK(world->all_ready() && world->queue.line() == Line::Idle);
}

TEST(changed_on_server) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2), game(world.http, 3)};
    world.http.dropAfter = 480;
    world->queue.add(games);
    world->onWait = [&] {
        world.http.served[address(games[0])] = {bytes(1000, 1), "\"v2\""};
        world.http.dropAfter = 0;
    };
    world->run();
    CHECK(world->state("1") == State::NeedsAttention && world->reason("1") == "It changed on the server");
    CHECK(world.content(partOf1).size() == 480);
    CHECK(world.complete(games[1]) && world.complete(games[2]));

    world->run();
    CHECK(world->state("1") == State::NeedsAttention);
    world->queue.resume("1");
    world->run();
    CHECK(world.http.fetches.back().offset == 0);
    CHECK(world.complete(games[0]) && world->all_ready());
}

TEST(other_server_is_left_alone) {
    World world;
    Item other = game(world.http, 1);
    other.origin = "https://other.example/romm";
    world->queue.add({other, game(world.http, 2)});
    CHECK(world->item("1").origin == "https://other.example:443" && world->item("2").origin == server);
    world->run();
    CHECK(world->state("1") == State::Waiting && world->reason("1") == "This game is on another RomM server");
    CHECK(world->state("2") == State::Ready && world.http.fetches.size() == 1);
    CHECK(world->queue.line() == Line::Idle);

    world.start();
    world->account.origin = "https://other.example:443";
    world->account.token = "other token";
    world.http.served["https://other.example:443" + address(other).substr(server.size())] = {bytes(1000, 1)};
    world->run();
    CHECK(world->all_ready() && world->reason("1").empty());
    CHECK(world.http.fetches.size() == 2 && world.http.fetches[1].bearer == "other token");
    CHECK(world.http.fetches[1].url.starts_with("https://other.example:443/"));
}

TEST(new_account_during_a_download) {
    World world;
    world->queue.add({game(world.http, 1)});
    world.http.dropAfter = 200;
    world->onWait = [&] { world->account.origin = "http://other.example:80"; };
    world->run();
    CHECK(world.http.fetches.size() == 1);
    CHECK(world->state("1") == State::Waiting && world->item("1").done == 200);
}

const std::string moved = "https://moved.example:443";
void serve_moved(World& world, const Item& item, const std::string& file) {
    world.http.served[moved + address(item).substr(server.size())] = {file};
}

TEST(a_server_with_another_address) {
    World world;
    Item other = game(world.http, 4);
    other.origin = "https://other.example";
    const Item first = game(world.http, 1), second = game(world.http, 2);
    world->queue.add({game(world.http, 3)});
    world->run();
    world->queue.clear_finished({"3"});
    world->queue.add({first, second, other});
    world->queue.pause("2");
    world.http.dropAfter = 200;
    // While a download waits for the old address.
    world->onWait = [&] {
        world.http.dropAfter = 0;
        serve_moved(world, first, bytes(1000, 1));
        world->account.origin = moved;
        world->queue.move_server(server, moved);
        world->onWait = {};
    };
    world->run();
    CHECK(world->state("1") == State::Ready && world->item("1").origin == moved && world->reason("1").empty());
    const rb::Fetch& last = world.http.fetches.back();
    CHECK(last.offset == 200 && last.url.starts_with(moved + "/"));
    CHECK(world->state("2") == State::Paused && world->item("2").origin == moved);
    CHECK(world->item("4").origin == "https://other.example:443");
    const auto finished = world->queue.finished_in(world->item("1").place.files.at(0).second.folder);
    CHECK(finished.size() == 2);
    for (const rb::Finished& one : finished) CHECK(one.origin == moved);
    CHECK(world->queue.saved());

    world.start();
    world->account.origin = moved;
    CHECK(world->item("1").origin == moved && world->item("2").origin == moved);
    world->queue.move_server(server, moved);  // again, as after a power loss
    world->run();
    CHECK(world->item("1").origin == moved && world->item("4").origin == "https://other.example:443" && world->queue.saved());
}

TEST(a_server_with_another_address_before_the_queue_was_read_again) {
    World world;
    const Item item = game(world.http, 1);
    world->queue.add({item});
    world->account.origin = moved;
    world->run();
    CHECK(world->reason("1") == "This game is on another RomM server");
    world->queue.move_server(server, moved);
    CHECK(world->item("1").origin == moved && world->reason("1").empty() && !world->queue.saved());
    serve_moved(world, item, bytes(1000, 1));
    world->run();  // which reads queue.tsv, where the old address still is
    CHECK(world->all_ready() && world->item("1").origin == moved);
}

TEST(a_sign_in_that_the_old_address_refused) {
    World world;
    const Item item = game(world.http, 1);
    world->queue.add({item});
    world.http.next = {FetchEnd::Unauthorized};
    world->run();
    CHECK(world->queue.line() == Line::SignedOut);
    serve_moved(world, item, bytes(1000, 1));
    world->account.origin = moved;
    world->queue.move_server(server, moved);
    world->run();
    CHECK(world->all_ready());
}

// ---- Files

TEST(damaged) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2), game(world.http, 3)};
    world.http.served[address(games[0])].content[500] ^= 1;
    world->queue.add(games);
    world->run();
    CHECK(world->state("1") == State::NeedsAttention && world->reason("1") == "The download was damaged");
    CHECK(!world.has(roms + "game1.sfc"));
    CHECK(world.complete(games[1]) && world.complete(games[2]));

    world.http.served[address(games[0])].content[500] ^= 1;
    world->queue.resume("1");
    world->run();
    CHECK(world.http.fetches.back().offset == 0 && world.complete(games[0]));
}

TEST(size_only) {
    World world;
    Item two = game(world.http, 1, {{"a.sfc", bytes(300, 1)}, {"b.zip", bytes(300, 2)}, {"c.sfc", bytes(300, 3)}});
    two.place.files[1].second.check = rb::Check::SizeOnly;
    world->queue.add({two});
    world->run();
    CHECK(world->all_ready() && world->item("1").sizeOnly);
    CHECK(world.start().item("1").sizeOnly);
}

TEST(disk_full) {
    World world;
    const std::vector<Item> games = {game(world.http, 1, 500), game(world.http, 2, 9000), game(world.http, 3, 700)};
    world.files.space = (1ull << 30) + 8000;
    world->queue.add(games);
    world->run();
    CHECK(world.complete(games[0]) && world.complete(games[2]));
    CHECK(world->state("2") == State::NeedsAttention && world->reason("2") == "Not enough space");
    CHECK(world.http.fetches.size() == 2);
}

TEST(space_is_checked_before_each_file) {
    World world;
    const Item two = game(world.http, 1, {{"a.sfc", bytes(3000, 1)}, {"b.sfc", bytes(3000, 2)}});
    world.files.space = (1ull << 30) + 5000;
    world->queue.add({two});
    world->run();
    CHECK(world->reason("1") == "Not enough space" && world->item("1").done == 3000);
    CHECK(!world.has(roms + "a.sfc") && world.http.fetches.size() == 1);
    world.files.space = (1ull << 30) + 3900;  // only the rest counts
    world->queue.resume("1");
    world->run();
    CHECK(world->all_ready() && world.http.fetches.size() == 2);
}

TEST(enormous_file_does_not_fit) {
    World world;
    Item one = game(world.http, 1);
    one.place.files[0].first.size = ~0ull;
    world->queue.add({one});
    world->run();
    CHECK(world->reason("1") == "Not enough space" && world.http.fetches.empty());
}

TEST(disk_fails_while_writing) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2)};
    world->queue.add(games);
    world.http.onChunk = [&](size_t sent) {
        if (sent == 560) world.files.failAt = world.files.calls + 1;  // the append
    };
    world.http.refuses[address(games[1])] = FetchEnd::Missing;
    world->run();
    CHECK(world->state("1") == State::NeedsAttention && world->reason("1") == "The PS3's drive couldn't save this game");
    CHECK(world.content(partOf1) == bytes(1000, 1).substr(0, 480) && world->item("1").done == 480);
    CHECK(world->reason("2") == "No longer on the server");
    world.http.onChunk = {};
    world->queue.resume("1");
    world->run();
    CHECK(world.http.fetches.back().offset == 480 && world.complete(games[0]));
}

TEST(disk_fills_up_while_writing) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2, 100)};
    world->queue.add(games);
    world.http.onChunk = [&](size_t sent) {
        if (sent == 560) world.files.space = 10;
        if (sent == 0) world.files.space = 2ull << 30;
    };
    world->run();
    CHECK(world->reason("1") == "The PS3's drive couldn't save this game");
    CHECK(world.content(partOf1).size() == 480);
}

TEST(any_single_failed_call_is_survived) {
    // Every call fails once. The queue may stop or give up on the item, but a later try must finish it.
    int total = 0;
    for (int at = 1; at == 1 || at <= total; ++at) {
        World world;
        const Item two = game(world.http, 1, {{"a.bin", bytes(300, 1)}, {"a.cue", "FILE \"a.bin\" BINARY\n"}});
        Item wanted = two;
        wanted.replace = true;
        world.put(roms + "a.bin", "old");
        world.files.failAt = at;
        world->queue.add({wanted});
        for (int i = 0; i < 4 && !world->all_ready(); ++i) {
            world->run();
            world->queue.resume("1");
        }
        world->run();
        if (!world->all_ready() || !world.complete(two)) {
            std::printf("  call %d: %s\n", at, world->reason("1").c_str());
            CHECK(false);
        }
        if (at == 1) total = world.files.calls;
    }
    CHECK(total > 60);
}

TEST(half_a_disc) {
    World world;
    const Item disc = game(world.http, 1, {{"a.cue", "FILE \"a.bin\" BINARY\n"}, {"a.bin", bytes(900, 1)}});
    CHECK(world->queue.items().empty());
    world.http.refuses[address(disc, 0)] = FetchEnd::Missing;
    world->queue.add({disc});
    world->run();
    CHECK(world->state("1") == State::NeedsAttention);
    CHECK(world.has(roms + "a.bin.part"));
    CHECK(!world.has(roms + "a.bin") && !world.has(roms + "a.cue"));
    world.http.refuses.clear();
    world->queue.resume("1");
    world->run();
    CHECK(world.complete(disc));
    CHECK(world.http.fetches.size() == 3);  // the .bin only once
}

TEST(cue_that_names_another_track) {
    for (const std::string& cue : std::vector<std::string>{"FILE \"b.bin\" BINARY\n", "REM nothing\n", "FILE \"a.cue\" BINARY\n",
                                  "FILE \"a.bin\" BINARY\n" + std::string(64 << 10, ' ')}) {
        World world;
        world->queue.add({game(world.http, 1, {{"a.bin", bytes(300, 1)}, {"a.cue", cue}}), game(world.http, 2)});
        world->run();
        CHECK(world->state("1") == State::NeedsAttention);
        CHECK(world->reason("1") == "This disc's .cue file doesn't match its other files");
        CHECK(!world.has(roms + "a.bin") && !world.has(roms + "a.cue") && world.has(roms + "a.bin.part"));
        CHECK(world->state("2") == State::Ready);
    }
}

TEST(existing_without_replace) {
    World world;
    world.put(roms + "game1.sfc", "mine");
    world->queue.add({game(world.http, 1), game(world.http, 2)});
    world->run();
    CHECK(world.content(roms + "game1.sfc") == "mine");
    CHECK(world->state("1") == State::NeedsAttention && world->reason("1") == "Already on this PS3");
    CHECK(world.http.fetches.size() == 1 && world->state("2") == State::Ready);
}

TEST(existing_since_the_download_began) {
    World world;
    const Item one = game(world.http, 1);
    world.http.onChunk = [&](size_t) { world.put(roms + "game1.sfc", "mine"); };
    world->queue.add({one});
    world->run();
    CHECK(world.content(roms + "game1.sfc") == "mine" && world->reason("1") == "Already on this PS3");
    CHECK(world.content(partOf1) == bytes(1000, 1));
    world.files.files.erase(roms + "game1.sfc");
    world->queue.resume("1");
    world->run();
    CHECK(world.complete(one) && world.http.fetches.size() == 1);
}

TEST(foreign_old_file_since_the_download_began) {
    World world;
    Item disc = game(world.http, 1, {{"a.bin", bytes(300, 1)}, {"a.cue", "FILE \"a.bin\" BINARY\n"}});
    disc.replace = true;
    world.put(roms + "a.bin", "old bin");
    world.put(roms + "a.cue", "old cue");
    world.http.onChunk = [&](size_t) { world.put(roms + "a.bin.old", "mine"); };
    world.files.before = [&](std::string_view call, const std::string&) { CHECK(call != "rename"); };
    world->queue.add({disc});
    world->run();
    CHECK(world->reason("1") == "An older file with .old after its name is in the way");
    CHECK(world.content(roms + "a.bin") == "old bin" && world.content(roms + "a.bin.old") == "mine");
}

TEST(foreign_old_file_survives_a_failed_look) {
    int total = 0;
    for (int at = 1; at == 1 || at <= total; ++at) {
        World world;
        Item one = game(world.http, 1);
        one.replace = true;
        world.put(roms + "game1.sfc.old", "mine");
        world->queue.add({one});
        world.files.failAt = at;
        for (int i = 0; i < 4 && !world->all_ready(); ++i) {
            world->run();
            world->queue.resume("1");
        }
        world->run();
        CHECK(world->all_ready() && world.content(roms + "game1.sfc") == bytes(1000, 1));
        CHECK(world.content(roms + "game1.sfc.old") == "mine");
        if (at == 1) total = world.files.calls;
    }
}

TEST(folder_with_the_games_name) {
    World world;
    Item one = game(world.http, 1), two = game(world.http, 2);
    one.replace = true;
    world.put(roms + "game1.sfc/inside", "x");
    world.put(roms + "game2.sfc/inside", "x");
    world->queue.add({one, two});
    world->run();
    for (const char* id : {"1", "2"}) {
        CHECK(world->state(id) == State::NeedsAttention);
        CHECK(world->reason(id) == "A folder with this game's file name is in the way");
    }
    CHECK(world.http.fetches.empty());
    world.files.files.erase(roms + "game1.sfc/inside");
    // It appears again during the download.
    world.http.onChunk = [&](size_t) { world.put(roms + "game1.sfc/inside", "x"); };
    world->queue.resume("1");
    world->run();
    CHECK(world->reason("1") == "A folder with this game's file name is in the way");
    CHECK(world.has(roms + "game1.sfc/inside") && world.has(partOf1));
    world.files.files.erase(roms + "game1.sfc/inside");
    world->queue.resume("1");
    world->run();
    CHECK(world.complete(one));
}

TEST(replace) {
    World world;
    Item one = game(world.http, 1);
    one.replace = true;
    world.put(roms + "game1.sfc", "the old game");
    world.http.onChunk = [&](size_t) { CHECK(world.content(roms + "game1.sfc") == "the old game"); };
    world->queue.add({one});
    world->run();
    CHECK(world.complete(one) && world->all_ready());
}

TEST(foreign_old_file_is_never_touched) {
    World world;
    Item one = game(world.http, 1), two = game(world.http, 2);
    one.replace = two.replace = true;
    world.put(roms + "game1.sfc", "the old game");
    world.put(roms + "game1.sfc.old", "mine");
    world.put(roms + "game2.sfc.old", "mine too");  // not in the way
    world->queue.add({one, two});
    world->run();
    CHECK(world->state("1") == State::NeedsAttention);
    CHECK(world->reason("1") == "An older file with .old after its name is in the way");
    CHECK(world.content(roms + "game1.sfc") == "the old game" && world.content(roms + "game1.sfc.old") == "mine");
    CHECK(world->state("2") == State::Ready && world.content(roms + "game2.sfc.old") == "mine too");
    world->queue.remove("1");
    world->queue.remove("2");
    world->run();
    CHECK(world.content(roms + "game1.sfc.old") == "mine" && world.content(roms + "game2.sfc.old") == "mine too");
}

TEST(failed_rename_puts_the_old_files_back) {
    // Each rename fails once: two old files go, two new ones come.
    for (int which = 1; which <= 4; ++which) {
        World world;
        Item disc = game(world.http, 1, {{"a.bin", bytes(300, 1)}, {"a.cue", "FILE \"a.bin\" BINARY\n"}});
        disc.replace = true;
        world.put(roms + "a.bin", "old bin");
        world.put(roms + "a.cue", "old cue");
        world->queue.add({disc});
        int renames = 0;
        world.files.before = [&](std::string_view call, const std::string&) {
            if (call == "rename" && ++renames == which) world.files.failAt = world.files.calls + 1;
        };
        world->run();
        CHECK(world->state("1") == State::NeedsAttention);
        CHECK(world->reason("1") == "The PS3's drive couldn't save this game");
        CHECK(world.content(roms + "a.bin") == "old bin" && world.content(roms + "a.cue") == "old cue");
        CHECK(!world.has(roms + "a.bin.old") && !world.has(roms + "a.cue.old"));
        CHECK(world.has(roms + "a.bin.part") && world.has(roms + "a.cue.part"));
        world->queue.resume("1");
        world->run();
        CHECK(world.complete(disc) && world->all_ready() && world.http.fetches.size() == 2);
    }
}

TEST(resume_after_the_old_files_could_not_be_put_back) {
    World world;
    Item disc = game(world.http, 1, {{"a.bin", bytes(300, 1)}, {"a.cue", "FILE \"a.bin\" BINARY\n"}});
    disc.replace = true;
    world.put(roms + "a.bin", "old bin");
    world.put(roms + "a.cue", "old cue");
    int renames = 0;
    world.files.before = [&](std::string_view call, const std::string&) {
        // Both old files go and the new .bin comes. Then the .cue can't come and the .bin can't go back.
        if (call == "rename" && (++renames == 4 || renames == 5)) world.files.failAt = world.files.calls + 1;
    };
    world.http.onChunk = [&](size_t sent) {
        if (sent != 280 || world.http.fetches.size() != 3) return;
        CHECK(world->state("1") == State::NeedsAttention);
        CHECK(world.content(roms + "a.bin.old") == "old bin" && world.content(roms + "a.cue.old") == "old cue");
        world->queue.resume("1");
    };
    world->queue.add({disc, game(world.http, 2)});
    world->run();
    CHECK(world->all_ready() && world.complete(disc) && world.http.fetches.size() == 3);
}

TEST(cue_leaves_first_and_comes_last) {
    World world;
    Item disc = game(world.http, 1, {{"a.cue", "FILE \"a.bin\" BINARY\n"}, {"a.bin", bytes(300, 1)}});
    disc.replace = true;
    world.put(roms + "a.bin", "old bin");
    world.put(roms + "a.cue", "old cue");
    std::vector<std::string> renamed;
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "rename") renamed.push_back(path.substr(roms.size()));
    };
    world->queue.add({disc});
    world->run();
    CHECK(renamed == (std::vector<std::string>{"a.cue", "a.bin", "a.bin.part", "a.cue.part"}));
    CHECK(world.complete(disc));
}

TEST(two_games_with_the_same_file) {
    World world;
    const Item one = game(world.http, 1, {{"same.sfc", bytes(500, 1)}});
    const Item two = game(world.http, 2, {{"other.sfc", bytes(300, 2)}, {"same.sfc", bytes(400, 3)}});
    world->queue.add({one, two});
    CHECK(world->state("1") == State::Waiting && world->state("2") == State::NeedsAttention);
    CHECK(world->reason("2") == "Another game in the queue has the same file name");
    world->queue.resume("2");
    CHECK(world->state("2") == State::NeedsAttention);
    world.http.dropAfter = 200;
    world->onWait = [&] {
        world->queue.remove("2");
        world.http.dropAfter = 0;
    };
    world->run();
    CHECK(world.http.fetches[1].offset == 200);  // removing the second left the first one's part alone
    CHECK(world.complete(one) && world->queue.items().size() == 1);
    world->queue.add({two});
    CHECK(world->state("2") == State::Waiting);
    world->run();
    CHECK(world->reason("2") == "Already on this PS3");
}

TEST(unusable_item_is_not_saved_as_it_is) {
    const std::vector<std::function<void(Item&)>> harm = {
        [](Item& item) { item.place.files[0].second.name = "../up.sfc"; },
        [](Item& item) { item.place.files[0].second.name = ""; },
        [](Item& item) { item.place.files[0].second.folder = "relative"; },
        [](Item& item) { item.place.files[0].second.folder = "/dev_hdd0/../dev_flash"; },
        [](Item& item) { item.place.files[0].first.id = -1; }, [](Item& item) { item.rom.id = -1; },
        [](Item& item) { item.origin = "not an address"; },
        [](Item& item) { item.place.files.push_back(item.place.files[0]); }};
    for (const auto& way : harm) {
        World world;
        Item bad = game(world.http, 1);
        way(bad);
        Item nameless = game(world.http, 3);
        nameless.id.clear();
        world->queue.add({bad, nameless, game(world.http, 2)});
        for (int i = 0; i < 2; ++i) {
            CHECK(world->queue.items().size() == 2 && world->state("1") == State::NeedsAttention);
            CHECK(world->reason("1") == "This game's files can't be saved on this PS3");
            world->run();
            world.start();
        }
        CHECK(world->state("2") == State::Ready && !world.has(data + "/queue.bad.tsv"));
        world->queue.resume("1");
        world->run();
        CHECK(world->state("1") == State::NeedsAttention && world.http.fetches.size() == 1);
        CHECK(world->reason("1") == "This game's files can't be saved on this PS3");
    }
}

TEST(added_before_there_was_an_account) {
    World world;
    world->account = {};
    const Item one = game(world.http, 1);
    world->queue.add({one});
    world->run();
    CHECK(world->queue.line() == Line::SignedOut && world->item("1").origin.empty());
    world.start().run();
    CHECK(world->item("1").origin == server && world.complete(one));
    CHECK(world.start().item("1").origin == server);
}

TEST(adding_the_same_game_again) {
    World world;
    const Item one = game(world.http, 1);
    world->queue.add({one, one, game(world.http, 2)});
    CHECK(world->queue.items().size() == 2);
    world.http.dropAfter = 200;
    world->onWait = [&] {
        world->queue.add({one});
        world.http.dropAfter = 0;
    };
    world->run();
    CHECK(world->all_ready() && world->queue.items().size() == 2);
    CHECK(world.http.fetches.size() == 3 && world.http.fetches[1].offset == 200);

    Item again = one;
    again.replace = true;
    world->queue.add({again});
    CHECK(world->queue.items().size() == 2 && world->state("1") == State::Waiting && world->item("1").done == 0);
    world->run();
    CHECK(world->all_ready() && world.http.fetches.size() == 4 && world.complete(one));
}

TEST(nothing_to_download) {
    World world;
    world->queue.add({game(world.http, 1, std::vector<Made>{})});
    world->run();
    CHECK(world->state("1") == State::NeedsAttention && world->reason("1") == "This game has no file to download");
}

TEST(empty_file) {
    World world;
    const Item one = game(world.http, 1, {{"empty.sfc", ""}, {"full.sfc", "x"}});
    world->queue.add({one});
    world->run();
    CHECK(world->all_ready() && world.complete(one));
}

TEST(part_without_a_record_starts_again) {
    World world;
    world.put(partOf1, "from something else");
    const Item one = game(world.http, 1);
    world->queue.add({one});
    world->run();
    CHECK(world.http.fetches[0].offset == 0 && world.complete(one));
}

TEST(part_that_does_not_fit_its_record_starts_again) {
    const auto shorter = [](World& world) { world.files.files[partOf1].data.resize(150); };
    const auto missing = [](World& world) { world.files.files.erase(partOf1); };
    const auto otherPosition = [](World& world) {
        // The saved hash belongs to 200.
        std::string& text = world.files.files[queueFile].data;
        const size_t at = text.find("\t1000\t200\t");
        CHECK(at != text.npos);
        text.replace(at, 10, "\t1000\t150\t");
        text = with_checks(text);
    };
    for (const auto& harm : std::vector<std::function<void(World&)>>{shorter, missing, otherPosition}) {
        World world;
        const Item one = game(world.http, 1);
        world.http.dropAfter = 200;
        world->queue.add({one});
        world->onWait = [&] { world->stop = true; };
        world->run();
        harm(world);
        world.http.dropAfter = 0;
        world.start().run();
        CHECK(world.http.fetches.back().offset == 0 && world.complete(one));
    }
}

TEST(record_is_gone_before_the_part_starts_again) {
    // The power goes at each call after the new download has begun.
    for (int at = 1; at < 20; ++at) {
        World world;
        world.http.dropAfter = 200;
        world->queue.add({game(world.http, 1)});
        world->onWait = [&] { world->stop = true; };
        world->run();
        world.files.files[partOf1].data.resize(150);
        world.start();
        world.http.onFetch = [&] { world.files.losePowerAt = world.files.calls + at; };
        world->run();
        world.files.restart();
        world.start();
        CHECK(world->item("1").done <= (world.has(partOf1) ? world.content(partOf1).size() : 0));
    }
}

TEST(longer_part_is_cut_back) {
    World world;
    const Item one = game(world.http, 1);
    world.http.dropAfter = 200;
    world->queue.add({one});
    world->onWait = [&] { world->stop = true; };
    world->run();
    world.files.files[partOf1].data += "bytes that were never recorded";
    world.http.dropAfter = 0;
    world.start().run();
    CHECK(world.http.fetches.back().offset == 200 && world.complete(one));
}

TEST(default_save_interval) {
    // 150 MiB of zeros into files that keep only their size.
    struct Sizes final : rb::Files {
        MemoryFiles small;
        uint64_t part = 0, flushed = 0;
        std::vector<uint64_t> saves;
        static bool is_part(const std::string& path) { return path.ends_with(".part"); }
        bool exists(const std::string& path) override { return is_part(path) ? part > 0 : small.exists(path); }
        rb::FileResult size(const std::string& path, uint64_t& bytes) override {
            if (!is_part(path)) return small.size(path, bytes);
            bytes = part;
            return part > 0 ? rb::FileResult::Ok : rb::FileResult::Missing;
        }
        rb::FileResult read(const std::string& path, uint64_t offset, char* buffer, size_t length, size_t& got) override {
            return is_part(path) ? rb::FileResult::Failed : small.read(path, offset, buffer, length, got);
        }
        bool write_atomic(const std::string& path, std::string_view text) override {
            if (path == queueFile && flushed != 0 && (saves.empty() || saves.back() != flushed)) saves.push_back(flushed);
            return small.write_atomic(path, text);
        }
        bool append(const std::string&, std::string_view text) override { return (part += text.size()) > 0; }
        bool flush(const std::string&) override { return (flushed = part) > 0; }
        void drop() override {}
        bool truncate(const std::string&, uint64_t bytes) override { return (part = bytes) > 0; }
        bool rename(const std::string& from, const std::string& to) override { return small.rename(from, to); }
        bool remove(const std::string& path) override { return small.remove(path); }
        bool remove_folder(const std::string& path) override { return small.remove_folder(path); }
        rb::FileResult free_bytes(const std::string& path, uint64_t& bytes) override {
            return small.free_bytes(path, bytes);
        }
        rb::FileResult list(const std::string& path, std::vector<std::string>& names) override {
            return small.list(path, names);
        }
    } files;
    struct Zeros final : rb::Http {
        const std::string block = std::string(1 << 20, '\0');
        rb::Net send(const rb::Request&, rb::Reply&) override { return rb::Net::Offline; }
        FetchEnd fetch(const rb::Fetch& request, const rb::Sink& sink) override {
            for (uint64_t at = request.offset; at < request.expectedSize; at += block.size())
                if (!sink(block.data(), block.size())) return FetchEnd::SinkFailed;
            return FetchEnd::Complete;
        }
    } http;
    FakeHttp unused;
    Item one = game(unused, 1);
    one.place.files[0].first.size = 150ull << 20;
    rb::Lease lease(files, "app", [] { return 1; });
    rb::Queue queue(files, http, lease, Console::signed_in, [](int) {});
    queue.add({one});
    queue.run(false);
    CHECK(files.saves == (std::vector<uint64_t>{64ull << 20, 128ull << 20, 150ull << 20}));
}

TEST(unreadable_part_is_kept) {
    World world;
    const Item one = game(world.http, 1);
    world->queue.add({one});
    bool broken = false;
    world.http.onChunk = [&](size_t sent) {
        // After the last chunk: append, flush, and the record; then the check looks at the size and reads.
        if (sent == 960 && !broken) {
            broken = true;
            world.files.failAt = world.files.calls + 5;
        }
    };
    world->run();
    CHECK(world->state("1") == State::NeedsAttention && world->reason("1") == "The PS3's drive couldn't be read");
    CHECK(world.content(partOf1).size() == 1000 && world->item("1").done == 1000);
    world->queue.resume("1");
    world->run();
    CHECK(world.complete(one) && world.http.fetches.size() == 2 && world.http.fetches[1].offset == 1000);
}

// ---- queue.tsv

TEST(corrupt_queue_file) {
    const auto saved = [](World& world) {
        world->queue.add({game(world.http, 1), game(world.http, 2)});
        world->queue.pause_all();
        world->run();
        return world.content(queueFile);
    };
    World example;
    const std::string good = saved(example);
    std::vector<std::string> bad = {"", "x", good.substr(good.find('\n') + 1), good.substr(0, good.find("item"))};
    const auto with = [&](const std::string& from, const std::string& to) {
        CHECK(good.find(from) != good.npos);
        bad.push_back(std::string(good).replace(good.find(from), from.size(), to));
    };
    with("queue\t1", "queue\t2");
    for (const std::string& text : bad) {
        World world;
        world.put(queueFile, text);
        world.put(partOf1, "part");
        world.put(data + "/queue.bad.tsv", "an older one");
        world.start();
        if (!world->queue.items().empty()) std::printf("  accepted: %s\n", text.c_str());
        CHECK(world->queue.items().empty());
        world->run();
        CHECK(world.content(data + "/queue.bad2.tsv") == text);
        CHECK(world.content(data + "/queue.bad.tsv") == "an older one");
        CHECK(world.content(partOf1) == "part");
        world->queue.resume_all();
        world->queue.add({game(world.http, 7)});
        world->run();
        CHECK(world->all_ready());
    }
    World world;
    world.put(queueFile, "x");
    world.start().run();
    CHECK(world.content(data + "/queue.bad.tsv") == "x");
}

TEST(damaged_pause_line_counts_as_paused) {
    for (const bool paused : {false, true}) {
        World example;
        example->queue.add({game(example.http, 1), game(example.http, 2)});
        if (paused) example->queue.pause_all();
        example->onWait = [&] { example->stop = true; };
        example.http.next = {FetchEnd::Offline};
        example->run();
        const std::string good = example.content(queueFile), line = paused ? "paused\t1" : "paused\t0";
        CHECK(good.find(line) != good.npos);
        for (const std::string& harm : {std::string("paused\t0"), std::string("paused\t1"), std::string("paused\t2"),
                                        std::string("pau\ned\t0"), std::string()}) {
            if (harm == line) continue;
            const std::string text = std::string(good).replace(good.find(line), line.size(), harm);
            World world;
            world.put(queueFile, text);
            const Item one = game(world.http, 1), two = game(world.http, 2);
            world.start();
            CHECK(world->state("1") == State::Paused && world->state("2") == State::Paused);
            world->run();
            CHECK(world.http.fetches.empty() && world.content(data + "/queue.bad.tsv") == text);
            world.start().run();
            CHECK(world.http.fetches.empty() && !world.has(data + "/queue.bad2.tsv"));
            world->queue.resume_all();
            world->run();
            CHECK(world.complete(one) && world.complete(two));
        }
    }
}

TEST(queue_without_a_lock_does_nothing) {
    World world;
    const Item one = game(world.http, 1);
    CHECK(world->queue.ready());
    world->queue.add({one});
    world->queue.pause("1");
    world->run();
    const auto before = world.content(queueFile);
    const int calls = world.files.calls;
    rb::Lock::failForTest = true;
    world.start();
    rb::Lock::failForTest = false;
    CHECK(!world->queue.ready());
    world->queue.add({one, game(world.http, 2)});
    world->queue.pause("1");
    world->queue.resume("1");
    world->queue.pause_all();
    world->queue.resume_all();
    world->queue.remove("1");
    CHECK(world->queue.items().empty() && world->queue.line() == Line::Idle);
    world->run();
    CHECK(world->queue.items().empty() && world->queue.line() == Line::Idle);
    CHECK(world.files.calls == calls && world.http.fetches.empty() && world.content(queueFile) == before);
    world.start();
    CHECK(world->queue.ready() && world->state("1") == State::Paused);
}

TEST(one_bad_record_costs_one_item) {
    World example;
    example->queue.add({game(example.http, 1), game(example.http, 2), game(example.http, 3)});
    example->queue.pause("1");
    example->queue.pause("2");
    example->queue.pause("3");
    example->run();
    const std::string good = example.content(queueFile);
    const auto survivors = [&](const std::string& text) {
        World world;
        world.put(queueFile, text);
        world.start();
        const auto ids = [&] {
            std::string found;
            for (const Item& item : world->queue.items()) found += item.id;
            return found;
        };
        const std::string before = ids();
        world->run();
        CHECK(world.content(data + "/queue.bad.tsv") == text);
        CHECK(ids() == before);
        world.start();
        CHECK(ids() == before);
        world->run();
        CHECK(!world.has(data + "/queue.bad2.tsv"));
        return before;
    };
    const std::pair<std::string, std::string> harm[] = {
        {"paused\tfetching", "sleeping\tfetching"},
        {"ROMS/snes\tgame1.sfc", "ROMS/snes\t../game1.sfc"},
        {"/dev_hdd0/ROMS", "/dev_hdd0/../ROMS"},
        {"/dev_hdd0/ROMS", "dev_hdd0/ROMS"},
        {"\t1000\t0\t", "\t1000\t1001\t"},
        {"\t1000\t", "\t-1\t"},
        {"\t1000\t", "\t99999999999999999999\t"},
        {"fetching", "placed"},
        {"Game 1", "Game\\x1"},
        {"Game 1", "Game\t1"},
        {"item\t1", "itme\t1"},
        {"item\t1", "item\t"},
        {"file\t", "flie\t"},
        {"file\t", "\nfile\t"}};
    for (const auto& [from, to] : harm) {
        CHECK(good.find(from) != good.npos);
        const std::string text = std::string(good).replace(good.find(from), from.size(), to);
        CHECK(survivors(text) == "23");
        CHECK(survivors(with_checks(text)) == "23");
    }
    CHECK(with_checks(good) == good);
    // The same id twice: the first one stays.
    CHECK(survivors(with_checks(std::string(good).replace(good.find("item\t2"), 6, "item\t1"))) == "13");
    // A line too few or too many.
    CHECK(survivors(good.substr(0, good.size() - 1)) == "123");
    CHECK(survivors(good + "x\n") == "123");
    CHECK(survivors(good.substr(0, good.rfind("file"))) == "12");
    CHECK(survivors(good.substr(0, good.rfind("game3") + 3)) == "12");
}

TEST(one_copy_of_a_damaged_queue) {
    World world;
    world->queue.add({game(world.http, 1), game(world.http, 2)});
    world->queue.pause_all();
    world->run();
    std::string& text = world.files.files[queueFile].data;
    text.replace(text.find("Game 1"), 6, "Game\\x1");
    const std::string damaged = text;
    world.put(data + "/queue.bad.tsv", "an older one");
    bool full = true;
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (full && call == "write_atomic" && path == queueFile) world.files.failAt = world.files.calls + 1;
    };
    for (int i = 0; i < 3; ++i) world.start().run();
    CHECK(world.content(queueFile) == damaged && world.content(data + "/queue.bad2.tsv") == damaged);
    CHECK(world.content(data + "/queue.bad.tsv") == "an older one" && !world.has(data + "/queue.bad3.tsv"));
    full = false;
    world.start().run();
    CHECK(world.content(queueFile) != damaged && !world.has(data + "/queue.bad3.tsv"));
    CHECK(world.start().queue.items().size() == 1);
}

TEST(every_field_survives) {
    World world;
    Item odd = game(world.http, 1, {{"tab\there\\n.sfc", bytes(100, 1)}, {"b.zip", bytes(50, 2)}});
    odd.rom.name = "A\\B\tC\nD\r\\t\xc5\x9f";
    odd.rom.cover = "/cover?a=1\t";
    odd.place.whenReady = "Line one\nline two";
    odd.replace = true;
    auto& [file, place] = odd.place.files[1];
    file.folder = "discs/1";
    file.category = "dlc";
    file.updatedAt = "2026-01-02T03:04:05Z";
    file.md5 = "0123";
    file.sha1.clear();
    place.check = rb::Check::Package;
    world->queue.add({odd, game(world.http, 2)});
    world->queue.pause("1");
    world->queue.pause("2");
    world->run();
    const Item found = world.start().item("1");
    CHECK(found.rom.id == 1 && found.rom.name == odd.rom.name && found.rom.cover == odd.rom.cover);
    CHECK(found.rom.platformSlug == "snes" && found.place.whenReady == odd.place.whenReady);
    CHECK(found.replace && found.state == State::Paused && found.origin == server && found.total == 150);
    CHECK(found.place.files.size() == 2);
    for (size_t i = 0; i < 2; ++i) {
        const auto& [a, whereA] = found.place.files[i];
        const auto& [b, whereB] = odd.place.files[i];
        CHECK(a.id == b.id && a.name == b.name && a.folder == b.folder && a.category == b.category && a.size == b.size);
        CHECK(a.updatedAt == b.updatedAt && a.sha1 == b.sha1 && a.md5 == b.md5);
        CHECK(whereA.folder == whereB.folder && whereA.name == whereB.name && whereA.check == whereB.check);
    }
    CHECK(!world->item("2").replace && world->item("2").place.files.size() == 1);
}

TEST(token_never_saved) {
    World world;
    world->queue.add({game(world.http, 1), game(world.http, 2)});
    world.http.next = {FetchEnd::Offline, FetchEnd::Unauthorized};
    world->onWait = [&] {
        for (const auto& [path, file] : world.files.files) CHECK(file.data.find(token) == file.data.npos);
    };
    world->run();
    world->onWait();
    CHECK(world.has(queueFile));
}

TEST(queue_that_cannot_be_read_is_not_replaced) {
    World world;
    world->queue.add({game(world.http, 1)});
    world->queue.pause_all();
    world->run();
    const std::string before = world.content(queueFile);
    world.start();
    CHECK(world->queue.items().size() == 1);
    // lease: read, ask: read, write, read back; then the queue's size.
    world.files.failAt = world.files.calls + 5;
    world->queue.add({game(world.http, 2)});
    world->run();
    CHECK(world.content(queueFile) == before && !world.has(data + "/queue.bad.tsv"));
    world->run();
    CHECK(world.start().queue.items().size() == 2);
}

// ---- Pause and remove

TEST(pause_one) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2), game(world.http, 3)};
    world->queue.add(games);
    world.http.onChunk = [&](size_t sent) {
        if (sent == 280 && world.http.fetches.size() == 1) world->queue.pause("1");
    };
    world->run();
    CHECK(world->state("1") == State::Paused && world->item("1").done == 280);
    CHECK(world.content(partOf1) == bytes(1000, 1).substr(0, 280));
    CHECK(world.complete(games[1]) && world.complete(games[2]));
    world.start().run();
    CHECK(world->state("1") == State::Paused && world->item("1").done == 280 && world.http.fetches.size() == 3);
    world->queue.resume("1");
    world->run();
    CHECK(world.http.fetches[3].offset == 280 && world.complete(games[0]));
}

TEST(pause_all) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2), game(world.http, 3)};
    world->queue.add(games);
    world->queue.pause("2");
    world.http.onChunk = [&](size_t sent) {
        if (sent == 280) world->queue.pause_all();
        CHECK(sent <= 280);
    };
    world->run();
    CHECK(world.http.fetches.size() == 1 && world.content(partOf1).size() == 280);
    CHECK(world->queue.line() == Line::Idle);
    for (const Item& item : world->queue.items()) CHECK(item.state == State::Paused);
    world.start().run();
    world->queue.resume("1");
    world->run();
    CHECK(world.http.fetches.size() == 1);
    for (const Item& item : world->queue.items()) CHECK(item.state == State::Paused);

    world.http.onChunk = {};
    world->queue.resume_all();
    world->run();
    CHECK(world.http.fetches[1].offset == 280);
    CHECK(world.complete(games[0]) && world.complete(games[2]) && world->state("2") == State::Paused);
}

TEST(pause_and_resume_before_anyone_notices) {
    World world;
    const Item one = game(world.http, 1, 300'000);
    world.http.chunk = 100'000;
    world->queue.add({one});
    world.http.onChunk = [&](size_t) {
        world->queue.pause("1");
        world->queue.resume("1");
    };
    world.http.beforeSink = [&](size_t) { CHECK(world->state("1") == State::Downloading); };
    int reads = 0;
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "read" || !path.ends_with(".part")) return;
        CHECK(world->state("1") == State::Checking);
        ++reads;
        world->queue.pause("1");
        world->queue.resume("1");
    };
    world->run();
    CHECK(reads > 1 && world.complete(one));
}

TEST(waits_end_within_a_second) {
    const std::vector<std::function<void(World&)>> ways = {
        [](World& world) { world->stop = true; }, [](World& world) { world->queue.pause_all(); },
        [](World& world) { world->queue.pause("1"); }, [](World& world) { world->queue.remove("1"); },
        [](World& world) { rb::Lease(world.files, "helper", [&] { return world.clock; }).ask(); }};
    for (const auto& way : ways) {
        World world;
        world.http.next = {9, FetchEnd::Offline};
        world->queue.add({game(world.http, 1)});
        world->onWait = [&] {
            if (world->waited == 40) way(world);
            CHECK(world->waited <= 40);
        };
        world->run();
        CHECK(world->waited == 40);
    }
}

TEST(network_back_ends_the_wait) {
    World world;
    world.http.next = {5, FetchEnd::Offline};
    const Item one = game(world.http, 1);
    world->queue.add({one});
    world->onWait = [&] {
        if (world->waited == 80) world->queue.network_back();
    };
    world->run();
    CHECK(world->waits == (std::vector<int>{5, 10, 20, 40, 5}));
    CHECK(world.complete(one));
}

TEST(network_back_is_no_fast_retry_while_the_server_is_down) {
    World world;
    world.http.next = {12, FetchEnd::Offline};
    world->queue.add({game(world.http, 1)});
    world->onWait = [&] {
        if (world->waited == 80) world->queue.network_back();
    };
    world->run();
    CHECK(world->waits == (std::vector<int>{5, 10, 20, 40, 5, 5, 10, 20, 40, 60, 60, 60}));
}

// The attempt had started without the network, so the long wait after it would be for nothing.
TEST(network_back_during_an_attempt_shortens_the_next_wait) {
    World world;
    world.http.next = {6, FetchEnd::Offline};
    int attempts = 0;
    world.http.onFetch = [&] {
        if (++attempts == 5) world->queue.network_back();
    };
    world->queue.add({game(world.http, 1)});
    world->run();
    CHECK(world->waits == (std::vector<int>{5, 10, 20, 40, 1, 5}));
}

TEST(network_back_before_an_attempt_is_over) {
    World world;
    world.http.next = {2, FetchEnd::Offline};
    world->queue.network_back();
    world->queue.add({game(world.http, 1)});
    world->run();
    CHECK(world->waits == (std::vector<int>{5, 10}));
}

TEST(a_network_that_comes_and_goes_is_no_fast_loop) {
    World world;
    world.http.next = {6, FetchEnd::Offline};
    world.http.onFetch = [&] { world->queue.network_back(); };
    world->onWait = [&] { world->queue.network_back(); };
    world->queue.add({game(world.http, 1)});
    world->run();
    CHECK(world->waits == (std::vector<int>{1, 5, 5, 5, 5, 5}));
}

// The server answers, so its pause has nothing to do with the PS3's network.
TEST(network_back_leaves_a_busy_server_alone) {
    for (const FetchEnd end : {FetchEnd::ServerBusy, FetchEnd::BadCertificate}) {
        World world;
        world.http.next = {4, end};
        world->queue.add({game(world.http, 1)});
        world->onWait = [&] { world->queue.network_back(); };
        world->run();
        CHECK(world->waits == (std::vector<int>{5, 10, 20, 40}));
    }
}

TEST(stop_saves_the_position) {
    World world(1 << 20);
    const Item one = game(world.http, 1);
    world->queue.add({one});
    world.http.onChunk = [&](size_t sent) {
        if (sent == 520) world->stop = true;
    };
    world->run();
    world.http.onChunk = {};
    CHECK(world.start().item("1").done == 520 && world->state("1") == State::Waiting);
    world->run();
    CHECK(world.http.fetches[1].offset == 520 && world.complete(one));
}

TEST(pause_during_the_check) {
    World world;
    const Item one = game(world.http, 1, 300'000);
    world.http.chunk = 100'000;
    world->queue.add({one});
    int reads = 0;
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "read" || !path.ends_with(".part")) return;
        CHECK(world->state("1") == State::Checking);
        if (++reads == 2) world->queue.pause("1");
    };
    world->run();
    CHECK(reads == 2 && world->state("1") == State::Paused && world->item("1").done == 300'000);
    world.files.before = {};
    world.start();
    world->queue.resume("1");
    world->run();
    CHECK(world.complete(one));
    CHECK(world.http.fetches.size() == 2 && world.http.fetches[1].offset == 300'000);
}

TEST(lease_is_kept_during_the_check) {
    // Each piece takes 3 seconds to read. The other owner looks each time and never gets in.
    Both both;
    const Item one = game(both.appHttp, 1, 900'000);
    both.appHttp.chunk = 100'000;
    both.app.queue.add({one});
    bool inside = false;
    both.files.before = [&](std::string_view call, const std::string& path) {
        if (inside || call != "read" || !path.ends_with(".part")) return;
        inside = true;
        both.clock += 3;
        both.helper.run();
        inside = false;
    };
    both.app.run();
    CHECK(both.app.all_ready() && both.helperHttp.fetches.empty());
}

TEST(remove_while_running) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2)};
    world->queue.add(games);
    world.http.onChunk = [&](size_t sent) {
        if (sent == 280 && world.http.fetches.size() == 1) world->queue.remove("1");
    };
    world->run();
    CHECK(!world.has(partOf1) && world->queue.items().size() == 1 && world.complete(games[1]));
    CHECK(world.start().queue.items().size() == 1);
}

TEST(remove_keeps_finished_games) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2)};
    world->queue.add(games);
    world->run();
    // The first one is downloading again, for another item with the same file.
    Item again = game(world.http, 3, {{"game1.sfc", bytes(1000, 3)}});
    again.replace = true;
    world->queue.add({again});
    world.http.onChunk = [&](size_t sent) {
        if (sent == 200) world->queue.remove("1");
        if (sent == 400) world->stop = true;
    };
    world->run();
    CHECK(world.content(roms + "game1.sfc") == bytes(1000, 1) && world.content(partOf1).size() == 400);
    CHECK(world->queue.items().size() == 2 && world.has(roms + "game2.sfc"));
}

TEST(remove_and_add_again_at_once) {
    World world;
    const Item one = game(world.http, 1);
    world->queue.add({one});
    world.http.onChunk = [&](size_t sent) {
        if (sent != 280 || world.http.fetches.size() != 1) return;
        world->queue.remove("1");
        world->queue.add({one});
    };
    world->run();
    CHECK(world.http.fetches.size() == 2 && world.http.fetches[1].offset == 0);
    CHECK(world.complete(one) && world->queue.items().size() == 1);
}

TEST(removed_and_added_again_while_saving) {
    // The change comes after the queue looked for removed items, and before it looks for the next one to download.
    for (const bool otherGame : {false, true}) {
        World world;
        const Item one = game(world.http, 1);
        const Item again = otherGame ? game(world.http, 2, {{"game1.sfc", bytes(1000, 1)}}) : one;
        world->queue.add({one});
        world.http.dropAfter = 200;
        world->onWait = [&] { world->stop = true; };
        world->run();
        world->stop = false;
        world.http.dropAfter = 0;
        world->queue.pause("7");  // something to save when run begins
        int writes = 0;
        world.files.before = [&](std::string_view call, const std::string& path) {
            if (call != "write_atomic" || path != queueFile) return;
            if (++writes == 1) world->queue.pause("8");  // and again before the first download
            if (writes != 2) return;
            world->queue.remove("1");
            world->queue.add({again});
        };
        int saves = 0;
        world.http.onChunk = [&](size_t sent) {
            if (sent == 400 && saves++ == 0) world->queue.pause(again.id);
        };
        world->run();
        CHECK(world->queue.items().size() == 1 && world->item(again.id).done == 400);
        CHECK(world.content(partOf1).size() == 400);
        world->queue.resume(again.id);
        world->run();
        CHECK(world.http.fetches.back().offset == 400 && world.complete(one));
    }
}

TEST(added_again_shows_no_problem_when_nothing_failed) {
    World world;
    const Item one = game(world.http, 1), two = game(world.http, 2);
    world->queue.add({one});
    world.http.dropAfter = 200;
    world->onWait = [&] { world->stop = true; };
    world->run();
    world->stop = false;
    world.http.dropAfter = 0;
    world->queue.pause("7");  // something to save when run begins
    int writes = 0;
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "write_atomic" || path != queueFile) return;
        if (++writes == 1) world->queue.pause("8");  // and again before the first download
        if (writes != 2) return;
        world->queue.remove("1");
        world->queue.add({one, two});
    };
    int looked = 0;
    world.http.onFetch = [&] {
        if (world.http.fetches.back().url != address(two) || ++looked != 1) return;
        CHECK(world->state("1") == State::Waiting && world->reason("1").empty());
    };
    world->run();
    CHECK(looked == 1 && world->all_ready());
}

TEST(part_that_cannot_be_deleted_keeps_its_record) {
    World world;
    const Item one = game(world.http, 1), two = game(world.http, 2);
    world->queue.add({one});
    world.http.dropAfter = 200;
    world->onWait = [&] { world->stop = true; };
    world->run();
    world->stop = false;
    world.http.dropAfter = 0;
    bool broken = true;
    int tries = 0;
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (broken && call == "remove" && path == partOf1 && ++tries > 0) world.files.failAt = world.files.calls + 1;
    };
    world->queue.remove("1");
    world->queue.add({one, two});
    world->run();
    CHECK(tries == 1 && world.content(partOf1).size() == 200);
    CHECK(world->state("2") == State::Ready && world->state("1") == State::Waiting);
    CHECK(world->reason("1") == "Waiting until an earlier game's files can be deleted");
    world.start().run();
    CHECK(tries == 2 && world.has(partOf1));
    broken = false;
    world->queue.remove("1");
    world->run();
    CHECK(!world.has(partOf1) && world->queue.items().size() == 1);
}

TEST(old_file_that_cannot_be_deleted_keeps_its_record) {
    World world;
    Item one = game(world.http, 1);
    one.replace = true;
    world.put(roms + "game1.sfc", "the old game");
    bool broken = true;
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (broken && call == "remove" && path.ends_with(".old")) world.files.failAt = world.files.calls + 1;
    };
    world->queue.add({one});
    world->run();
    CHECK(world->state("1") == State::Ready && world.has(roms + "game1.sfc.old"));
    world->queue.remove("1");
    world->run();
    CHECK(world->queue.items().empty() && world.has(roms + "game1.sfc.old"));
    broken = false;
    world.start().run();
    CHECK(!world.has(roms + "game1.sfc.old") && world.content(roms + "game1.sfc") == bytes(1000, 1));
}

namespace {
std::string ids(const std::vector<Item>& items) {
    std::string text;
    for (const Item& item : items) text += item.id + " ";
    return text;
}
}  // namespace

TEST(finished_ones_stand_in_the_order_they_finished) {
    World world;
    world->queue.add({game(world.http, 1), game(world.http, 2), game(world.http, 3), game(world.http, 4), game(world.http, 5)});
    world->queue.pause("1");
    world->queue.pause("4");
    world->run();
    CHECK(ids(world->queue.items()) == "1 4 2 3 5 ");
    world->queue.resume("4");
    world->queue.resume("1");
    world->run();
    const std::vector<std::string> order = {"2", "3", "5", "1", "4"};  // the work goes on in the order they were added
    for (size_t i = 0; i < order.size(); ++i) CHECK(world.http.fetches.at(i).url == address(game(world.http, std::stoi(order[i]))));
    CHECK(ids(world->queue.items()) == "2 3 5 1 4 ");
    CHECK(ids(world.start().queue.items()) == "2 3 5 1 4 ");
}

TEST(clear_finished_leaves_the_others) {
    World world;
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2), game(world.http, 3), game(world.http, 4)};
    world.http.refuses[address(games[3])] = FetchEnd::Missing;
    world->queue.add(games);
    world->queue.pause("3");
    world->run();
    int saves = 0;
    world.files.before = [&](std::string_view call, const std::string& path) { saves += call == "write_atomic" && path == queueFile; };
    // Those that aren't finished are left out, also when the caller thinks they are.
    world->queue.clear_finished({"3", "4", "9"});
    world->queue.clear_finished({});
    world->run();
    CHECK(saves == 0 && world->queue.items().size() == 4);
    world->queue.clear_finished({"1", "2", "3", "4", "9"});
    CHECK(ids(world->queue.items()) == "3 4 ");
    world->run();
    CHECK(saves == 2);  // one hides all of them, and one takes the records away
    CHECK(ids(world.start().queue.items()) == "3 4 ");
    CHECK(world.complete(games[0]) && world.complete(games[1]));
    CHECK(world->state("3") == State::Paused && world->state("4") == State::NeedsAttention);
    world->queue.add({games[0]});
    world->run();
    CHECK(world->reason("1") == "Already on this PS3");
}

TEST(clear_finished_during_a_download) {
    World world(1 << 20);
    const std::vector<Item> games = {game(world.http, 1), game(world.http, 2), game(world.http, 3)};
    world->queue.add(games);
    world.http.onChunk = [&](size_t sent) {
        if (world.http.fetches.size() != 3) return;
        if (sent == 200) world->queue.clear_finished({"1", "2", "3"});
        if (sent >= 200) ++world.clock;
        if (sent != 280) return;
        World copy;  // the power goes now
        copy.files = world.files;
        CHECK(ids(copy.start().queue.items()) == "3 ");
    };
    world->run();
    CHECK(world.http.fetches.size() == 3 && ids(world->queue.items()) == "3 " && world->all_ready());
    for (const Item& item : games) CHECK(world.complete(item));
}

TEST(clear_finished_without_memory_changes_nothing) {
    bool done = false;
    for (int good = 0; good < 200 && !done; ++good) {
        World world;
        world->queue.add({game(world.http, 1), game(world.http, 2), game(world.http, 3)});
        world->queue.pause("3");
        world->run();
        std::set<std::string> all = {"1", "2", "3"};
        const auto known = [&] { return world->queue.finished_in(roms.substr(0, roms.size() - 1)).size(); };
        bool threw = false;
        try {
            const ShortMemory memory(good);
            world->queue.clear_finished(std::move(all));
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        done = !ShortMemory::failed();
        const std::string left = threw ? "3 1 2 " : "3 ";
        CHECK(threw != done && ids(world->queue.items()) == left && known() == 2);
        world->run();
        CHECK(ids(world->queue.items()) == left && known() == 2);
        CHECK(ids(world.start().queue.items()) == left);
    }
    CHECK(done);
}

TEST(changes_without_a_run_are_kept) {
    World world;
    world->queue.add({game(world.http, 1), game(world.http, 2)});
    rb::Lease other(world.files, "helper", [&] { return world.clock; });
    CHECK(other.take());
    world->queue.add({game(world.http, 3)});
    world->queue.pause("2");
    world->run();
    CHECK(world.http.fetches.empty() && !world.has(queueFile) && world->queue.items().size() == 3);
    other.give();
    world->run();
    CHECK(world->state("1") == State::Ready && world->state("2") == State::Paused && world->state("3") == State::Ready);
}

TEST(changes_are_saved_while_downloading) {
    World world(1 << 20);
    world->queue.add({game(world.http, 1), game(world.http, 2)});
    world.http.onChunk = [&](size_t sent) {
        if (sent == 200) world->queue.pause("2");
        if (sent >= 200) ++world.clock;
        if (sent == 280) {
            World copy;
            copy.files = world.files;
            CHECK(copy.start().state("2") == State::Paused);
        }
    };
    world->run();
    CHECK(world->state("2") == State::Paused);
}

// ---- Two owners

TEST(two_owners) {
    // Never both: each time the holder is busy, the other one tries, and changes nothing.
    Both both;
    std::vector<Item> games;
    for (int id = 1; id <= 3; ++id) {
        games.push_back(game(both.appHttp, id));
        game(both.helperHttp, id);
    }
    both.app.queue.add(games);
    both.appHttp.onChunk = [&](size_t) {
        ++both.clock;
        both.helper.run();
        CHECK(both.helperHttp.fetches.empty());
    };
    both.app.run();
    CHECK(both.app.all_ready());

    // The holder gives way within 5 seconds, with its position saved.
    both.app.queue.add({game(both.appHttp, 4, 4000)});
    game(both.helperHttp, 4, 4000);
    int seconds = 0;
    both.appHttp.onChunk = [&](size_t sent) {
        ++both.clock;
        if (sent == 400) both.helper.lease.ask();
        if (sent >= 400) ++seconds;
    };
    both.app.run();
    CHECK(seconds <= 2 && both.app.state("4") == State::Waiting);
    const size_t position = both.content(roms + "game4.sfc.part").size();
    both.app.run();
    ++both.clock;
    both.helper.run();
    CHECK(both.helperHttp.fetches.size() == 1 && both.helperHttp.fetches[0].offset == position && position >= 400);
    CHECK(both.helper.all_ready());

    // The app finds what the helper did.
    both.app.run();
    CHECK(both.app.all_ready() && both.app.queue.items().size() == 4);
}

TEST(the_lease_costs_little) {
    // Ten minutes of a download, and of waiting for the server.
    for (const bool waiting : {false, true}) {
        World world(1 << 20);
        const Item one = game(world.http, 1, 40 * 600);
        world->queue.add({one});
        int writes = 0;
        world.files.before = [&](std::string_view call, const std::string& path) { writes += call == "write_atomic" && path == leaseFile; };
        if (waiting) world.http.next = {1000, FetchEnd::Offline};
        world.http.onChunk = [&](size_t) { ++world.clock; };
        world->onWait = [&] { world->stop = world->waited >= 600; };
        world->run();
        CHECK(waiting ? world->waited == 600 : world.complete(one));
        CHECK(writes >= 190 && writes <= 205);
    }
}

// Hundreds of blocks arrive each second, and on PS3 each of these questions goes to the system.
TEST(a_question_asks_the_clock_once_and_seldom_takes_the_lock) {
    World world(1 << 30);
    world.http.chunk = 2000;
    const Item one = game(world.http, 1, 1'000'000);
    world->queue.add({one});
    int blockClock = 0, blockLock = 0, roundClock = 0, roundLock = 0;
    world.http.onChunk = [&](size_t sent) {
        if (sent == 100'000) blockClock = world->clockAsked, blockLock = rb::Lock::takenForTest;
        if (sent != 900'000) return;
        blockClock = world->clockAsked - blockClock, blockLock = rb::Lock::takenForTest - blockLock;
        roundClock = world->clockAsked, roundLock = rb::Lock::takenForTest;
        for (int i = 0; i < 400; ++i) world.http.idle();
        roundClock = world->clockAsked - roundClock, roundLock = rb::Lock::takenForTest - roundLock;
    };
    world->run();
    CHECK(world.complete(one));
    std::printf("400 rounds: clock %d, lock %d. 400 blocks with 2 rounds each: clock %d, lock %d\n", roundClock, roundLock, blockClock,
                blockLock);
    CHECK(roundClock == 400 && roundLock == 0);
    CHECK(blockClock == 1200 && blockLock <= 1);
}

// Without a look at the clock or the lock for each of them, all these have to end the request at the next question.
TEST(what_the_player_does_is_noticed_at_the_next_question) {
    const std::vector<std::function<void(Console&)>> acts = {
        [](Console& ps3) { ps3.queue.pause("1"); },
        [](Console& ps3) { ps3.queue.pause_all(); },
        [](Console& ps3) { ps3.queue.remove("1"); },
        [](Console& ps3) { ps3.stop = true; },
        [](Console& ps3) {
            ps3.queue.pause("1");
            ps3.queue.resume("1");
            ps3.queue.pause("1");
        },
    };
    for (const bool beforeBlock : {false, true}) {
        for (const auto& act : acts) {
            World world(1 << 30);
            const Item one = game(world.http, 1, 10'000);
            world->queue.add({one});
            size_t last = 0;
            bool acted = false;
            const auto at = [&](size_t sent) {
                last = sent;
                if (sent != 4000 || acted) return;
                acted = true;
                for (int i = 0; i < 5; ++i) world.http.idle();
                act(*world.console);
            };
            (beforeBlock ? world.http.beforeSink : world.http.onChunk) = at;
            world->run();
            CHECK(acted && last == 4000 && world.http.fetches.size() == 1);
            CHECK(world->state("1") != State::Ready);
            if (!world.console->queue.items().empty()) CHECK(world.content(partOf1).size() == 4000 && world->item("1").done == 4000);
        }
    }
}

// Whatever blocked for so long: the bytes that arrive after it are not written, and nothing else is.
TEST(nothing_is_written_after_the_lease_was_lost) {
    for (const bool beforeBlock : {false, true}) {
        World world(1 << 30);
        const Item one = game(world.http, 1, 10'000);
        world->queue.add({one});
        std::string lease;
        size_t last = 0;
        bool changed = false;
        const auto at = [&](size_t sent) {
            last = sent;
            if (sent != 4000) return;
            world.clock += 20;
            lease = "helper\t" + std::to_string(world.clock) + "\t9\theld\n";
            world.put(leaseFile, lease);
            world.files.before = [&](std::string_view call, const std::string&) {
                changed = changed || (call != "read" && call != "drop" && call != "exists" && call != "size" && call != "free_bytes");
            };
        };
        (beforeBlock ? world.http.beforeSink : world.http.onChunk) = at;
        world->run();
        CHECK(last == 4000 && !changed && world.content(partOf1).size() == 4000 && world.content(leaseFile) == lease);
    }
}

// The save comes between the first look at the lease and the write of the block.
TEST(nothing_is_written_after_the_lease_was_lost_during_a_save) {
    World world(1 << 30);
    const Item one = game(world.http, 1, 10'000), two = game(world.http, 2);
    world->queue.add({one, two});
    std::string lease;
    size_t last = 0;
    bool saves = false;
    world.http.beforeSink = [&](size_t sent) {
        last = sent;
        if (sent != 4000) return;
        ++world.clock;
        world->queue.pause("2");
        saves = true;
    };
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (!saves || call != "write_atomic" || path != queueFile) return;
        saves = false;
        world.clock += 20;
        lease = "helper\t" + std::to_string(world.clock) + "\t9\theld\n";
        world.put(leaseFile, lease);
    };
    world->run();
    CHECK(last == 4000 && !lease.empty() && world.content(leaseFile) == lease);
    CHECK(world.content(partOf1).size() == 4000);
}

TEST(each_block_is_seen_at_once) {
    World world(1 << 30);
    world.http.chunk = 10'000;
    const Item one = game(world.http, 1, {{"a.sfc", bytes(50'000, 1)}, {"b.sfc", bytes(3'000'000, 2)}});
    world->queue.add({one});
    world.http.dropAfter = 1'500'000;
    world.http.onChunk = [&](size_t sent) {
        const Item now = world->item("1");
        const size_t b = world.http.fetches.back().offset + sent;
        if (now.file == 0) CHECK(now.done == sent && now.fileDone[0] == sent);
        else CHECK(now.file == 1 && now.done == 50'000 + b && now.fileDone[0] == 50'000 && now.fileDone[1] == b);
        if (sent > 0) CHECK(world->queue.line() == Line::Running);
    };
    world->onWait = [&] { CHECK(world->item("1").done == 1'550'000); };
    world->run();
    CHECK(world.complete(one) && world->item("1").done == 3'050'000 && world->waited == 5);
}

TEST(dead_owner_is_replaced) {
    for (const int64_t jump : {0, -100000}) {
        Both both;
        both.helper.queue.add({game(both.helperHttp, 1)});
        game(both.appHttp, 1);
        both.helperHttp.onChunk = [&](size_t sent) {
            if (sent == 440) both.files.losePowerAt = both.files.calls + 1;
        };
        both.helper.run();
        both.files.restart();
        both.clock += static_cast<uint64_t>(jump);
        Console app(both.files, both.appHttp, both.clock);
        int seconds = 0;
        while (seconds < 60 && both.appHttp.fetches.empty()) {
            ++seconds;
            ++both.clock;
            app.run();
        }
        CHECK(seconds >= 10 && seconds <= 12);
        CHECK(app.all_ready() && both.appHttp.fetches[0].offset == 360);
    }
}

TEST(holder_that_was_blocked_writes_nothing) {
    // The call to the server blocks for a minute. Meanwhile the helper takes over and starts to work.
    for (const int way : {0, 1, 2, 3}) {
        const bool finishes = way % 2;
        Both both;
        const Item one = game(both.appHttp, 1);
        game(both.helperHttp, 1);
        both.app.queue.add({one});
        std::map<std::string, MemoryFiles::File> after;
        both.helperHttp.onChunk = [&](size_t sent) {
            if (sent == 200 && !finishes) both.files.losePowerAt = both.files.calls + 1;
        };
        bool blocked = false;
        (way < 2 ? both.appHttp.onChunk : both.appHttp.beforeSink) = [&](size_t sent) {
            CHECK(!blocked);
            if (sent != 520) return;
            blocked = true;
            for (int i = 0; i < 60 && both.helperHttp.fetches.empty(); ++i) {
                ++both.clock;
                both.helper.run();
            }
            both.files.restart();
            CHECK(both.helperHttp.fetches.size() == 1);
            after = both.files.files;
        };
        both.app.run();
        CHECK(blocked && both.files.files.size() == after.size());
        for (const auto& [path, file] : after) CHECK(both.content(path) == file.data);
        both.appHttp.onChunk = both.appHttp.beforeSink = both.helperHttp.onChunk = {};
        for (int i = 0; i < 20; ++i) {
            ++both.clock;
            both.app.run();
        }
        CHECK(both.app.all_ready() && both.content(roms + "game1.sfc") == bytes(1000, 1));
    }
}

// ---- Another thread

TEST(other_methods_never_wait_for_the_network) {
    World world;
    world->queue.add({game(world.http, 1), game(world.http, 2)});
    std::mutex mutex;
    std::condition_variable changed;
    bool inFetch = false, answered = false;
    world.http.onFetch = [&] {
        std::unique_lock lock(mutex);
        inFetch = true;
        changed.notify_all();
        // Ends only when the other thread got all its answers during this call.
        CHECK(changed.wait_for(lock, std::chrono::seconds(20), [&] { return answered; }));
    };
    std::thread runner([&] { world->run(); });
    {
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return inFetch; });
    }
    CHECK(world->state("1") == State::Downloading && world->queue.line() == Line::Running);
    world->queue.pause("1");
    world->queue.add({game(world.http, 3)});
    world->queue.resume("1");
    world->queue.remove("2");
    world->queue.pause_all();
    world->queue.resume_all();
    CHECK(world->queue.items().size() == 2);
    {
        const std::lock_guard lock(mutex);
        answered = true;
        changed.notify_all();
    }
    runner.join();
    CHECK(world->all_ready() && world->queue.items().size() == 2);
}

TEST(many_changes_from_another_thread) {
    World world;
    FakeHttp forItems;  // the fake server itself is for one thread
    std::vector<Item> games;
    for (int id = 1; id <= 8; ++id) {
        games.push_back(game(world.http, id, 4000));
        game(forItems, id, 4000);
    }
    world->queue.add(games);
    std::atomic<bool> done = false;
    std::thread runner([&] {
        while (!done) world->run();
        world->run();
    });
    for (int round = 0; round < 300; ++round) {
        const std::string id = std::to_string(round % 8 + 1);
        world->queue.pause(id);
        if (round % 7 == 0) world->queue.remove(id);
        if (round % 5 == 0) world->queue.pause_all();
        if (round % 3 == 0) world->queue.clear_finished({id, "8"});
        (void)world->queue.finished_in(roms.substr(0, roms.size() - 1));
        (void)world->queue.line();
        CHECK(world->queue.items().size() <= 8);
        world->queue.add({game(forItems, round % 8 + 1, 4000)});
        world->queue.resume_all();
        world->queue.resume(id);
    }
    done = true;
    runner.join();
    for (const Item& item : world->queue.items())
        CHECK(item.state == State::Ready || item.reason == "Already on this PS3");
    for (const Item& item : games)
        CHECK(world.content(roms + item.place.files[0].second.name) == world.http.served[address(item)].content);
}

// ---- Licences

namespace {
const std::string packagePath = "/dev_hdd0/packages/game1.pkg";
}  // namespace

TEST(licence_and_package) {
    World world;
    const Item one = store_game(world.http);
    world->queue.add({one});
    CHECK(world->item("1").total == 316);
    world->run();
    CHECK(world->all_ready() && world.complete(one) && !world->item("1").sizeOnly);
    CHECK(world.http.fetches.size() == 2 && world.http.fetches[0].url == address(one, 0));
    CHECK(world->item("1").done == 316);
}

TEST(licence_without_a_hash_says_nothing_about_the_package) {
    World world;
    Item one = store_game(world.http);
    one.place.files[0].first.sha1.clear();
    one.place.files[0].second.check = rb::Check::SizeOnly;
    world->queue.add({one});
    world->run();
    CHECK(world->all_ready() && !world->item("1").sizeOnly);
}

TEST(damaged_licence_is_not_kept) {
    World world;
    const Item one = store_game(world.http);
    world.http.served[address(one, 0)].content[3] ^= 1;
    world->queue.add({one});
    world->run();
    CHECK(world->state("1") == State::NeedsAttention && world->reason("1") == "Licence: The download was damaged");
    CHECK(!world.has(licencePath) && !world.has(licencePath + ".part") && !world.has(packagePath));
}

TEST(a_problem_says_when_it_is_the_licence) {
    const std::pair<FetchEnd, std::string> ends[] = {{FetchEnd::Missing, "No longer on the server"},
                                                     {FetchEnd::Changed, "It changed on the server"},
                                                     {FetchEnd::ServerBusy, "The server couldn't send this game"}};
    for (const auto& [end, reason] : ends) {
        for (const size_t file : {0, 1}) {
            World world;
            const Item one = store_game(world.http), other = game(world.http, 2);
            world.http.refuses[address(one, file)] = end;
            world->queue.add({one, other});
            world->run();
            CHECK(world->state("1") == State::NeedsAttention);
            CHECK(world->reason("1") == (file == 0 ? "Licence: " : "") + reason);
        }
    }
    World world;
    world->queue.add({store_game(world.http)});
    world.put(licencePath + "/inside", "x");
    world->run();
    CHECK(world->reason("1") == "Licence: A folder with this game's file name is in the way");
}

TEST(licence_that_is_there_stays) {
    for (const bool replace : {false, true}) {
        World world;
        Item one = store_game(world.http);
        one.replace = replace;
        world.put(licencePath, foreignKey);
        world.put(licencePath + ".old", "not ours");
        if (replace) world.put(packagePath, "old");
        world->queue.add({one});
        world->run();
        CHECK(world->all_ready() && world->item("1").total == 300 && world->item("1").place.files.size() == 1);
        CHECK(world.content(licencePath) == foreignKey && world.content(licencePath + ".old") == "not ours");
        CHECK(world.content(packagePath) == bytes(300, 1) && !world.has(packagePath + ".old"));
        CHECK(world.http.fetches.size() == 1);
        CHECK(world.start().all_ready());
        world->queue.remove("1");
        world->run();
        CHECK(world.content(licencePath) == foreignKey && world->queue.items().empty());
    }
}

TEST(licence_that_comes_at_any_moment_stays) {
    int calls = 0;
    for (int at = 0; at == 0 || at <= calls; ++at) {
        World world;
        const Item one = store_game(world.http);
        world->queue.add({one});
        bool put = false;
        world.files.before = [&](std::string_view, const std::string&) {
            if (world.files.calls + 1 == at && !world.has(licencePath)) {
                world.put(licencePath, foreignKey);
                put = true;
            }
        };
        world->run();
        if (at == 0) calls = world.files.calls;
        const bool good = world->all_ready() && world.content(licencePath) == (put ? foreignKey : licenceKey) &&
                          !world.has(licencePath + ".part") && world.content(packagePath) == bytes(300, 1);
        if (!good) std::printf("  call %d of %d: %s\n", at, calls, world->reason("1").c_str());
        CHECK(good);
    }
    CHECK(calls > 30);
}

TEST(removed_while_a_licence_is_there) {
    World world;
    const Item one = store_game(world.http);
    world->queue.add({one});
    world.http.onChunk = [&](size_t) {
        if (world.http.fetches.size() != 2) return;
        world.put(licencePath, foreignKey);
        world->queue.remove("1");
    };
    world->run();
    CHECK(world->queue.items().empty() && world.content(licencePath) == foreignKey);
    CHECK(!world.has(licencePath + ".part") && !world.has(packagePath + ".part"));
}

TEST(what_a_licence_holds_is_only_in_its_own_file) {
    World world(1);
    world.http.chunk = 5;
    world.http.next = {FetchEnd::Offline};
    world.http.dropAfter = 10;
    std::string digits;
    for (const char c : licenceKey.substr(0, 5)) {
        digits += "0123456789abcdef"[c >> 4];
        digits += "0123456789abcdef"[c & 15];
    }
    const auto look = [&] {
        for (const auto& [path, file] : world.files.files)
            if (!path.starts_with(licencePath))
                CHECK(file.data.find(digits) == std::string::npos && file.data.find(licenceKey.substr(0, 5)) == std::string::npos);
    };
    world.files.before = [&](std::string_view, const std::string&) { look(); };
    const Item one = store_game(world.http);
    world->queue.add({one});
    world->run();
    look();
    CHECK(world->all_ready() && world.complete(one));
}

TEST(licence_starts_again_after_a_stop) {
    World world;
    world.http.chunk = 5;
    const Item one = store_game(world.http);
    world->queue.add({one});
    world.http.onChunk = [&](size_t sent) { world->stop = sent == 10; };
    world->run();
    CHECK(world.content(licencePath + ".part") == licenceKey.substr(0, 10));
    world.http.onChunk = nullptr;
    world.start().run();
    CHECK(world->all_ready() && world.complete(one) && world.http.fetches.at(1).offset == 0);
}

TEST(only_a_licence_beside_its_finished_game) {
    World world;
    const Item one = store_game(world.http);
    Item package = one;
    package.place.files.erase(package.place.files.begin());
    world->queue.add({package});
    world->run();
    world->queue.add({only_licence(one)});
    CHECK(world->queue.items().size() == 2);
    world->run();
    CHECK(world->all_ready() && world->queue.items().size() == 2 && world.complete(one));
    CHECK(world->item("1").total == 300 && world->item("1-licence").total == 16);
    CHECK(world.http.fetches.size() == 2);
    CHECK(world.start().all_ready() && world->queue.items().size() == 2);
}

TEST(only_a_licence_that_is_there_by_now) {
    World world;
    world->queue.add({only_licence(store_game(world.http))});
    world.put(licencePath, foreignKey);
    world->run();
    CHECK(world->state("1-licence") == State::Ready && world.http.fetches.empty());
    CHECK(world.content(licencePath) == foreignKey);
    CHECK(world.start().state("1-licence") == State::Ready);
}

TEST(a_whole_game_takes_over_from_its_failed_licence) {
    World world;
    const Item one = store_game(world.http);
    world.http.refuses[address(one, 0)] = FetchEnd::Missing;
    world->queue.add({only_licence(one)});
    world->run();
    CHECK(world->state("1-licence") == State::NeedsAttention);
    world.http.refuses.clear();
    world->queue.add({one});
    CHECK(world->queue.items().size() == 1);
    world->run();
    CHECK(world->all_ready() && world.complete(one));
}

TEST(a_whole_game_takes_over_from_a_failed_licence_with_the_same_file) {
    for (const int id : {1, 7}) {  // the game's id on the other server
        for (const bool failed : {true, false}) {
            World world;
            const Item one = store_game(world.http);
            Item theirs = only_licence(store_game(world.http, id));
            theirs.origin = "http://other.example:80";
            world->account.origin = theirs.origin;
            world->queue.add({theirs});
            if (failed) world.http.next = {FetchEnd::Missing};
            else world->queue.pause(theirs.id);
            world->run();
            CHECK(world->state(theirs.id) == (failed ? State::NeedsAttention : State::Paused));
            world->account.origin = server;
            world->queue.add({one});
            CHECK(world->queue.items().size() == (failed ? 1 : 2));
            world->run();
            if (failed) CHECK(world->all_ready() && world.complete(one));
            else CHECK(world->reason("1") == "Another game in the queue has the same file name");
        }
    }
}

TEST(a_whole_game_leaves_the_failed_licence_of_another_server) {
    World world;
    const Item one = store_game(world.http);
    Item theirs = only_licence(one);
    theirs.origin = "http://other.example:80";
    theirs.place.files[0].second.name = "EP9999-WXYZ00000_01-0123456789ABCDEF.rap";
    world->account.origin = theirs.origin;
    world->queue.add({theirs});
    world.http.next = {FetchEnd::Missing};
    world->run();
    CHECK(world->state("1-licence") == State::NeedsAttention);
    world->account.origin = server;
    world->queue.add({one});
    CHECK(world->queue.items().size() == 2);
    world->run();
    CHECK(world->state("1") == State::Ready && world->state("1-licence") == State::NeedsAttention);
}

// ---- With nothing to do

namespace {
// The calls to the drive during this many seconds, with a run in each.
struct DriveUse {
    int changes = 0, looks = 0;
    bool operator==(const DriveUse&) const = default;
};
DriveUse runs(World& world, int seconds) {
    DriveUse use;
    const auto before = std::exchange(world.files.before, {});
    world.files.before = [&](std::string_view call, const std::string& path) {
        const bool look = call == "exists" || call == "size" || call == "read" || call == "free_bytes" || call == "list";
        ++(look ? use.looks : use.changes);
        if (before) before(call, path);
    };
    for (int i = 0; i < seconds; ++i) {
        ++world.clock;
        world->run();
    }
    world.files.before = before;
    return use;
}
constexpr DriveUse none;
bool is_free(const World& world) { return world.content(leaseFile).ends_with("free\n"); }
}  // namespace

TEST(an_idle_queue_leaves_the_drive_alone) {
    using Act = void (*)(World&);
    static constexpr auto finish = [](World& world) {
        world->queue.add({game(world.http, 1), game(world.http, 2)});
        world->run();
        CHECK(world->all_ready());
    };
    const Act scenes[] = {
        [](World&) {},
        finish,
        [](World& world) {  // after a restart
            finish(world);
            world.start();
        },
        [](World& world) {
            finish(world);
            world->queue.clear_finished({"1", "2"});
        },
        [](World& world) {
            finish(world);
            world->queue.remove("1");
        },
        [](World& world) {
            world->queue.add({game(world.http, 1)});
            world->queue.pause("1");
        },
        [](World& world) {
            world->queue.add({game(world.http, 1)});
            world->queue.pause_all();
        },
        [](World& world) {
            world->queue.add({game(world.http, 1)});
            world->account = {};
        },
        [](World& world) {
            world->queue.add({game(world.http, 1)});
            world.http.next = {FetchEnd::Unauthorized};
        },
        [](World& world) {
            world->queue.add({game(world.http, 1)});
            world->account.origin = "http://other.example:80";
        },
        [](World& world) {
            world->queue.add({game(world.http, 1)});
            world.http.served.clear();
        },
    };
    int number = 0;
    for (const Act scene : scenes) {
        World world;
        scene(world);
        runs(world, 1);
        CHECK(is_free(world));
        const Line line = world->queue.line();
        CHECK(runs(world, 600) == none && world->queue.line() == line && world->waited == 0);
        // The next change by the player counts at once.
        const Item next = game(world.http, 9);
        world->account = Console::signed_in();
        world->queue.resume_all();
        world->queue.add({next});
        world->run();
        CHECK(world.complete(next) == (number != 8));  // this token was refused
        CHECK(runs(world, 600) == none && is_free(world));
        if (check::failed) {
            std::printf("  scene %d\n", number);
            break;
        }
        ++number;
    }
}

TEST(an_idle_queue_goes_on_after_a_sign_in) {
    for (const bool refused : {false, true}) {
        World world;
        const Item one = game(world.http, 1);
        world->queue.add({one});
        if (refused) world.http.next = {FetchEnd::Unauthorized};
        else world->account = {};
        runs(world, 100);
        CHECK(world->queue.line() == Line::SignedOut && world->state("1") == State::Waiting);
        world->account = Console::signed_in();
        world->account.token = "another-made-up-token";
        world->run();
        CHECK(world.complete(one) && world->all_ready() && world->queue.line() == Line::Idle);
    }
}

TEST(a_new_account_is_not_signed_out_while_another_owner_works) {
    World world;
    const Item one = game(world.http, 1);
    world->queue.add({one});
    world->account = {};
    runs(world, 10);
    rb::Lease other(world.files, "helper", [&] { return world.clock; });
    CHECK(world->queue.line() == Line::SignedOut && other.take());
    world->account = Console::signed_in();
    world->run();
    CHECK(world->queue.line() == Line::Idle && world.http.fetches.empty());
    other.give();
    world->run();
    CHECK(world.complete(one));
}

TEST(an_idle_queue_without_memory_stays_as_it_is) {
    World world;
    world->queue.add({game(world.http, 1)});
    world->account.token.clear();
    runs(world, 10);
    {
        const ShortMemory memory(0);
        for (int i = 0; i < 10; ++i) world->run();
    }
    CHECK(ShortMemory::failed() && world->waited == 0 && world->queue.line() == Line::SignedOut);
    CHECK(runs(world, 100) == none);
}

TEST(another_owner_gets_the_lease_of_an_idle_queue) {
    Both both;
    const Item one = game(both.appHttp, 1), two = game(both.appHttp, 2), three = game(both.appHttp, 3);
    for (int id = 1; id <= 3; ++id) game(both.helperHttp, id);
    both.app.queue.add({one});
    for (int i = 0; i < 100; ++i) both.app.run();
    both.helper.queue.add({two});
    both.helper.run();
    CHECK(both.helperHttp.fetches.size() == 1 && both.helper.all_ready());
    // Before it changes anything, the app reads what the helper did.
    both.app.queue.add({three});
    both.app.run();
    CHECK(both.appHttp.fetches.size() == 2 && both.app.queue.items().size() == 3 && both.app.all_ready());
}

TEST(a_lost_lease_is_asked_for_again_at_once) {
    Both both;
    const Item one = game(both.appHttp, 1);
    both.app.queue.add({one});
    bool lost = false;
    both.appHttp.onChunk = [&](size_t sent) {
        ++both.clock;
        if (sent != 400 || std::exchange(lost, true)) return;
        both.files.files[leaseFile].data = "helper\t" + std::to_string(both.clock) + "\t1000\tfree\n";
        both.files.files.erase(queueFile);  // as if the helper had removed the game
    };
    both.app.run();
    CHECK(lost && both.app.state("1") == State::Waiting);
    both.app.run();
    CHECK(both.app.queue.items().empty() && both.content(leaseFile).ends_with("free\n"));
}

TEST(a_failed_save_is_tried_again_less_and_less) {
    // The queue's file, the lease, or anything can't be written.
    for (const std::string& broken : {queueFile, leaseFile, std::string()}) {
        World world;
        const Item one = game(world.http, 1);
        world->queue.add({one});
        bool fails = true;
        world.files.before = [&](std::string_view call, const std::string& path) {
            if (fails && call == "write_atomic" && (broken.empty() || path == broken)) world.files.failAt = world.files.calls + 1;
        };
        const DriveUse use = runs(world, 600);
        CHECK(use.changes > 10 && use.changes <= 120 && use.looks <= 200);
        // What the player does is tried at once.
        CHECK(runs(world, 1) == none);
        world->queue.pause("1");
        CHECK(runs(world, 1).changes > 0);
        runs(world, 100);
        world->queue.resume("1");
        fails = false;
        world->run();
        CHECK(world.complete(one) && is_free(world));
        CHECK(runs(world, 600) == none);
    }
}

TEST(a_failed_save_needs_no_player) {
    World world;
    const Item one = game(world.http, 1);
    world->queue.add({one});
    bool fails = true;
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (fails && call == "write_atomic" && path == queueFile) world.files.failAt = world.files.calls + 1;
    };
    runs(world, 100);
    fails = false;
    runs(world, 30);
    CHECK(world.complete(one));
}

TEST(a_lease_that_could_not_be_given_is_given_later) {
    World world;
    int writes = 0;
    world.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "write_atomic" && path == leaseFile && ++writes == 2) world.files.failAt = world.files.calls + 1;
    };
    world->run();
    CHECK(writes == 2 && world.content(leaseFile).ends_with("held\n"));
    world->run();
    CHECK(is_free(world) && runs(world, 600) == none);
}

TEST(a_leftover_is_tried_again_less_and_less) {
    // Of a removed item: its .part file. Of a finished one: the old game.
    for (const bool finished : {false, true}) {
        World world;
        Item one = game(world.http, 1);
        const Item two = game(world.http, 2);
        one.replace = finished;
        const std::string left = finished ? roms + "game1.sfc.old" : partOf1;
        if (finished) world.put(roms + "game1.sfc", "the old game");
        bool fails = true;
        int tries = 0;
        world.files.before = [&](std::string_view call, const std::string& path) {
            if (call != "remove" || path != left) return;
            ++tries;
            if (fails) world.files.failAt = world.files.calls + 1;
        };
        world->queue.add({one});
        if (!finished) {
            world.http.dropAfter = 200;
            world->onWait = [&] { world->stop = true; };
            world->run();
            world->stop = false;
            world.http.dropAfter = 0;
            world->queue.remove("1");
        }
        const DriveUse use = runs(world, 600);
        CHECK(world.has(left) && tries > 10 && tries <= 40 && use.changes <= 150);
        // A new download begins at once all the same.
        world->queue.add({two});
        world->run();
        CHECK(world.complete(two) && world.has(left));
        runs(world, 100);
        fails = false;
        runs(world, 30);
        CHECK(!world.has(left) && runs(world, 600) == none);
    }
}

TEST(a_ps3_never_deletes_where_no_file_may_go) {
    World world;
    world.files.space = rb::spareBytes + 500;
    const std::string path = "/dev_hdd0/ISO/a.iso";
    world.put(path, bytes(5000, 1));
    world->queue.add({game(world.http, 1)}, {{rb::OnStick::Disc, path, 5000}});
    world->run();
    CHECK(world->reason("1") == "Not enough space" && world.has(path));
    CHECK(world.content(queueFile).find("delete") == std::string::npos);
}

TEST_MAIN
