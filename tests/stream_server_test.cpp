#include "check.hpp"
#include "installer_sim.hpp"
#include "rb/sha1.hpp"
#include "rb/stream_server.hpp"

#include <ifaddrs.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using rb::FetchEnd;
using rb::Sink;
using rb::StreamServer;
using rb::StreamSource;
using sim::Answer;
using sim::Client;
using Stop = const std::atomic<bool>&;

namespace {

const std::string address = "/game.pkg";
constexpr uint64_t mega = 1 << 20;

// Every bit of the position counts, so bytes of another place never match.
char pattern(uint64_t position) { return static_cast<char>((position * 0x9e3779b97f4a7c15u) >> 56); }
std::string bytes(uint64_t from, uint64_t to) {
    std::string data(to - from, '\0');
    for (char& c : data) c = pattern(from++);
    return data;
}
// Gives [from, to) in pieces, as curl does.
bool give(uint64_t from, uint64_t to, const Sink& sink) {
    for (uint64_t next; from < to; from = next) {
        next = std::min<uint64_t>(from + 16384, to);
        const std::string data = bytes(from, next);
        if (!sink(data.data(), data.size())) return false;
    }
    return true;
}
FetchEnd whole(uint64_t from, uint64_t to, const Sink& sink, Stop) {
    return give(from, to, sink) ? FetchEnd::Complete : FetchEnd::SinkFailed;
}
bool until(const std::function<bool()>& ready, std::chrono::milliseconds limit = 5s) {
    for (const auto start = Clock::now(); !ready(); std::this_thread::sleep_for(1ms))
        if (Clock::now() - start > limit) return false;
    return true;
}
// A RomM that says nothing.
FetchEnd silence(Stop stop) {
    until([&] { return stop.load(); }, 10s);
    return FetchEnd::Stopped;
}

// Waits that take no time.
struct Waits {
    std::mutex mutex;
    std::vector<long long> seconds;
    std::function<void()> meanwhile;
    auto function() {
        return [this](std::chrono::milliseconds time, Stop stop) {
            {
                const std::lock_guard guard(mutex);
                seconds.push_back(time.count() / 1000);
                if (time.count() % 1000) seconds.push_back(-1);
            }
            if (meanwhile) meanwhile();
            return !stop;
        };
    }
};

struct Started {
    StreamServer server;
    explicit Started(StreamSource source, std::function<bool(std::chrono::milliseconds, Stop)> wait = {}) : server(0, std::move(wait)) {
        if (!server.start()) throw std::runtime_error("cannot start");
        server.offer("game", std::move(source));
    }
    uint16_t port() const { return server.port(); }
    rb::StreamState state() const { return server.state("game").value_or(rb::StreamState{}); }
};

Answer ask(uint16_t port, const std::string& method, const std::string& target, const std::string& range = "") {
    Client client(port);
    client.ask(method, target, range);
    return client.head();
}

TEST(installer_gets_every_byte) {
    constexpr uint64_t size = 100 * mega + 12345;
    Started started({size, whole});
    const std::string package = sim::install(started.port(), "game", "UP0000-CUSA00000_00-0000000000000000", size);
    rb::Sha1 expected, got;
    give(0, size, [&](const char* data, size_t length) {
        expected.add(data, length);
        return true;
    });
    got.add(package.data(), package.size());
    CHECK(got.done() == expected.done());
    CHECK(until([&] { return started.state().sent == size + 4 * 65536; }));  // counted just after they are sent
    const rb::StreamState state = started.state();
    CHECK(state.furthest == size);
    CHECK(!state.waiting && !state.ended);
}

TEST(head_gives_the_size) {
    Started started({222'000'000'000, [](auto&&...) {
                         std::printf("  asked RomM\n");
                         check::failed = true;
                         return FetchEnd::Missing;
                     }});
    Client client(started.port());
    for (int i = 0; i < 2; ++i) {
        client.ask("HEAD", address);
        const Answer answer = client.head();
        CHECK(answer.status == 200);
        CHECK(answer.header("content-length") == "222000000000");
        CHECK(answer.header("accept-ranges") == "bytes");
    }
    CHECK(client.nothing_comes(50));
    CHECK(started.state().sent == 0);
}

