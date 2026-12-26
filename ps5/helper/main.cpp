// The console test helper on the PS5 (docs/ps5-install-test.md): a program without a picture that goes on running. It answers the test
// app, does the steps in steps.json, and opens the test app: when it is asked to, or in our installed starter (ps5/starter) when that one
// asks. Everything it writes is in /data/rommbridge-test.
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "../launcher/open_app.h"
#include "../shared.hpp"
#include "rb/helper_start.hpp"
#include "rb/probe_steps.hpp"
#include "rb/starter_desk.hpp"
#include "system_ps5.hpp"

extern "C" const char rb_roots[], rb_roots_end[];

namespace {

using std::chrono::milliseconds;
using namespace std::chrono_literals;
using namespace rb;

constexpr char version[] = RB_VERSION;
const std::string folder = ps5::folder;
const std::string rootsPath = folder + "/roots.pem", stopPath = folder + "/stop";
constexpr milliseconds step = 100ms;
constexpr auto longestEnd = 10s;  // a name lookup can't be cut short

milliseconds since_start() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration_cast<milliseconds>(std::chrono::steady_clock::now() - start);
}

bool wait(milliseconds time, const std::atomic<bool>& stop) {
    const auto end = std::chrono::steady_clock::now() + time;
    while (!stop) {
        const auto left = std::chrono::ceil<milliseconds>(end - std::chrono::steady_clock::now());
        if (left <= 0ms) return true;
        std::this_thread::sleep_for(std::min(left, step));
    }
    return false;
}

// 0 when the system gives none.
uint64_t random_number() {
    uint64_t number = 0;
    const std::string bytes = read_file("/dev/urandom", sizeof number).value_or("");
    if (bytes.size() == sizeof number) std::memcpy(&number, bytes.data(), sizeof number);
    return number;
}

// Each thread has a log of its own. They all write behind the same file's end, a line at a time.
struct Log : ProbeLog {
    explicit Log(const std::vector<std::string>& secrets) : ProbeLog(folder + "/log.txt", secrets, since_start, ps5::free_memory) {}
    // Without memory the line is missing, and the helper goes on.
    void say(const char* step, std::string_view result) noexcept {
        try {
            add({step, std::string(result)});
        } catch (const std::exception&) {
        }
    }
};

struct Helper {
    ps5::Ps5System system;
    std::string key, token;
    std::vector<std::string> secrets;
    StarterDesk desk{random_number};
    Seldom strangers{60s};
    std::atomic<bool> stop{false}, ended{false};
    std::thread watcher;  // runs watch_the_end
    bool rightsLost = false;

    // A failed one is said on the screen too.
    void open_test_app(Log& log) {
        const char* const why = open_app(ps5::testAppPath);
        log.say("open", why ? why : "the test app was opened");
        if (why) ps5::show(why);
        note_rights(log);
    }

    // The starter said that it is there. What it says of itself is only for the log: the launcher looks at the process.
    void open_in_starter(Log& log, const StarterRequest& request) {
        // Any program on the console can ask as often as it likes: nothing on the screen, and few lines.
        if (!is_free_starter(request.pid)) {
            if (strangers.due(std::chrono::steady_clock::now()))
                log.say("starter", "process " + std::to_string(request.pid) +
                                       " isn't a starter that waits, so it was left alone. More of these within a minute aren't written here");
            desk.done(false);
            note_rights(log);
            return;
        }
        log.say("starter", "version " + request.version + " asks for the test app, process " + std::to_string(request.pid) +
                               (request.modules.empty() ? "" : ", modules that it couldn't load: " + request.modules));
        const char* const why = put_app_into_starter(ps5::testAppPath, request.pid, request.nonce);
        log.say("starter", why ? why : "the test app is in the starter now");
        if (why) ps5::show(why);
        desk.done(!why);
        note_rights(log);
    }

    // A line when they are lost, and one when they are back.
    void note_rights(Log& log) {
        if ((open_app_rights_lost() != 0) == rightsLost) return;
        rightsLost = !rightsLost;
        log.say("open", rightsLost ? "couldn't put this program's own rights back, trying again" : "this program has its own rights again");
    }
    bool busy(Log& log) {
        const bool holds = open_app_busy() != 0;
        note_rights(log);
        return holds;
    }

    // The system would kill what the launcher still holds, so this has no time limit.
    void let_go(Log& log) {
        if (!busy(log)) return;
        log.say("end", "a process of the system isn't free yet, waiting for it");
        ps5::show("RomMBridge test: the helper ends as soon as a process of the system is free again");
        while (busy(log)) std::this_thread::sleep_for(step);
    }

