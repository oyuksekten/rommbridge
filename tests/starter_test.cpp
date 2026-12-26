// How the PS5's installed starter asks to be turned into the app, and how the helper knows it again.
#include <dlfcn.h>
#include <sys/ptrace.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <csignal>
#include <cstring>
#include <mutex>
#include <thread>

#include "../core/install/local_socket.hpp"
#include "../ps5/starter/ask.hpp"
#include "../ps5/starter/mark.hpp"
#include "check.hpp"
#include "installer_sim.hpp"
#include "rb/hello_server.hpp"
#include "rb/starter_desk.hpp"

using namespace std::chrono_literals;
using rb::ps5::Helper;

// What this thread gives its sockets. While it counts, each look at its clock takes a millisecond.
struct Calls {
    bool counts = false;
    long looks = 0;
    int limits = 0, zeros = 0, connects = 0, connectsWithoutLimit = 0;
};
static thread_local Calls calls;

template <typename Function>
static Function* real(const char* name) {
    return reinterpret_cast<Function*>(dlsym(RTLD_NEXT, name));
}

extern "C" int clock_gettime(clockid_t clock, timespec* time) noexcept {
    const auto result = static_cast<int>(syscall(SYS_clock_gettime, clock, time));
    if (calls.counts) {
        const long nanoseconds = time->tv_nsec + ++calls.looks * 1'000'000;
        time->tv_sec += nanoseconds / 1'000'000'000;
        time->tv_nsec = nanoseconds % 1'000'000'000;
    }
    return result;
}

extern "C" int setsockopt(int socket, int level, int name, const void* value, socklen_t size) noexcept {
    if (calls.counts && (name == SO_SNDTIMEO || name == SO_RCVTIMEO)) {
        const auto* time = static_cast<const timeval*>(value);
        ++calls.limits;
        if (time->tv_sec <= 0 && time->tv_usec <= 0) ++calls.zeros;
    }
    return real<decltype(setsockopt)>("setsockopt")(socket, level, name, value, size);
}

extern "C" int connect(int socket, const sockaddr* address, socklen_t size) {
    if (calls.counts) {
        ++calls.connects;
        if (calls.limits < 2 * calls.connects) ++calls.connectsWithoutLimit;
    }
    return real<decltype(connect)>("connect")(socket, address, size);
}

static const std::string good = "pid=123&version=abc1234+&modules=Net:80020002,Keyboard:8002000d";

TEST(a_request_is_read) {
    const auto request = rb::read_starter_request(good);
    CHECK(request && request->pid == 123 && request->version == "abc1234+" && request->modules == "Net:80020002,Keyboard:8002000d");
    CHECK(rb::read_starter_request("pid=2147483647&version=1&modules="));
}

TEST(a_wrong_request_is_refused) {
    for (const std::string query :
         {"", "pid=123", "pid=123&version=1", "version=1&pid=123&modules=", "pid=&version=1&modules=", "pid=0&version=1&modules=",
          "pid=1&version=1&modules=", "pid=-1&version=1&modules=", "pid=12a&version=1&modules=", "pid= 12&version=1&modules=",
          "pid=2147483648&version=1&modules=", "pid=99999999999999999999&version=1&modules=", "pid=123&version=&modules=",
          "pid=123&version=a%0Ab&modules=", "pid=123&version=a\nb&modules=", "pid=123&version=1&modules=a&more=1", "pid=123&version&modules"})
        CHECK(!rb::read_starter_request(query));
    CHECK(!rb::read_starter_request("pid=123&version=" + std::string(41, 'a') + "&modules="));
    CHECK(!rb::read_starter_request("pid=123&version=1&modules=" + std::string(301, 'a')));
}

TEST(the_desk_has_one_request_at_a_time) {
    uint64_t number = 0xab;
    rb::StarterDesk desk([&] { return number++; });
    CHECK(!desk.answer("pid=0") && !desk.wait(0ms));
    CHECK(desk.answer(good) == "wait 00000000000000ab\n");
    CHECK(desk.answer(good) == "busy\n");
    const auto request = desk.wait(0ms);
    CHECK(request && request->pid == 123 && request->nonce == 0xab);
    CHECK(desk.answer(good) == "busy\n" && !desk.wait(0ms));  // while it is worked on
    desk.done(true);
    CHECK(desk.answer(good).value().substr(0, 5) == "wait ");
    CHECK(desk.wait(0ms)->nonce != 0xab);
}

