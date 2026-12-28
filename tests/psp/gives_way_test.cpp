// A request that ends for something more urgent, and is asked again.
#include "../check.hpp"
#include "../../core/source/gives_way.hpp"

#include <string>
#include <vector>

using rb::FetchEnd;
using rb::GivesWay;
using rb::Net;

namespace {

// Says "answer" after `silent` looks at keepGoing. Of a file it gives 4 bytes at a time, with one look before each.
struct Slow final : rb::Http {
    std::atomic<bool>& wanted;
    int wantedAt;  // the look at which the other work comes; 0: never
    int looks = 0;
    std::vector<std::string> asked;
    std::string content = "0123456789abcdef";
    explicit Slow(std::atomic<bool>& w, int at) : wanted(w), wantedAt(at) {}
    bool goes_on(const std::function<bool()>& keepGoing) {
        if (++looks == wantedAt) wanted = true;
        return !keepGoing || keepGoing();
    }
    Net send(const rb::Request& request, rb::Reply& reply) override {
        asked.push_back(request.method + " " + request.url + " " + request.body);
        reply.body += "half";
        for (int i = 0; i < 3; ++i)
            if (!goes_on(request.keepGoing)) return Net::Stopped;
        reply = {200, "answer"};
        return Net::Ok;
    }
    FetchEnd fetch(const rb::Fetch& request, const rb::Sink& sink) override {
        asked.push_back(std::to_string(request.offset) + (request.validator ? " " + *request.validator : ""));
        if (request.validator && request.offset == 0) *request.validator = "v1";
        for (size_t at = request.offset; at < content.size(); at += 4) {
            if (!goes_on(request.keepGoing)) return FetchEnd::Stopped;
            if (!sink(content.data() + at, 4)) return FetchEnd::SinkFailed;
        }
        return FetchEnd::Complete;
    }
};
struct Both {
    std::atomic<bool> wanted = false;
    int done = 0;
    bool goesOn = true;
    Slow* slow;
    std::unique_ptr<GivesWay> http;
    explicit Both(int at) {
        auto inner = std::make_unique<Slow>(wanted, at);
        slow = inner.get();
        http = std::make_unique<GivesWay>(std::move(inner), wanted, [this] {
            ++done;
            wanted = false;
            return goesOn;
        });
    }
};

// Its lookup of the server's name ends at once when the lookups' stop says so, and then curl says only that there is no such server.
struct Lookup final : rb::Http {
    std::atomic<bool>& wanted;
    const std::atomic<bool>* stop = nullptr;  // of this thread's lookups
    int asked = 0, unstoppable = 0;
    explicit Lookup(std::atomic<bool>& w) : wanted(w) {}
    bool resolves() {
        unstoppable += !stop;
        if (++asked == 1) wanted = true;
        return !stop || !*stop;
    }
    Net send(const rb::Request&, rb::Reply& reply) override {
        if (!resolves()) return reply.nameMissing = true, Net::Offline;
        reply = {200, "answer"};
        return Net::Ok;
    }
    FetchEnd fetch(const rb::Fetch&, const rb::Sink& sink) override {
        return !resolves() ? FetchEnd::Offline : sink("0123", 4) ? FetchEnd::Complete : FetchEnd::SinkFailed;
    }
};

}  // namespace

TEST(a_lookup_ends_too) {
    for (const char* method : {"GET", "POST", "fetch"}) {
        std::atomic<bool> wanted = false;
        int done = 0;
        auto inner = std::make_unique<Lookup>(wanted);
        Lookup& lookup = *inner;
        GivesWay http(std::move(inner), wanted, [&] {
            ++done;
            wanted = false;
            return true;
        }, [&](const std::atomic<bool>* stop) { lookup.stop = stop; });
        rb::Reply reply;
        std::string got;
        if (method == std::string("fetch")) {
            CHECK(http.fetch({.url = "f", .bearer = "", .expectedSize = 4}, [&](const char* data, size_t size) {
                got.append(data, size);
                return true;
            }) == FetchEnd::Complete && got == "0123");
        } else {
            CHECK(http.send({method, "a", "", ""}, reply) == Net::Ok && reply.body == "answer" && !reply.nameMissing);
        }
        const bool post = method == std::string("POST");  // the server may have got it
        CHECK(done == !post && lookup.asked == (post ? 1 : 2) && lookup.unstoppable == post && !lookup.stop);
    }
}

TEST(a_server_that_is_away_is_asked_once) {
    std::atomic<bool> wanted = false;
    struct Away final : rb::Http {
        int asked = 0;
        Net send(const rb::Request&, rb::Reply&) override { return ++asked, Net::Offline; }
        FetchEnd fetch(const rb::Fetch&, const rb::Sink&) override { return ++asked, FetchEnd::Offline; }
    };
    auto inner = std::make_unique<Away>();
    Away& away = *inner;
    GivesWay http(std::move(inner), wanted, [] { return true; });
    rb::Reply reply;
    CHECK(http.send({"GET", "a", "", ""}, reply) == Net::Offline && away.asked == 1);
    CHECK(http.fetch({.url = "f", .bearer = "", .expectedSize = 4}, [](const char*, size_t) { return true; }) == FetchEnd::Offline && away.asked == 2);
}

TEST(a_question_is_asked_again) {
    for (const int at : {0, 1, 2, 3}) {
        Both both(at);
        rb::Reply reply;
        CHECK(both.http->send({"GET", "a", "", ""}, reply) == Net::Ok && reply.body == "answer" && reply.status == 200);
        CHECK(both.done == (at > 0) && both.slow->asked.size() == (at > 0 ? 2u : 1u) && both.slow->asked.back() == "GET a ");
    }
}

TEST(not_when_the_app_ends) {
    Both both(2);
    both.goesOn = false;
    rb::Reply reply;
    CHECK(both.http->send({"GET", "a", "", ""}, reply) == Net::Stopped && both.done == 1 && both.slow->asked.size() == 1);
}

TEST(the_askers_own_stop_ends_it) {
    Both both(0);
    rb::Reply reply;
    rb::Request request{"GET", "a", "", ""};
    int left = 1;
    request.keepGoing = [&] { return left-- > 0; };
    CHECK(both.http->send(request, reply) == Net::Stopped && both.done == 0 && both.slow->asked.size() == 1);
}

// The server can have done it already.
TEST(what_changes_something_is_sent_once) {
    for (const char* method : {"POST", "DELETE"}) {
        Both both(1);
        rb::Reply reply;
        CHECK(both.http->send({method, "a", "{}", ""}, reply) == Net::Ok && both.done == 0 && both.slow->asked.size() == 1);
    }
}

TEST(a_file_goes_on_where_it_was) {
    for (const int at : {1, 3}) {
        Both both(at);
        std::string got;
        CHECK(both.http->fetch({.url = "f", .bearer = "", .expectedSize = 16}, [&](const char* data, size_t size) {
            got.append(data, size);
            return true;
        }) == FetchEnd::Complete);
        CHECK(got == both.slow->content && both.done == 1 && both.slow->asked.size() == 2);
        CHECK(both.slow->asked[1] == (at == 1 ? "0 v1" : "8 v1"));
    }
    Both both(0);
    CHECK(both.http->fetch({.url = "f", .bearer = "", .expectedSize = 16}, [](const char*, size_t) { return false; }) == FetchEnd::SinkFailed);
}

TEST_MAIN