    // steps.json. What it names is hidden in the log from run_steps on; the reason for refusing the file has no address in it.
    void do_steps(StreamServer& server) {
        try {
            Log log(secrets);
            const std::optional<std::string> json = read_file(folder + "/steps.json", (1 << 20) + 1);  // one more than it may have
            if (!json) {
                log.say("steps", "there is no steps.json");
                return;
            }
            std::string why;
            const std::optional<ProbePlan> plan = read_steps(*json, why);
            if (!plan) {
                log.say("steps", "nothing was done: " + why);
                system.notify("RomMBridge test: steps.json is wrong. " + why);
                return;
            }
            // The server keeps it, so it has nothing of this function.
            const auto http = [] { return curl_http(rootsPath); };
            const bool good = run_steps(*plan, {system, log, server, token, folder + "/packages", http, since_start, wait, stop});
            const char* const text = stop ? "stopped" : good ? "all worked" : "not all worked";
            log.say("steps", text);
            if (!stop) system.notify(std::string("RomMBridge test: the steps are over, ") + text);
        } catch (const std::exception&) {
            ps5::show("RomMBridge test: the steps have ended, probably without enough memory");
        }
    }

    // Ends the program when it doesn't end by itself.
    void watch_the_end() {
        const auto last = std::chrono::steady_clock::now() + longestEnd;
        while (!ended) {
            if (std::chrono::steady_clock::now() > last) {
                try {
                    Log(secrets).say("end", "something still waits for the network, ended without it");
                } catch (const std::exception&) {
                }
                _exit(1);
            }
            std::this_thread::sleep_for(step);
        }
    }

    // Until the stop file comes.
    void serve(Log& log, StreamServer& server) {
        std::thread steps([&] { do_steps(server); });
        while (!take_switch(stopPath)) {
            busy(log);
            if (const std::optional<StarterRequest> request = desk.wait(500ms)) open_in_starter(log, *request);
        }
        const bool late = desk.close().has_value();
        log.say("end", "the stop file came");
        if (late) log.say("starter", "one asked for the test app just before the end, so it didn't get it");
        stop = true;
        let_go(log);
        try {
            watcher = std::thread([this] { watch_the_end(); });
        } catch (const std::exception&) {
            log.say("end", "nobody watches how long it takes");  // it ends all the same, only maybe later
        }
        steps.join();
    }

    int run() {
        mkdir(folder.c_str(), 0777);
        key = own_key(ps5::keyPath);
        if (key.empty()) {
            system.notify("RomMBridge test: can't write in " + folder);
            return 1;
        }
        token = read_secret(folder + "/token.txt");
        secrets = {token, key};
        Log log(secrets);

        ServersStart start;
        {
            HelloServer hello(ps5::helloPort, key, version, since_start, [this](std::string_view query) { return desk.answer(query); });
            StreamServer stream(ps5::streamPort);
            start = start_servers(hello, stream, *curl_http(""), key);
            if (start.how == HelperStart::First) {
                // Before this only the first helper may take it: it may be meant for that one.
                take_switch(stopPath);
                log.say("start", std::string("helper ") + version + (token.empty() ? ", no token" : ", with a token"));
                const std::string_view roots(rb_roots, static_cast<size_t>(rb_roots_end - rb_roots));
                if (read_file(rootsPath, roots.size() + 1) != roots && !replace_file(rootsPath, roots, 0644))
                    log.say("start", "couldn't write the certificates: https won't work");
                if (access((folder + "/open").c_str(), F_OK) == 0) open_test_app(log);
                serve(log, stream);
            }
        }
        if (start.how == HelperStart::First) {
            ended = true;
            if (watcher.joinable()) watcher.join();
            log.say("end", "ended");
            return 0;
        }
        const HelperWords words = words_for(start, version, ps5::helloPort, ps5::streamPort);
        log.say("start", words.log);
        if (!words.notice.empty()) system.notify("RomMBridge test: " + words.notice);
        if (start.how == HelperStart::Blocked) return 1;
        open_test_app(log);
        let_go(log);
        return 0;
    }
};

}  // namespace

int main() {
    std::signal(SIGPIPE, SIG_IGN);  // a client that has gone must not end the helper
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // what the launcher prints goes to whoever sent the helper, at once
    since_start();
    static Helper helper;  // not on the stack: another thread may still use it after an exception
    try {
        return helper.run();
    } catch (const std::exception&) {
        ps5::show("RomMBridge test: the helper has ended, probably without enough memory");
    }
    while (open_app_busy()) std::this_thread::sleep_for(step);  // as in let_go
    _exit(1);  // other threads may still run
}