TEST(ranges) {
    constexpr uint64_t size = 222'000'000'000;
    Started started({size, whole});
    Client client(started.port());  // all on one connection
    const auto gives = [&](const std::string& range, uint64_t from, uint64_t to) {
        client.ask("GET", address + "?r=1", range);
        const Answer answer = client.head();
        const std::string span = "bytes " + std::to_string(from) + "-" + std::to_string(to - 1) + "/222000000000";
        const bool good = answer.status == 206 && answer.header("content-range") == span && answer.length() == to - from;
        return good && client.body(to - from) == bytes(from, to);
    };
    CHECK(gives("bytes=5-5", 5, 6));
    CHECK(gives("bytes=0-0", 0, 1));
    CHECK(gives("bytes=-5", size - 5, size));
    CHECK(gives("bytes=221999999000-", size - 1000, size));
    CHECK(gives("bytes=221999999000-999999999999", size - 1000, size));
    CHECK(gives("BYTES=5000000000-5000099999", 5'000'000'000, 5'000'100'000));
}

TEST(small_file) {
    Started started({1000, whole});
    Client client(started.port());
    client.ask("GET", address);
    Answer answer = client.head();
    CHECK(answer.status == 200 && answer.length() == 1000 && answer.header("content-range").empty());
    CHECK(client.body(1000) == bytes(0, 1000));
    client.ask("GET", address, "bytes=5-");
    answer = client.head();
    CHECK(answer.status == 206 && answer.header("content-range") == "bytes 5-999/1000");
    CHECK(client.body(995) == bytes(5, 1000));
    client.ask("GET", address, "bytes=-2000");
    answer = client.head();
    CHECK(answer.status == 206 && answer.header("content-range") == "bytes 0-999/1000");
    CHECK(client.body(1000) == bytes(0, 1000));
}

TEST(ranges_that_do_not_exist) {
    Started started({1000, whole});
    Client client(started.port());
    for (const char* range : {"bytes=1000-", "bytes=1000-1001", "bytes=-0", "bytes=6-5", "bytes=0-1,5-6", "bytes=-", "bytes=", "bytes=a-b",
                              "bytes=5", "bytes=+5-6", "bytes=99999999999999999999-", "lines=0-1", "0-1"}) {
        client.ask("GET", address, range);
        const Answer answer = client.head();
        const bool good = answer.status == 416 && answer.header("content-range") == "bytes */1000" && answer.length() == 0;
        if (!good) std::printf("  %s\n", range);
        CHECK(good);
    }
    // Two lines are two ranges.
    client.ask("GET", address, "bytes=0-1", "Range: bytes=5-6\r\n");
    CHECK(client.head().status == 416);
    // The connection is still good.
    client.ask("GET", address, "bytes=0-9");
    CHECK(client.head().status == 206 && client.body(10) == bytes(0, 10));
}

TEST(other_names) {
    Started started({1000, whole});
    Client client(started.port());
    for (const char* target : {"/", "/game", "/game.crc", "/UP0000-CUSA00000_00-0000000000000000.crc?r=1", "/game.pkg/", "//game.pkg",
                               "/Game.pkg", "/games.pkg", "/.pkg", "/x/game.pkg", "/other?/game.pkg"}) {
        client.ask("GET", target);
        const Answer answer = client.head();
        if (answer.status != 404) std::printf("  %s\n", target);
        CHECK(answer.status == 404 && answer.length() == 0);
    }
    for (const char* name : {"", "a/b", "a.b", "a_b", "a b", "a?"}) {
        started.server.offer(name, {1000, whole});
        CHECK(!started.server.state(name));
    }
    started.server.offer("Another-1", {1000, whole});
    CHECK(started.server.state("Another-1"));
    CHECK(ask(started.port(), "HEAD", "/Another-1.pkg").status == 200);
}