TEST(the_desk_rests_after_a_failure) {
    rb::StarterDesk desk([] { return 1; });
    desk.answer(good);
    desk.wait(0ms);
    desk.done(false);
    CHECK(desk.answer(good) == "busy\n");
    std::this_thread::sleep_for(1050ms);
    CHECK(desk.answer(good) != "busy\n");
}

TEST(a_closed_desk_tells_nobody_to_wait) {
    rb::StarterDesk desk([] { return 1; });
    CHECK(!desk.close());
    CHECK(desk.answer(good) == "busy\n" && !desk.wait(0ms));
    desk.done(true);
    CHECK(desk.answer(good) == "busy\n");
    // One that came just before.
    rb::StarterDesk late([] { return 1; });
    late.answer(good);
    CHECK(late.close() && !late.wait(0ms) && late.answer(good) == "busy\n");
}

TEST(a_line_that_comes_too_often_is_left_out) {
    rb::Seldom line(60s);
    const std::chrono::steady_clock::time_point begin{};
    CHECK(line.due(begin) && !line.due(begin) && !line.due(begin + 59s));
    CHECK(line.due(begin + 60s) && !line.due(begin + 61s) && line.due(begin + 500s));
}

TEST(the_desk_takes_nobody_without_a_random_number) {
    rb::StarterDesk desk([] { return 0; });
    CHECK(desk.answer(good) == "busy\n" && !desk.wait(0ms));
}

TEST(the_desk_wakes_the_one_who_waits) {
    rb::StarterDesk desk([] { return 7; });
    std::thread server([&] {
        std::this_thread::sleep_for(100ms);
        desk.answer(good);
    });
    const auto begin = std::chrono::steady_clock::now();
    const auto request = desk.wait(10s);
    CHECK(request && request->nonce == 7 && std::chrono::steady_clock::now() - begin < 5s);
    server.join();
}

struct Server {
    rb::StarterDesk desk{[] { return 0x123456789abcdef0; }};
    rb::HelloServer hello{0, "0123456789abcdef", "1.2", [] { return 1s; }, [this](std::string_view query) { return desk.answer(query); }};
    Server() {
        if (!hello.start()) throw std::runtime_error("cannot start");
    }
};

TEST(the_server_knows_the_starter_only_when_it_is_told) {
    const auto status = [](rb::HelloServer& server, const std::string& target) {
        sim::Client client(server.port());
        client.ask("GET", target);
        return client.head().status;
    };
    Server server;
    CHECK(status(server.hello, "/start?pid=0") == 400 && status(server.hello, "/start") == 400);
    CHECK(status(server.hello, "/start?" + good) == 200 && server.desk.wait(0ms));
    CHECK(status(server.hello, "/hello") == 403);
    rb::HelloServer other(0, "a", "1", [] { return 1s; });
    CHECK(other.start() && status(other, "/start?" + good) == 404);
}

TEST(the_starter_gets_its_nonce) {
    Server server;
    const auto answer = rb::ps5::ask_helper(server.hello.port(), 4321, "abc1234+", "Net:80020002", 2000);
    CHECK(answer.helper == Helper::Comes && answer.nonce == 0x123456789abcdef0);
    const auto request = server.desk.wait(0ms);
    CHECK(request && request->pid == 4321 && request->version == "abc1234+" && request->modules == "Net:80020002");
}

TEST(the_starter_asks_again_until_the_helper_is_free) {
    Server server;
    server.desk.answer(good);
    CHECK(rb::ps5::ask_helper(server.hello.port(), 4321, "1", "", 500).helper == Helper::Busy);
    std::thread worker([&] {
        std::this_thread::sleep_for(400ms);
        server.desk.wait(0ms);
        server.desk.done(true);
    });
    CHECK(rb::ps5::ask_helper(server.hello.port(), 4321, "1", "", 5000).helper == Helper::Comes);
    worker.join();
}

TEST(the_starter_does_not_wait_longer_than_allowed) {
    const auto silent = [](uint16_t port) {
        const auto begin = std::chrono::steady_clock::now();
        const auto answer = rb::ps5::ask_helper(port, 4321, "1", "", 700);
        const auto time = std::chrono::steady_clock::now() - begin;
        return answer.helper == Helper::Silent && time >= 600ms && time < 2s;
    };
    uint16_t port = 0;
    const int listener = rb::listen_here(port);  // takes a connection and never answers
    CHECK(silent(port));
    close(listener);
    CHECK(silent(port));  // nobody there
}

