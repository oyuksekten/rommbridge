// The console test helper's answer to the test app.
#include "check.hpp"
#include "installer_sim.hpp"
#include "rb/hello_server.hpp"
#include "rb/http.hpp"

using namespace std::chrono_literals;

struct Hello {
    rb::HelloServer server;
    explicit Hello(const std::string& key = "0123456789abcdef") : server(0, key, "1.2", [] { return 61'999ms; }) {
        if (!server.start()) throw std::runtime_error("cannot start");
    }
    std::pair<int, std::string> ask(const std::string& target, const std::string& method = "GET") {
        sim::Client client(server.port());
        client.ask(method, target);
        const sim::Answer answer = client.head();
        return {answer.status, client.body(answer.length())};
    }
};

TEST(hello_with_the_key) {
    Hello hello;
    CHECK(hello.ask("/hello?key=0123456789abcdef") == std::pair(200, std::string("1.2\n61\n")));
    rb::Reply reply;
    const std::string url = "http://127.0.0.1:" + std::to_string(hello.server.port()) + "/hello?key=0123456789abcdef";
    CHECK(rb::curl_http("")->send({"GET", url, "", ""}, reply) == rb::Net::Ok && reply.body == "1.2\n61\n");
}

TEST(hello_without_the_key) {
    Hello hello;
    for (const std::string target : {"/hello", "/hello?key=", "/hello?key=0123456789abcde", "/hello?key=0123456789abcdef0",
                                     "/hello?key=0123456789abcdeF", "/hello?a=1", "/hello?key=0123456789abcdef&a=1"})
        CHECK(hello.ask(target) == std::pair(403, std::string()));
    CHECK(hello.ask("/?key=0123456789abcdef").first == 404 && hello.ask("/hello/?key=0123456789abcdef").first == 404);
    CHECK(hello.ask("/hello?key=0123456789abcdef", "POST").first == 405);
    Hello none("");
    CHECK(none.ask("/hello?key=").first == 403 && none.ask("/hello").first == 403);
}

TEST(hello_and_clients_that_do_not_ask) {
    Hello hello;
    {
        sim::Client silent(hello.server.port()), large(hello.server.port()), gone(hello.server.port());
        large.send(std::string(3000, 'a'));
        gone.break_off();
        CHECK(hello.ask("/hello?key=0123456789abcdef").first == 200);  // after about a second
    }
    rb::HelloServer second(hello.server.port(), "a", "1", [] { return 0ms; });
    CHECK(!second.start());
}

TEST(hello_ends_a_client_that_sends_a_byte_now_and_then) {
    Hello hello;
    sim::Client slow(hello.server.port());
    const auto begin = std::chrono::steady_clock::now();
    const auto time = [&] { return std::chrono::steady_clock::now() - begin; };
    bool ended = false;
    while (!ended && time() < 5s) {
        try {
            slow.send("a");
        } catch (const std::exception&) {
            ended = true;
        }
        std::this_thread::sleep_for(100ms);
    }
    CHECK(ended && time() > 900ms && time() < 3s);
}

TEST(hello_ends_quickly_while_a_client_is_silent) {
    auto hello = std::make_unique<Hello>();
    sim::Client silent(hello->server.port());
    std::this_thread::sleep_for(150ms);  // until it is talked to
    const auto begin = std::chrono::steady_clock::now();
    hello.reset();
    CHECK(std::chrono::steady_clock::now() - begin < 500ms);
    CHECK(silent.ended());
}

TEST_MAIN