TEST(requests_it_does_not_take) {
    Started started({1000, whole});
    // The answer comes, and then the end: what follows can't be trusted.
    const auto refuses = [&](const std::string& text, int status) {
        Client client(started.port());
        client.send(text);
        return client.head().status == status && client.ended(true);
    };
    const std::string start = "GET /game.pkg HTTP/1.1\r\n";
    const auto padded = [&](size_t size) { return start + "X: " + std::string(size - start.size() - 7, 'x') + "\r\n\r\n"; };
    CHECK(refuses(padded(8193), 400));
    CHECK(refuses(padded(200'000), 400));
    {
        // Also to a client that reads late, and has sent more than was read.
        Client client(started.port());
        client.send(padded(200'000));
        std::this_thread::sleep_for(300ms);
        CHECK(client.head().status == 400 && client.ended(true));
    }
    CHECK(refuses("nonsense\r\n\r\n", 400));
    CHECK(refuses("GET /game.pkg\r\n\r\n", 400));
    CHECK(refuses("GET /game.pkg HTTP/2.0\r\n\r\n", 400));
    CHECK(refuses(start + "no colon\r\n\r\n", 400));
    CHECK(refuses(start + "Content-Length: 5\r\n\r\nhello", 400));
    CHECK(refuses(start + "Transfer-Encoding: chunked\r\n\r\n0\r\n\r\n", 400));
    CHECK(refuses("POST /game.pkg HTTP/1.1\r\nContent-Length: 5\r\n\r\nhello", 405));
    Client client(started.port());
    client.send(padded(8192));
    CHECK(client.head().status == 200 && client.body(1000) == bytes(0, 1000));
}

TEST(keep_alive) {
    Started started({1000, whole});
    const std::string first = "GET /game.pkg HTTP/1.1\r\nRange: bytes=0-9\r\n", other = "GET /game.pkg HTTP/1.1\r\nrange:bytes=10-19 \r\n\r\n";
    {
        // Two at once, and the second in pieces.
        Client client(started.port());
        client.send(first + "\r\n" + other.substr(0, 7));
        CHECK(client.head().status == 206 && client.body(10) == bytes(0, 10));
        client.send(other.substr(7, other.size() - 8));
        CHECK(client.nothing_comes(20));
        client.send("\n");
        CHECK(client.head().status == 206 && client.body(10) == bytes(10, 20));
    }
    {
        Client client(started.port());
        client.send(first + "Connection: Close\r\n\r\n");
        const Answer answer = client.head();
        CHECK(answer.status == 206 && answer.header("connection") == "close");
        CHECK(client.body(10) == bytes(0, 10) && client.ended());
    }
    {
        Client client(started.port());
        client.send("GET /game.pkg HTTP/1.0\r\n\r\n");
        CHECK(client.head().status == 200 && client.body(1000).size() == 1000 && client.ended());
    }
}

TEST(goes_on_where_it_was_when_romm_is_back) {
    Waits waits;
    std::vector<std::pair<uint64_t, uint64_t>> asked;
    const std::vector<FetchEnd> ends{FetchEnd::Offline, FetchEnd::ServerBusy, FetchEnd::Offline};
    Started started({10 * mega,
                     [&](uint64_t from, uint64_t to, const Sink& sink, Stop stop) {
                         asked.push_back({from, to});
                         if (asked.size() > ends.size()) return whole(from, to, sink, stop);
                         if (asked.size() == 1) give(from, from + 777'777, sink);
                         return ends[asked.size() - 1];
                     }},
                    waits.function());
    int waiting = 0;
    waits.meanwhile = [&] { waiting += started.state().waiting; };
    Client client(started.port());
    client.ask("GET", address, "bytes=1000-5000000");
    CHECK(client.head().status == 206);
    CHECK(client.body(4'999'001) == bytes(1000, 5'000'001));
    client.ask("GET", address, "bytes=0-9");  // nothing too much, and the server has finished the first
    CHECK(client.head().status == 206 && client.body(10) == bytes(0, 10));
    CHECK((waits.seconds == std::vector<long long>{1, 2, 4}));
    CHECK(waiting == 3);
    CHECK(asked.size() == 5);
    CHECK(asked[0] == std::pair<uint64_t, uint64_t>(1000, 5'000'001));
    for (size_t i = 1; i < 4; ++i) CHECK(asked[i] == std::pair<uint64_t, uint64_t>(778'777, 5'000'001));
    const rb::StreamState state = started.state();
    CHECK(!state.waiting && !state.ended && state.furthest == 5'000'001);
}

TEST(is_not_waiting_once_bytes_come_again) {
    Waits waits;
    std::atomic<int> calls = 0;
    std::atomic<bool> go = false;
    Started started({1000,
                     [&](uint64_t from, uint64_t, const Sink& sink, Stop stop) {
                         if (++calls == 1) return FetchEnd::Offline;
                         until([&] { return go || stop; });
                         give(from, from + 10, sink);
                         silence(stop);
                         return FetchEnd::Stopped;
                     }},
                    waits.function());
    Client client(started.port());
    client.ask("GET", address);
    CHECK(until([&] { return calls == 2; }));
    CHECK(started.state().waiting);  // the new try hasn't got anything yet
    go = true;
    CHECK(client.head().status == 200 && client.body(10) == bytes(0, 10));
    CHECK(until([&] { return !started.state().waiting; }));
}

TEST(waits_longer_each_time) {
    Waits waits;
    int calls = 0;
    Started started({1000,
                     [&](uint64_t from, uint64_t to, const Sink& sink, Stop stop) {
                         ++calls;
                         if (calls == 10) give(from, from + 10, sink);
                         return calls < 12 ? FetchEnd::Offline : whole(from, to, sink, stop);
                     }},
                    waits.function());
    Client client(started.port());
    client.ask("GET", address);
    CHECK(client.head().status == 200 && client.body(1000) == bytes(0, 1000));
    CHECK((waits.seconds == std::vector<long long>{1, 2, 4, 8, 16, 32, 60, 60, 60, 1, 2}));
}

TEST(an_end_that_does_not_fit_is_tried_again) {
    Waits waits;
    int calls = 0;
    Started started({1000,
                     [&](uint64_t from, uint64_t to, const Sink& sink, Stop stop) {
                         if (++calls > 5) return whole(from, to, sink, stop);
                         give(from, from + 10, sink);
                         if (calls == 1) return FetchEnd::Complete;  // with too few bytes
                         if (calls == 2) return FetchEnd::Stopped;   // nobody asked it to
                         if (calls == 3) return FetchEnd::SinkFailed;
                         if (calls == 4) throw std::runtime_error("no memory");
                         return FetchEnd::Offline;
                     }},
                    waits.function());
    Client client(started.port());
    client.ask("GET", address);
    CHECK(client.head().status == 200 && client.body(1000) == bytes(0, 1000));
    CHECK((waits.seconds == std::vector<long long>{1, 1, 1, 1, 1}));
    CHECK(!started.state().ended);
}

TEST(more_bytes_than_asked_are_left_out) {
    std::atomic<int> taken = 0;
    Started started({1000, [&](uint64_t from, uint64_t, const Sink& sink, Stop) {
                         const std::string data = bytes(from, from + 100);  // in one piece
                         taken += sink(data.data(), data.size());
                         taken += sink(data.data(), data.size());
                         return FetchEnd::Complete;
                     }});
    Client client(started.port());
    for (uint64_t from : {0, 200, 400}) {
        client.ask("GET", address, "bytes=" + std::to_string(from) + "-" + std::to_string(from + 9));
        CHECK(client.head().status == 206 && client.body(10) == bytes(from, from + 10));
    }
    CHECK(client.nothing_comes(50));
    CHECK(taken == 0);
    CHECK(until([&] { return started.state().sent == 30 && started.state().furthest == 410; }));
}

TEST(what_cannot_get_better_ends_it) {
    for (const FetchEnd end : {FetchEnd::Unauthorized, FetchEnd::Missing, FetchEnd::Changed, FetchEnd::Redirected, FetchEnd::BadCertificate}) {
        Waits waits;
        std::atomic<bool> otherStopped = false;
        std::atomic<int> calls = 0;
        Started started({1000,
                         [&](uint64_t from, uint64_t, const Sink& sink, Stop stop) {
                             ++calls;
                             if (from == 500) {
                                 silence(stop);
                                 otherStopped = stop.load();
                                 return FetchEnd::Stopped;
                             }
                             give(from, from + 300, sink);
                             return end;
                         }},
                        waits.function());
        Client idle(started.port()), other(started.port()), client(started.port());
        idle.ask("GET", "/unknown");
        CHECK(idle.head().status == 404);
        other.ask("GET", address, "bytes=500-");
        CHECK(other.head().status == 206);
        CHECK(until([&] { return calls == 1; }));
        client.ask("GET", address);
        CHECK(client.head().length() == 1000);
        CHECK(client.body(1000) == bytes(0, 300));
        CHECK(started.state().ended == end);
        CHECK(other.ended());
        CHECK(otherStopped);
        idle.ask("GET", address);
        CHECK(idle.head().status == 404);
        CHECK(ask(started.port(), "GET", address).status == 404);
        CHECK(calls == 2 && waits.seconds.empty());
        CHECK(started.state().sent == 300);
        // Offered again, it starts over.
        started.server.offer("game", {1000, whole});
        CHECK(!started.state().ended && started.state().sent == 0);
        CHECK(ask(started.port(), "GET", address).status == 200);
    }
}

// How long after the client has gone fetch's stop, or that of the wait, was set.
struct Noticed {
    std::atomic<bool> there = false, stopped = false;
    Clock::time_point when;
    void until_stop(Stop stop) {
        there = true;
        if (until([&] { return stop.load(); }, 5s)) {
            when = Clock::now();
            stopped = true;
        }
    }
    bool within_a_second(const std::function<void()>& leave) {
        if (!until([&] { return there.load(); })) return false;
        std::this_thread::sleep_for(150ms);  // it isn't stopped before
        if (stopped) return false;
        const auto left = Clock::now();
        leave();
        return until([&] { return stopped.load(); }) && when - left < 1s;
    }
};

// What a client may have sent behind its request when it goes. The server reads it, or it would hide that the client has gone.
const std::vector<std::string> extras{"", "G", "GET /game.pkg HTTP/1.1\r\n\r\n"};

TEST(client_that_goes_while_romm_is_silent) {
    for (const std::string& extra : extras) {
        for (const bool broken : {false, true}) {
            Noticed noticed;
            Started started({1000, [&](uint64_t from, uint64_t, const Sink& sink, Stop stop) {
                                 give(from, from + 10, sink);
                                 noticed.until_stop(stop);
                                 return FetchEnd::Stopped;
                             }});
            Client client(started.port());
            client.ask("GET", address);
            CHECK(client.head().status == 200 && client.body(10).size() == 10);
            client.send(extra);
            CHECK(noticed.within_a_second([&] { broken ? client.break_off() : client.leave(); }));
        }
    }
}

TEST(client_that_goes_while_the_server_waits) {
    for (const std::string& extra : extras) {
        Noticed noticed;
        std::atomic<int> calls = 0;
        Started started({1000,
                         [&](auto&&...) {
                             ++calls;
                             return FetchEnd::Offline;
                         }},
                        [&](std::chrono::milliseconds, Stop stop) {
                            noticed.until_stop(stop);
                            return false;
                        });
        Client client(started.port());
        client.ask("GET", address);
        CHECK(client.head().status == 200);
        CHECK(noticed.within_a_second([&] {
            client.send(extra);  // both at once
            client.leave();
        }));
        CHECK(until([&] { return !started.state().waiting; }));  // nobody is waiting any more
        CHECK(calls == 1);
    }
}

TEST(next_request_during_a_transfer) {
    const std::string start = "GET /game.pkg HTTP/1.1\r\nRange: bytes=500-599\r\nX: ";
    for (const size_t size : {size_t{100}, size_t{8192}}) {  // 8192: the longest there may be
        const std::string next = start + std::string(size - start.size() - 4, 'x') + "\r\n\r\n";
        // How much of it comes before the transfer has ended.
        for (const size_t early : {size_t{1}, size - 1, size}) {
            std::atomic<bool> go = false;
            Started started({1000, [&](uint64_t from, uint64_t to, const Sink& sink, Stop stop) {
                                 give(from, from + 10, sink);
                                 until([&] { return go || stop; });
                                 return whole(from + 10, to, sink, stop);
                             }});
            Client client(started.port());
            client.ask("GET", address, "bytes=0-99");
            CHECK(client.head().status == 206 && client.body(10) == bytes(0, 10));
            client.send(next.substr(0, early));
            std::this_thread::sleep_for(250ms);  // the server has looked at it
            go = true;
            CHECK(client.body(90) == bytes(10, 100));
            client.send(next.substr(early));
            const Answer answer = client.head();
            CHECK(answer.status == 206 && answer.header("content-range") == "bytes 500-599/1000");
            CHECK(client.body(100) == bytes(500, 600));
            client.ask("GET", address, "bytes=7-7");
            CHECK(client.head().status == 206 && client.body(1) == bytes(7, 8));
        }
    }
}

TEST(flood_during_a_transfer) {
    Noticed noticed;
    Started started({1000, [&](uint64_t from, uint64_t, const Sink& sink, Stop stop) {
                         give(from, from + 10, sink);
                         noticed.until_stop(stop);
                         return FetchEnd::Stopped;
                     }});
    Client client(started.port());
    client.ask("GET", address);
    CHECK(client.head().status == 200 && client.body(10) == bytes(0, 10));
    client.send(std::string(8192, 'x'));  // as much as is kept
    CHECK(noticed.within_a_second([&] { client.send("x"); }));
    CHECK(client.ended());
}

TEST(client_that_goes_while_bytes_flow) {
    for (const bool broken : {false, true}) {
        Noticed noticed;
        Started started({10'000 * mega, [&](uint64_t from, uint64_t to, const Sink& sink, Stop stop) {
                             noticed.there = true;
                             if (give(from, to, sink)) return FetchEnd::Complete;
                             noticed.until_stop(stop);
                             return FetchEnd::SinkFailed;
                         }});
        Client client(started.port());
        client.ask("GET", address);
        CHECK(client.head().status == 200);
        std::atomic<bool> enough = false;
        std::thread reader([&] {
            while (!enough) client.body(100'000);
        });
        CHECK(noticed.within_a_second([&] {
            enough = true;
            reader.join();
            broken ? client.break_off() : client.leave();
        }));
        if (reader.joinable()) {
            enough = true;
            reader.join();
        }
    }
}

// A client may say that it asks nothing more and still read. While bytes come it gets them all.
TEST(client_that_only_stops_sending) {
    Started started({3000, [](uint64_t from, uint64_t to, const Sink& sink, Stop stop) {
                         for (; from < to && !stop; from += 100, std::this_thread::sleep_for(50ms)) give(from, from + 100, sink);
                         return from < to ? FetchEnd::Stopped : FetchEnd::Complete;
                     }});
    Client client(started.port());
    client.ask("GET", address);
    client.finish_sending();
    CHECK(client.head().status == 200);
    CHECK(client.body(3000) == bytes(0, 3000));
    CHECK(client.ended());
}

// It reads slowly, so the server can't send: that isn't RomM's silence.
TEST(client_that_only_stops_sending_and_reads_late) {
    Started started({20 * mega, whole});
    Client client(started.port(), 65536);
    client.ask("GET", address);
    client.finish_sending();
    CHECK(client.head().status == 200);
    std::this_thread::sleep_for(1200ms);
    CHECK(client.body(20 * mega) == bytes(0, 20 * mega));
}

// With RomM silent, a client that has left looks the same as one that only stops sending.
TEST(client_that_only_stops_sending_while_romm_is_silent) {
    Noticed noticed;
    Started started({1000, [&](uint64_t, uint64_t, const Sink&, Stop stop) {
                         noticed.until_stop(stop);
                         return FetchEnd::Stopped;
                     }});
    Client client(started.port());
    client.ask("GET", address);
    CHECK(client.head().status == 200);
    CHECK(noticed.within_a_second([&] { client.finish_sending(); }));
    CHECK(client.ended());
}

TEST(withdraw_during_a_transfer) {
    std::atomic<int> stopped = 0;
    Started started({1000, [&](uint64_t from, uint64_t, const Sink& sink, Stop stop) {
                         give(from, from + 10, sink);
                         silence(stop);
                         stopped += stop;
                         return FetchEnd::Stopped;
                     }});
    std::atomic<bool> go = false;
    started.server.offer("other", {1000, [&](uint64_t from, uint64_t to, const Sink& sink, Stop stop) {
                                       until([&] { return go || stop; });
                                       return whole(from, to, sink, stop);
                                   }});
    Client client(started.port()), other(started.port());
    client.ask("GET", address);
    CHECK(client.head().status == 200 && client.body(10) == bytes(0, 10));
    other.ask("GET", "/other.pkg");
    CHECK(other.head().status == 200);
    started.server.withdraw("unknown");
    const auto start = Clock::now();
    started.server.withdraw("game");
    CHECK(!started.server.state("game"));
    CHECK(client.ended());
    CHECK(Clock::now() - start < 1s && stopped == 1);
    CHECK(ask(started.port(), "GET", address).status == 404);
    go = true;
    CHECK(other.body(1000) == bytes(0, 1000));
}

TEST(four_fetches_at_most) {
    std::atomic<int> now = 0, most = 0, calls = 0;
    std::atomic<bool> go = false;
    Started started({1000, [&](uint64_t from, uint64_t to, const Sink& sink, Stop stop) {
                         const int here = ++now;
                         for (int seen = most; seen < here && !most.compare_exchange_weak(seen, here);) {}
                         ++calls;
                         until([&] { return go || stop; });
                         const FetchEnd end = whole(from, to, sink, stop);
                         --now;
                         return end;
                     }});
    std::vector<std::unique_ptr<Client>> clients;
    for (int i = 0; i < 8; ++i) {
        clients.push_back(std::make_unique<Client>(started.port()));
        clients.back()->ask("GET", address);
        CHECK(clients.back()->head().status == 200);
        if (i < 4) CHECK(until([&] { return calls == i + 1; }));  // so the last four wait
    }
    // All are being answered, so none has to go for the ninth. It waits until one of them leaves, and one that waits for its turn is noticed too.
    Client ninth(started.port());
    ninth.ask("HEAD", address);
    CHECK(ninth.nothing_comes(900));
    CHECK(calls == 4);
    clients[7]->leave();
    const auto left = Clock::now();
    CHECK(ninth.head().status == 200);
    CHECK(Clock::now() - left < 1s);
    go = true;
    for (size_t i = 0; i < 7; ++i) CHECK(clients[i]->body(1000) == bytes(0, 1000));
    CHECK(most == 4 && calls == 7);
}

TEST(idle_connection_goes_for_a_new_client) {
    std::atomic<bool> go = false;
    Started started({1000, [&](uint64_t from, uint64_t to, const Sink& sink, Stop stop) {
                         until([&] { return go || stop; });
                         return whole(from, to, sink, stop);
                     }});
    // The oldest ones are busy: four with a fetch and two that wait for their turn.
    std::vector<std::unique_ptr<Client>> busy;
    for (int i = 0; i < 6; ++i) {
        busy.push_back(std::make_unique<Client>(started.port()));
        busy.back()->ask("GET", address);
        CHECK(busy.back()->head().status == 200);
    }
    Client half(started.port());
    half.send("GET /game.pkg");
    std::this_thread::sleep_for(100ms);
    Client used(started.port());
    used.ask("HEAD", address);
    CHECK(used.head().status == 200);
    half.send(" HTTP/1.1\r\n");  // a little more of a head doesn't count
    const auto serves_one_more = [&] {
        const auto start = Clock::now();
        const auto client = std::make_unique<Client>(started.port());
        client->ask("HEAD", address);
        const bool served = client->head().status == 200 && Clock::now() - start < 2s;
        std::this_thread::sleep_for(300ms);  // time in which one too many could be ended
        return served;
    };
    CHECK(serves_one_more());
    CHECK(half.ended());
    // Its place is free again, so nobody else had to go.
    used.ask("HEAD", address);
    CHECK(used.head().status == 200);
    go = true;
    for (auto& each : busy) CHECK(each->body(1000) == bytes(0, 1000));
}

// Between two requests a connection is idle too, for a moment.
TEST(connection_that_was_just_used_stays) {
    Started started({1000, whole});
    const auto start = Clock::now();
    std::vector<std::unique_ptr<Client>> clients;
    for (int i = 0; i < 8; ++i) {
        clients.push_back(std::make_unique<Client>(started.port()));
        clients.back()->ask("HEAD", address);
        CHECK(clients.back()->head().status == 200);
    }
    CHECK(ask(started.port(), "HEAD", address).status == 200);
    CHECK(Clock::now() - start >= 500ms);
    CHECK(clients[0]->ended());
}

TEST(a_wait_leaves_the_turn_to_others) {
    std::atomic<int> waiting = 0;
    std::atomic<bool> go = false;
    Started started({1000,
                     [&](uint64_t from, uint64_t to, const Sink& sink, Stop stop) { return to == 1000 && !go ? FetchEnd::Offline : whole(from, to, sink, stop); }},
                    [&](std::chrono::milliseconds, Stop stop) {
                        ++waiting;
                        until([&] { return go || stop; });
                        return !stop;
                    });
    std::vector<std::unique_ptr<Client>> clients;
    for (int i = 0; i < 4; ++i) {
        clients.push_back(std::make_unique<Client>(started.port()));
        clients.back()->ask("GET", address);
    }
    CHECK(until([&] { return waiting == 4; }));
    Client client(started.port());
    client.ask("GET", address, "bytes=0-9");
    CHECK(client.head().status == 206 && client.body(10) == bytes(0, 10));
    CHECK(started.state().waiting);
    go = true;
    for (auto& each : clients) CHECK(each->head().status == 200 && each->body(1000) == bytes(0, 1000));
    CHECK(until([&] { return !started.state().waiting; }));
}

TEST(server_ends_within_a_second) {
    std::vector<std::unique_ptr<Client>> clients;
    std::atomic<int> calls = 0;
    Clock::time_point start;
    {
        // The real wait. One client is silent, one reads nothing, four have a silent RomM or an offline one, the others wait for a turn.
        Started started({100 * mega, [&](uint64_t from, uint64_t to, const Sink& sink, Stop stop) {
                             const int call = ++calls;
                             if (call == 1) return FetchEnd::Offline;
                             if (call == 2) return whole(from, to, sink, stop);
                             return silence(stop);
                         }});
        for (int i = 0; i < 8; ++i) {
            clients.push_back(std::make_unique<Client>(started.port(), 65536));
            if (i == 7) break;
            clients.back()->ask("GET", address);
            CHECK(clients.back()->head().status == 200);
            CHECK(until([&] { return calls > std::min(i, 3); }));
        }
        CHECK(started.state().waiting);
        start = Clock::now();
    }
    CHECK(Clock::now() - start < 1s);
    CHECK(clients.back()->ended());
}

TEST(port_that_is_taken) {
    StreamServer first(0);
    CHECK(first.start());
    CHECK(first.port() != 0);
    {
        StreamServer second(first.port());
        CHECK(!second.start());
    }
    CHECK(ask(first.port(), "GET", "/").status == 404);  // the first one still works
    uint16_t port = 0;
    {
        std::unique_ptr<Client> client;
        Started started({1000, whole});
        port = started.port();
        client = std::make_unique<Client>(port);
        client->ask("HEAD", address);
        CHECK(client->head().status == 200);
    }
    // Used again at once, though the system still remembers the connection, which the server ended first.
    StreamServer again(port);
    CHECK(again.start() && again.port() == port);
}

TEST(only_this_machine_reaches_it) {
    Started started({1000, whole});
    ifaddrs* all = nullptr;
    CHECK(getifaddrs(&all) == 0);
    int tried = 0;
    for (const ifaddrs* each = all; each; each = each->ifa_next) {
        if (!each->ifa_addr || each->ifa_addr->sa_family != AF_INET) continue;
        sockaddr_in to = *reinterpret_cast<const sockaddr_in*>(each->ifa_addr);
        if (ntohl(to.sin_addr.s_addr) >> 24 == 127) continue;
        to.sin_port = htons(started.port());
        const int fd = socket(AF_INET, SOCK_STREAM, 0);
        CHECK(connect(fd, reinterpret_cast<const sockaddr*>(&to), sizeof to) != 0 && errno == ECONNREFUSED);
        close(fd);
        ++tried;
    }
    freeifaddrs(all);
    CHECK(tried > 0);
}

// A source may hold something that uses the server when it is let go.
struct AsksAtTheEnd {
    StreamServer& server;
    std::atomic<int>& count;
    ~AsksAtTheEnd() {
        server.state("game");
        ++count;
    }
};

TEST(sources_are_let_go_without_the_lock) {
    std::atomic<int> gone = 0, fetching = 0, waiting = 0;
    std::atomic<bool> go = false;
    {
        StreamServer server(0, [&](std::chrono::milliseconds, Stop) -> bool {
            ++waiting;
            until([&] { return go.load(); });
            throw std::runtime_error("no memory");
        });
        CHECK(server.start());
        const auto offer = [&](FetchEnd end) {
            const std::shared_ptr<AsksAtTheEnd> held(new AsksAtTheEnd{server, gone});
            server.offer("game", {1000, [&, held, end](uint64_t, uint64_t, const Sink&, Stop stop) {
                                      ++fetching;
                                      return end == FetchEnd::Stopped ? silence(stop) : end;
                                  }});
        };
        offer(FetchEnd::Stopped);
        offer(FetchEnd::Stopped);
        CHECK(gone == 1);  // replaced
        server.withdraw("game");
        CHECK(gone == 2);
        // The connection is the last one to have it: after a fetch, and after an exception.
        Client client(server.port()), other(server.port());
        offer(FetchEnd::Stopped);
        client.ask("GET", address);
        CHECK(until([&] { return fetching == 1; }));
        server.withdraw("game");
        CHECK(until([&] { return gone == 3; }));
        offer(FetchEnd::Offline);
        other.ask("GET", address);
        CHECK(until([&] { return waiting == 1; }));
        server.withdraw("game");
        go = true;
        CHECK(until([&] { return gone == 4; }));
        offer(FetchEnd::Stopped);
    }
    CHECK(gone == 5);  // the server's end
}

// With the real Http and the fake RomM server, whose files have another pattern.
std::string romm(const std::string& path) {
    const char* port = std::getenv("RB_PORT_MAIN");
    if (!port) throw std::runtime_error("run the tests with tests/run.sh");
    return "http://127.0.0.1:" + std::string(port) + path;
}
StreamSource from_romm(const std::string& path, uint64_t size) {
    return {size, [url = romm(path), size](uint64_t from, uint64_t to, const Sink& sink, Stop stop) {
                rb::Fetch request;
                request.url = url;
                request.offset = from;
                request.end = to;
                request.expectedSize = size;
                request.stop = &stop;
                return rb::curl_http("")->fetch(request, sink);
            }};
}

TEST(through_the_real_http) {
    Waits waits;
    // Every connection breaks after 300,000 bytes.
    Started started(from_romm("/drop/300000/file/5368709120/stream", 5'368'709'120), waits.function());
    Client client(started.port());
    client.ask("GET", address, "bytes=4294967000-4295966999");
    CHECK(client.head().status == 206);
    const std::string data = client.body(1'000'000);
    CHECK(data.size() == 1'000'000);
    bool same = true;
    for (size_t i = 0; i < data.size(); ++i) same = same && data[i] == static_cast<char>((4'294'967'000 + i) * 7 % 251);
    CHECK(same);
    CHECK((waits.seconds == std::vector<long long>{1, 1, 1}));
    // The size on the server is another one.
    started.server.offer("game", from_romm("/file/1000/stream", 999));
    Client next(started.port());
    next.ask("GET", address, "bytes=0-99");
    CHECK(next.head().status == 206 && next.ended());
    CHECK(started.state().ended == FetchEnd::Changed);
}

}  // namespace

TEST_MAIN
