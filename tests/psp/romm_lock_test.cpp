// A PSP that has no room for the lock which all threads that read JSON share. It is made before main, so this is a program of its own.
#include "../../core/source/lock.hpp"
#include "check.hpp"
#include "rb/romm.hpp"

namespace {

[[gnu::constructor(101)]] void no_lock() { rb::Lock::failForTest = true; }

struct Server final : rb::Http {
    rb::Net send(const rb::Request&, rb::Reply& reply) override {
        reply = {200, R"({"SYSTEM":{"VERSION":"5.5.2"}})"};
        return rb::Net::Ok;
    }
    rb::FetchEnd fetch(const rb::Fetch&, const rb::Sink&) override { return rb::FetchEnd::Offline; }
};

}  // namespace

TEST(without_the_lock_nothing_is_read) {
    rb::Lock::failForTest = false;
    Server server;
    std::string found = "before";
    CHECK(rb::Romm(server, {"http://romm.example:80", "made-up-token", "", "", 0}).version(found) == rb::Api::NoMemory && found.empty());
}

TEST_MAIN