TEST(no_call_of_the_starter_is_without_a_time_limit) {
    uint16_t port = 0;
    const int nobody = rb::listen_here(port);
    close(nobody);
    int connects = 0, zeros = 0, unlimited = 0;
    for (int milliseconds = 1; milliseconds <= 40; ++milliseconds) {
        calls = {};
        calls.counts = true;
        rb::ps5::ask_helper(port, 4321, "1", "", milliseconds);
        calls.counts = false;
        connects += calls.connects;
        zeros += calls.zeros;
        unlimited += calls.connectsWithoutLimit;
    }
    CHECK(connects > 0);
    CHECK(zeros == 0);  // for the system this is no limit at all
    CHECK(unlimited == 0);
}

TEST(a_strange_answer_is_no_yes) {
    uint16_t port = 0;
    const int listener = rb::listen_here(port);
    std::atomic<bool> end = false;
    std::mutex mutex;
    std::string text;
    std::thread page([&] {
        while (!end) {
            if (!rb::ready(listener, POLLIN, 20)) continue;
            const int one = accept(listener, nullptr, nullptr);
            char question[600];
            if (one >= 0 && recv(one, question, sizeof question, 0) > 0) {
                const std::lock_guard guard(mutex);
                send(one, text.data(), text.size(), MSG_NOSIGNAL);
            }
            close(one);
        }
    });
    const std::string head = "HTTP/1.1 200 OK\r\n\r\n";
    for (const auto& [reply, helper] : {std::pair(std::string("hello\r\n\r\nwait 1234567812345678\n"), Helper::Silent),
                                        std::pair(std::string("HTTP/1.1 404 Not Found\r\n\r\nwait 1234567812345678\n"), Helper::Busy),
                                        std::pair(head + "wait 123456781234567\n", Helper::Busy), std::pair(head + "wait 0000000000000000\n", Helper::Busy),
                                        std::pair(head + "wait 12345678123456789\n", Helper::Busy), std::pair(head + "wait", Helper::Busy),
                                        std::pair(head + std::string(2000, 'a'), Helper::Busy)}) {
        {
            const std::lock_guard guard(mutex);
            text = reply;
        }
        CHECK(rb::ps5::ask_helper(port, 4321, "1", "", 100).helper == helper);
    }
    end = true;
    page.join();
    close(listener);
}

// ---- The mark ----

static constexpr uint64_t nonce = 0x1122334455667788;
static const rb_mark mark{RB_STARTER_MAGIC, nonce, 0x1000, 0x1020, 0x1030};
static const rb_registers there{0x1008, 0x5000, RB_STARTER_MAGIC, nonce};

TEST(our_starter_is_known) {
    CHECK(!rb_not_our_starter("PPSA97512", &there, &mark, nonce));
    rb_registers first = there, last = there;
    first.rip = 0x1000;
    last.rip = 0x101f;
    CHECK(!rb_not_our_starter("PPSA97512", &first, &mark, nonce) && !rb_not_our_starter("PPSA97512", &last, &mark, nonce));
}

TEST(another_process_is_left_alone) {
    for (const char* title : {"", "PPSA97511", "PPSA975120", "PPSA9751", "ppsa97512", "CUSA97512", "FAKE00000", "NPXS40112"})
        CHECK(rb_not_our_starter(title, &there, &mark, nonce));
    // The right title, but not this request's process, or it does something else.
    CHECK(rb_not_our_starter("PPSA97512", &there, &mark, nonce + 1));
    CHECK(rb_not_our_starter("PPSA97512", &there, nullptr, nonce));
    const auto refused = [](auto change) {
        rb_registers registers = there;
        rb_mark other = mark;
        change(registers, other);
        return rb_not_our_starter("PPSA97512", &registers, &other, registers.r13 ? nonce : 0) != nullptr;
    };
    CHECK(refused([](auto& r, auto&) { r.rip = 0xfff; }) && refused([](auto& r, auto&) { r.rip = 0x1020; }));
    CHECK(refused([](auto& r, auto&) { r.r12 = 0; }) && refused([](auto& r, auto&) { r.r13 = 1; }));
    CHECK(refused([](auto& r, auto& m) { r.r13 = m.nonce = 0; }));
    CHECK(refused([](auto&, auto& m) { m.magic = 0; }) && refused([](auto&, auto& m) { m.nonce = 1; }));
    CHECK(refused([](auto& r, auto& m) { m.from = 0, m.to = UINT64_MAX, m.after = UINT64_MAX, r.rip = 5; }));
    CHECK(refused([](auto&, auto& m) { m.after = 0; }) && refused([](auto&, auto& m) { m.after = 0x100000; }));
}

