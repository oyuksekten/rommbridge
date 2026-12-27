#include "check.hpp"
#include "counting_http.hpp"
#include "request_log.hpp"

#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace {

struct Told {
    std::array<rb::Activity, 3> activities;
    RequestLog log{activities};
    std::vector<std::string> lines;
    // What the log got from this look.
    std::vector<std::string> at(int64_t ms) {
        lines.clear();
        log.look(ms, [this](const char* what, long long value) { lines.push_back(what + (" " + std::to_string(value))); });
        return lines;
    }
};
using Lines = std::vector<std::string>;
constexpr int64_t frame = 16;

}  // namespace

TEST(idle_and_quick_requests_are_not_told) {
    Told told;
    for (int64_t ms = 0; ms < 100'000; ms += frame) {
        if (ms % 4096 == 0) told.activities[1].begin();
        if (ms % 4096 == 2048) told.activities[1].end(7);
        CHECK(told.at(ms).empty());
    }
}

TEST(a_slow_request_is_told_by_step) {
    Told told;
    rb::Activity& downloads = told.activities[2];
    downloads.begin();
    CHECK(told.at(1000).empty());
    CHECK(told.at(6000).empty());
    CHECK(told.at(6001) == Lines{"downloads request, lookup, after ms: 5001"});
    CHECK(told.at(6017).empty());
    downloads.reach(rb::Step::Connect);
    CHECK(told.at(7000) == Lines{"downloads request, connect, after ms: 6000"});
    downloads.reach(rb::Step::Lookup);  // never back
    CHECK(told.at(7016).empty());
    downloads.end(28);
    CHECK(told.at(21000) == (Lines{"downloads request ended, connect, after ms: 20000", "downloads request ended, curl code: 28"}));
    CHECK(told.at(21016).empty());
    CHECK(told.at(90000).empty());
}

TEST(only_the_last_request_counts) {
    Told told;
    rb::Activity& jobs = told.activities[0];
    // Each of these takes 3 seconds, one right after the other.
    for (int64_t ms = 0; ms < 60'000; ms += 1000) {
        if (ms % 3000 == 0) {
            if (ms > 0) jobs.end(0);
            jobs.begin();
        }
        CHECK(told.at(ms).empty());
    }
    // A slow one ends, and the next begins between two looks.
    CHECK(told.at(62'100) == Lines{"jobs request, lookup, after ms: 5100"});
    jobs.end(35);
    jobs.begin();
    CHECK(told.at(62'116) == (Lines{"jobs request ended, lookup, after ms: 5116", "jobs request ended, curl code: 35"}));
    CHECK(told.at(67'116).empty());
    CHECK(told.at(67'117) == Lines{"jobs request, lookup, after ms: 5001"});
    // Two end between two looks: how the slow one ended is no longer known.
    jobs.end(1);
    jobs.begin();
    jobs.end(2);
    CHECK(told.at(68'000) == Lines{"jobs request ended, after ms: 5884"});
    CHECK(told.at(80'000).empty());
}

TEST(the_socket_setting_is_told_once) {
    Told told;
    CHECK(told.at(0).empty());
    told.activities[1].socketError = 0;
    CHECK(told.at(1) == Lines{"SO_NBIO error, 0 is good: 0"});
    told.activities[0].socketError = 0;
    told.activities[2].socketError = 0;
    CHECK(told.at(2).empty());
    // A failure is told each time that a thread gets another result.
    told.activities[2].socketError = 22;
    CHECK(told.at(3) == Lines{"SO_NBIO error, 0 is good: 22"});
    CHECK(told.at(4).empty());
    told.activities[2].socketError = 0;
    CHECK(told.at(5).empty());
}

TEST(what_a_thread_is_in) {
    Told told;
    told.activities[1].begin();
    told.activities[1].reach(rb::Step::Handshake);
    CHECK(std::string(step_name(told.activities[0])) == "no request");
    CHECK(std::string(step_name(told.activities[1])) == "handshake");
}

TEST(what_quitting_may_still_do) {
    Told told;
    const std::array<bool, 3> all = {true, true, true}, noDownloads = {true, true, false}, noJobs = {false, true, false};
    CHECK(only_the_network_holds(told.activities, all));
    // Between two requests, or giving the drive what came in: the drive may hang.
    CHECK(!only_the_network_holds(told.activities, noDownloads));
    told.activities[2].begin();
    for (const rb::Step step : {rb::Step::Lookup, rb::Step::Connect, rb::Step::Handshake, rb::Step::FirstByte}) {
        told.activities[2].reach(step);
        CHECK(only_the_network_holds(told.activities, noDownloads));
    }
    CHECK(!only_the_network_holds(told.activities, noJobs));
    told.activities[0].begin();
    CHECK(only_the_network_holds(told.activities, noJobs));
    told.activities[2].reach(rb::Step::Body);
    CHECK(!only_the_network_holds(told.activities, noJobs));
    CHECK(only_the_network_holds(told.activities, all));
}

TEST(bytes_of_downloads_are_counted) {
    struct Two final : rb::Http {
        rb::Net send(const rb::Request&, rb::Reply& reply) override { return reply.body = "answer", rb::Net::Ok; }
        rb::FetchEnd fetch(const rb::Fetch&, const rb::Sink& sink) override {
            return sink("abc", 3) && sink("de", 2) ? rb::FetchEnd::Complete : rb::FetchEnd::SinkFailed;
        }
    };
    std::atomic<uint32_t> bytes = 0;
    CountingHttp http(std::make_unique<Two>(), bytes);
    std::string got;
    CHECK(http.fetch({}, [&](const char* data, size_t size) { return got.append(data, size), true; }) == rb::FetchEnd::Complete);
    CHECK(got == "abcde" && bytes == 5);
    CHECK(http.fetch({}, [](const char*, size_t) { return false; }) == rb::FetchEnd::SinkFailed && bytes == 8);
    rb::Reply reply;
    CHECK(http.send({}, reply) == rb::Net::Ok && reply.body == "answer" && bytes == 8);
}

TEST_MAIN