TEST(the_process_that_has_the_app_is_known_until_another_gets_its_number) {
    const rb_process none{}, app{123, 5'000'001};
    CHECK(rb_is_same_process(&app, 123, 5'000'001));
    CHECK(!rb_is_same_process(&app, 124, 5'000'001) && !rb_is_same_process(&app, 123, 5'000'002));
    CHECK(!rb_is_same_process(&none, 123, 5'000'001) && !rb_is_same_process(&none, 0, 0));
    // When the system didn't say one of the starts, better leave it alone.
    const rb_process unknown{123, 0};
    CHECK(rb_is_same_process(&app, 123, 0) && rb_is_same_process(&unknown, 123, 5'000'001));
}

TEST(the_mark_ends_by_itself) {
    rb_mark own{};
    const auto begin = std::chrono::steady_clock::now();
    rb_wait_at_mark(&own, nonce, rb::ps5::processor_clock() + 200'000'000);  // 0.04 to 0.2 seconds
    const auto time = std::chrono::steady_clock::now() - begin;
    CHECK(time > 10ms && time < 5s);
    CHECK(own.magic == RB_STARTER_MAGIC && own.nonce == nonce && own.from < own.to && own.to < own.after);
}

// In a process of its own: what the helper does on the console, with Linux's calls.
static int stackSeen = -1;
extern "C" void fake_app() { stackSeen = static_cast<int>(reinterpret_cast<uintptr_t>(__builtin_frame_address(0)) % 16); }
void rb_app_returned() { _exit(stackSeen == 0 ? 42 : 43); }

static bool stop(pid_t child, user_regs_struct& registers) {
    int status = 0;
    return ptrace(PTRACE_ATTACH, child, nullptr, nullptr) == 0 && waitpid(child, &status, 0) == child && WIFSTOPPED(status) &&
           ptrace(PTRACE_GETREGS, child, nullptr, &registers) == 0;
}

TEST(a_starter_at_its_mark_is_known_and_becomes_the_app) {
    static rb_mark own;
    const pid_t child = fork();
    if (child == 0) {
        rb_wait_at_mark(&own, nonce, UINT64_MAX);
        _exit(1);
    }
    user_regs_struct registers{};
    rb_registers seen{};
    rb_mark copy{};
    const char* why = "never stopped";
    for (int i = 0; i < 100 && why; ++i) {
        std::this_thread::sleep_for(20ms);
        if (!stop(child, registers)) break;
        seen = {registers.rip, registers.rbx, registers.r12, registers.r13};
        const bool has = rb_registers_have_mark(&seen, nonce);
        for (size_t at = 0; has && at < sizeof copy; at += 8) {
            const long word = ptrace(PTRACE_PEEKDATA, child, seen.rbx + at, nullptr);
            std::memcpy(reinterpret_cast<char*>(&copy) + at, &word, 8);
        }
        why = rb_not_our_starter("PPSA97512", &seen, has ? &copy : nullptr, nonce);
        if (why) ptrace(PTRACE_DETACH, child, nullptr, nullptr);
    }
    CHECK(!why);
    CHECK(registers.rsp % 16 == 0 && seen.rbx == reinterpret_cast<uintptr_t>(&own));
    // As elfldr_prepare_exec: the way back on the stack, then the app's entry.
    registers.rsp -= 8;
    CHECK(ptrace(PTRACE_POKEDATA, child, registers.rsp, copy.after) == 0);
    registers.rip = reinterpret_cast<uintptr_t>(&fake_app);
    CHECK(ptrace(PTRACE_SETREGS, child, nullptr, &registers) == 0 && ptrace(PTRACE_DETACH, child, nullptr, nullptr) == 0);
    int status = 0;
    CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 42);
}

TEST(a_process_that_is_stopped_too_early_goes_on) {
    static rb_mark own;
    const pid_t child = fork();
    if (child == 0) {
        usleep(300'000);
        rb_wait_at_mark(&own, nonce, rb::ps5::processor_clock() + 100'000'000);
        _exit(7);
    }
    std::this_thread::sleep_for(50ms);
    user_regs_struct registers{};
    CHECK(stop(child, registers));
    const rb_registers seen{registers.rip, registers.rbx, registers.r12, registers.r13};
    CHECK(!rb_registers_have_mark(&seen, nonce) && rb_not_our_starter("PPSA97512", &seen, nullptr, nonce));
    CHECK(ptrace(PTRACE_DETACH, child, nullptr, nullptr) == 0);
    int status = 0;
    CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 7);
}

TEST_MAIN
