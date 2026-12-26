// The console test helper's steps, with a stand-in installer and the fake RomM server.
#include "check.hpp"
#include "installer_sim.hpp"
#include "packages.hpp"
#include "probe_tools.hpp"
#include "rb/probe_steps.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>

using namespace std::chrono_literals;
using rb::InstallPhase;
using rb::InstallStatus;
using rb::PackageInfo;
using rb::PackageKind;
using rb::ProbeDo;
using rb::ProbeLog;
using rb::ProbePlan;
using rb::ProbeStep;
using std::chrono::milliseconds;

namespace {

const std::string one = "CUSA00000", contentId = aContentId;

std::string port_of(const char* name) {
    const char* port = std::getenv(name);
    if (!port) throw std::runtime_error("run the tests with tests/run.sh");
    return port;
}
std::string romm(const std::string& path) { return "http://127.0.0.1:" + port_of("RB_PORT_MAIN") + path; }
std::string requests(const std::string& path, const std::string& server = "main") {
    rb::Reply reply;
    if (rb::curl_http("")->send({"GET", romm("/_requests/" + server + path), "", ""}, reply) != rb::Net::Ok)
        throw std::runtime_error("no list of requests");
    return reply.body;
}
char pattern(uint64_t position) { return static_cast<char>(position * 7 % 251); }

constexpr uint64_t packageSize = 1'500'000;
std::string hex(const std::string& data) {
    std::string text;
    for (const unsigned char c : data) {
        text += "0123456789abcdef"[c >> 4];
        text += "0123456789abcdef"[c & 15];
    }
    return text;
}
// Where the fake server has a package that begins like this one. Each test takes another name, because the server counts by path.
std::string path_of(const Package& package, const std::string& name) {
    return "/package/" + std::to_string(packageSize) + "/" + hex(package.bytes()) + "/" + name + ".pkg";
}
std::string whole(const Package& package) {
    std::string data = package.bytes();
    for (uint64_t at = data.size(); at < packageSize; ++at) data += pattern(at);
    return data;
}
Package game() { return a_ps4("gd", {{"APP_VER", "01.00"}}); }
Package update(const std::string& version = "01.04") { return a_ps4("gp", {{"APP_VER", version}}); }

struct FakeInstaller : rb::Installer {
    struct Call {
        std::string what, about;  // about: a source or a title id
        PackageInfo package = {};
        uint64_t size = 0;
    };
    std::vector<Call> calls;  // without status
    int32_t code = 0;         // of every call
    InstallStatus found{InstallPhase::None};
    std::function<InstallStatus(const PackageInfo&)> next;  // in place of found
    std::vector<PackageInfo> asked;
    rb::Running open = rb::Running::No;

    int32_t note(Call call) {
        calls.push_back(std::move(call));
        return code;
    }
    int32_t install(const std::string& source, const PackageInfo& package, uint64_t size) override {
        return note({"install", source, package, size});
    }
    InstallStatus status(const PackageInfo& package) override {
        asked.push_back(package);
        return next ? next(package) : found;
    }
    int32_t pause(const PackageInfo& package) override { return note({"pause", "", package}); }
    int32_t resume(const PackageInfo& package) override { return note({"resume", "", package}); }
    int32_t cancel(const PackageInfo& package) override { return note({"cancel", "", package}); }
    rb::Running game_open(std::string& titleId) override {
        if (open == rb::Running::Yes) titleId = one;
        return open;
    }
    int32_t start(const std::string& titleId) override { return note({"start", titleId}); }
    int32_t uninstall(const PackageInfo& package) override { return note({"uninstall", package.titleId, package}); }
    void notify(const std::string& text) override { note({"notify", text}); }

    std::string names() const {
        std::string all;
        for (const Call& call : calls) all += (all.empty() ? "" : " ") + call.what;
        return all;
    }
};

// A console whose time only passes when something waits, or by perLook each time somebody looks at the clock.
struct Console {
    Folder folder;
    FakeInstaller installer;
    std::atomic<bool> stop = false;
    std::atomic<long long> time = 0, perLook = 0;
    std::vector<milliseconds> waits;
    std::function<void()> meanwhile;
    std::string tokenServer = romm("");
    std::function<std::unique_ptr<rb::Http>()> http = [] { return rb::curl_http(""); };
    rb::StreamServer server{0};
    ProbeLog log{folder.path + "/log.txt", {}, [this] { return look(); }, [] { return 512'000'000; }};

    Console() {
        if (!server.start()) throw std::runtime_error("cannot start");
    }
    milliseconds look() { return milliseconds(time += perLook); }
    std::string packages() const { return folder.path + "/packages"; }
    std::string text() const { return content(folder.path + "/log.txt"); }
    bool run(const std::vector<ProbeStep>& steps) {
        return rb::run_steps({steps, tokenServer}, {installer, log, server, token, packages(), http,
                                       [this] { return look(); },
                                       [this](milliseconds length, const std::atomic<bool>&) {
                                           waits.push_back(length);
                                           time += length.count();
                                           if (meanwhile) meanwhile();
                                           return !stop;
                                       },
                                       stop});
    }
};

ProbeStep note(const std::string& text) { return {.what = ProbeDo::Note, .text = text}; }
ProbeStep stream(const std::string& path, uint64_t size = packageSize) {
    return {.what = ProbeDo::Stream, .url = romm(path), .size = size};
}
ProbeStep save(const std::string& path, uint64_t size = packageSize, const std::string& file = "a.pkg") {
    return {.what = ProbeDo::Save, .url = romm(path), .size = size, .file = file};
}
ProbeStep install_saved(const std::string& file = "a.pkg") { return {.what = ProbeDo::InstallSaved, .file = file}; }
ProbeStep until(InstallPhase phase, int minutes = 1) { return {.what = ProbeDo::StatusUntil, .phase = phase, .minutes = minutes}; }
ProbeStep start(const std::string& titleId = one) { return {.what = ProbeDo::Start, .titleId = titleId}; }
ProbeStep uninstall(const std::string& titleId = one) { return {.what = ProbeDo::Uninstall, .titleId = titleId}; }

std::string why_not(const std::string& json) {
    std::string why;
    const bool good = rb::read_steps(json, why).has_value();
    CHECK(good == why.empty());
    return why;
}
// One step, with everything around it as it should be.
std::string why_step(const std::string& step) { return why_not(R"({"allowed": ["CUSA00000"], "steps": [)" + step + "]}"); }

}  // namespace

// steps.json

TEST(all_steps_are_read) {
    std::string why;
    const auto plan = rb::read_steps("\xEF\xBB\xBF" R"({"allowed": ["CUSA00000", "PPSA00000"], "steps": [
        {"do": "note", "text": "now"},
        {"do": "wait", "seconds": 60},
        {"do": "stream", "url": "https://romm.example.com/api/roms/1/content/a.pkg?file_ids=2", "size": 5368709120},
        {"do": "save", "url": "http://romm.example.com/api/roms/1/content/%C3%96rnek%20(1).pkg?file_ids=2", "size": 7},
        {"do": "install_saved", "file": "Örnek (1).pkg"},
        {"do": "status_until", "phase": "done", "minutes": 30},
        {"do": "status_until", "phase": "paused", "minutes": 1, "content_id": "EP0000-CUSA00000_00-ALPHA00000000000", "kind": "update"},
        {"do": "start", "title_id": "CUSA00000"},
        {"do": "uninstall", "title_id": "PPSA00000"},
        {"do": "running"}
    ]}
)", why);
    if (!plan) std::printf("  %s\n", why.c_str());
    CHECK(plan && why.empty());
    if (!plan) return;
    const std::vector<ProbeStep>& steps = plan->steps;
    CHECK(steps.size() == 10);
    CHECK(steps.at(0).what == ProbeDo::Note && steps.at(0).text == "now");
    CHECK(steps.at(1).what == ProbeDo::Wait && steps.at(1).seconds == 60);
    CHECK(steps.at(2).what == ProbeDo::Stream && steps.at(2).size == 5368709120);
    CHECK(steps.at(2).url == "https://romm.example.com/api/roms/1/content/a.pkg?file_ids=2");
    CHECK(steps.at(3).what == ProbeDo::Save && steps.at(3).size == 7 && steps.at(3).file == "Örnek (1).pkg");
    CHECK(steps.at(4).what == ProbeDo::InstallSaved && steps.at(4).file == "Örnek (1).pkg");
    CHECK(steps.at(5).what == ProbeDo::StatusUntil && steps.at(5).phase == InstallPhase::Done && steps.at(5).minutes == 30);
    CHECK(steps.at(5).contentId.empty());
    CHECK(steps.at(6).phase == InstallPhase::Paused && steps.at(6).contentId == contentId && steps.at(6).kind == PackageKind::Update);
    CHECK(steps.at(7).what == ProbeDo::Start && steps.at(7).titleId == "CUSA00000");
    CHECK(steps.at(8).what == ProbeDo::Uninstall && steps.at(8).titleId == "PPSA00000");
    CHECK(steps.at(9).what == ProbeDo::Running);
}

TEST(one_bad_step_refuses_the_file_and_is_named) {
    CHECK(why_not(R"({"allowed": [], "steps": [{"do": "running"}, {"do": "format"}]})") == "Step 2: there is no step \"format\"");
    CHECK(why_not(R"({"allowed": [], "steps": [{"do": "running"}, {"do": "running"}, {"do": "wait", "seconds": "60"}]})") ==
          "Step 3 (wait): \"seconds\" has to be a whole number from 1 to 86400");
    CHECK(why_step(R"({"do": "uninstall", "title_id": "CUSA00001"})") == "Step 1 (uninstall): CUSA00001 isn't in \"allowed\"");
    CHECK(why_step(R"({"do": "start", "title_id": "CUSA00001"})") == "Step 1 (start): CUSA00001 isn't in \"allowed\"");
    CHECK(why_step(R"({"do": "wait", "seconds": 1, "minutes": 1})") == "Step 1 (wait): there is no field \"minutes\"");
    CHECK(why_step(R"({"do": "wait"})") == "Step 1 (wait): \"seconds\" is missing");
    CHECK(why_step(R"({"text": "a"})") == "Step 1: \"do\" is missing or isn't a text");
    CHECK(why_step(R"({"do": 1})") == "Step 1: \"do\" is missing or isn't a text");
    CHECK(why_step(R"(["running"])") == "Step 1: it has to be {...}");
    CHECK(why_step("null") == "Step 1: it has to be {...}");
}

TEST(what_a_reason_never_shows) {
    // What stands in a wrong place could be the token or an address.
    const std::string secret = "rmm_aabbccddeeff", address = "romm.example.com";
    CHECK(why_step(R"({"do": ")" + secret + "\"}") == "Step 1: there is no such step");
    CHECK(why_step(R"({"do": ")" + address + "\"}") == "Step 1: there is no such step");
    CHECK(why_step(R"({"do": "running", ")" + secret + "\": 1}") == "Step 1 (running): there is a field that it doesn't have");
    CHECK(!has(why_step(R"({"do": "stream", "size": 1, "url": "ftp://)" + address + "/a.pkg\"}"), "example"));
    CHECK(!has(why_step(R"({"do": "start", "title_id": ")" + address + "\"}"), "example"));
    CHECK(!has(why_not("{\"allowed\": [" + secret), "aabb"));
}

TEST(numbers_have_bounds) {
    const std::vector<std::pair<std::string, std::vector<std::string>>> steps = {
        {R"({"do": "wait", "seconds": #})", {"0", "-1", "86401", "1.0", "1e3", "true", "null", "9223372036854775807", "99999999999999999999", "[1]"}},
        {R"({"do": "stream", "url": "http://a/b", "size": #})", {"0", "-1", "1099511627777", "\"1\"", "18446744073709551616"}},
        {R"({"do": "save", "url": "http://a/b.pkg", "size": #})", {"0", "1099511627777"}},
        {R"({"do": "status_until", "phase": "done", "content_id": "EP0000-CUSA00000_00-ALPHA00000000000", "minutes": #})", {"0", "1441"}}};
    const std::vector<std::string> most = {"86400", "1099511627776", "1099511627776", "1440"};
    for (size_t i = 0; i < steps.size(); ++i) {
        const auto with = [&](const std::string& value) { return std::string(steps[i].first).replace(steps[i].first.find('#'), 1, value); };
        for (const std::string& value : steps[i].second) {
            const std::string why = why_step(with(value));
            if (!has(why, "from 1 to")) std::printf("  %s: %s\n", value.c_str(), why.c_str());
            CHECK(has(why, "has to be a whole number from 1 to " + most[i]));
        }
        CHECK(why_step(with("1")).empty() && why_step(with(most[i])).empty());
    }
}

TEST(other_values_that_are_refused) {
    const std::string id = R"("content_id": "EP0000-CUSA00000_00-ALPHA00000000000")";
    for (const std::string& step : std::vector<std::string>{
             R"({"do": "note", "text": ""})", R"({"do": "note", "text": 5})", R"({"do": "note", "text": ")" + std::string(501, 'a') + "\"}",
             R"({"do": "stream", "size": 1, "url": "romm/a.pkg"})", R"({"do": "stream", "size": 1, "url": "ftp://a/b.pkg"})",
             R"({"do": "stream", "size": 1, "url": "http://a/b c.pkg"})", R"({"do": "stream", "size": 1, "url": "http://me:pass@a/b.pkg"})",
             R"({"do": "save", "size": 1, "url": "http://a/"})", R"({"do": "save", "size": 1, "url": "http://a.pkg"})",
             R"({"do": "save", "size": 1, "url": "http://a/b.iso?c.pkg"})", R"({"do": "save", "size": 1, "url": "http://a/..%2Fb.pkg"})",
             R"({"do": "save", "size": 1, "url": "http://a/b%00.pkg"})", R"({"do": "save", "size": 1, "url": "http://a/.pkg"})",
             R"({"do": "install_saved", "file": "../a.pkg"})", R"({"do": "install_saved", "file": "/data/a.pkg"})",
             R"({"do": "install_saved", "file": "a.part"})", R"({"do": "install_saved", "file": 1})",
             R"({"do": "status_until", "phase": "finished", "minutes": 1, )" + id + "}",
             R"({"do": "status_until", "phase": 3, "minutes": 1, )" + id + "}",
             R"({"do": "status_until", "phase": "done", "minutes": 1, "content_id": "CUSA00000"})",
             R"({"do": "status_until", "phase": "done", "minutes": 1, "content_id": "EP0000_CUSA00000_00-ALPHA00000000000"})",
             R"({"do": "status_until", "phase": "done", "minutes": 1, "kind": "other", )" + id + "}",
             R"({"do": "start", "title_id": "cusa00000"})", R"({"do": "start", "title_id": ["CUSA00000"]})"}) {
        const std::string why = why_step(step);
        if (!why.starts_with("Step 1 (")) std::printf("  %s: %s\n", step.c_str(), why.c_str());
        CHECK(why.starts_with("Step 1 ("));
    }
}

TEST(files_that_are_refused) {
    CHECK(has(why_not(""), "isn't valid JSON"));
    CHECK(has(why_not("{\"allowed\": []"), "isn't valid JSON"));
    CHECK(has(why_not(R"({"allowed": [], "steps": [{"do": "running"}]} more)"), "isn't valid JSON"));
    CHECK(has(why_not(std::string(5000, '[')), "isn't valid JSON"));
    CHECK(why_not("[]") == "steps.json has to be {\"allowed\": [...], \"steps\": [...]}");
    CHECK(why_not(R"({"steps": [{"do": "running"}]})") == "\"allowed\" is missing or isn't a list of title ids");
    CHECK(why_not(R"({"allowed": "CUSA00000", "steps": []})") == "\"allowed\" is missing or isn't a list of title ids");
    CHECK(why_not(R"({"allowed": ["CUSA0000"], "steps": []})") == "\"allowed\" is missing or isn't a list of title ids");
    CHECK(why_not(R"({"allowed": []})") == "\"steps\" is missing or isn't a list");
    CHECK(why_not(R"({"allowed": [], "steps": {}})") == "\"steps\" is missing or isn't a list");
    CHECK(why_not(R"({"allowed": [], "steps": []})") == "There are no steps");
    CHECK(why_not(R"({"allowed": [], "steps": [{"do": "running"}], "alowed": []})") == "There is a field beside \"allowed\", \"token_server\" and \"steps\"");
    CHECK(why_not(R"({"allowed": [], "steps": [)" + std::string(2 << 20, ' ') + R"({"do": "running"}]})") == "steps.json is too large");
}

TEST(steps_that_need_another_one) {
    const std::string wait = R"({"do": "status_until", "phase": "done", "minutes": 1})";
    CHECK(why_step(wait) == "Step 1 (status_until): no step before it installs a package, so it needs a \"content_id\"");
    CHECK(why_step(R"({"do": "install_saved", "file": "a.pkg"}, )" + wait).empty());
    CHECK(why_step(R"({"do": "install_saved", "file": "a.pkg"}, {"do": "status_until", "phase": "done", "minutes": 1, "kind": "update"})") ==
          "Step 2 (status_until): \"kind\" needs a \"content_id\"");
    CHECK(why_step(R"({"do": "save", "url": "http://a/1/b.pkg", "size": 1}, {"do": "save", "url": "http://a/2/b.pkg", "size": 1})") ==
          "Step 2 (save): step 1 saves another file with this name");
    CHECK(why_step(R"({"do": "save", "url": "http://a/1/b.pkg", "size": 1}, {"do": "save", "url": "http://a/1/b.pkg", "size": 1})").empty());
}

TEST(the_token_server) {
    const auto read = [](const std::string& field) {
        std::string why;
        const auto plan = rb::read_steps(R"({"allowed": [], )" + field + R"("steps": [{"do": "running"}]})", why);
        CHECK(plan.has_value() == why.empty());
        return plan ? "is " + plan->tokenServer : why;
    };
    CHECK(read("") == "is ");
    CHECK(read(R"("token_server": "https://romm.example.com", )") == "is https://romm.example.com:443");
    CHECK(read(R"("token_server": "HTTP://Romm.Example.com", )") == "is http://romm.example.com:80");
    CHECK(read(R"("token_server": "http://[fd00::12]:8080", )") == "is http://[fd00::12]:8080");
    for (const char* const bad : {"null", "1", "\"\"", "[\"https://romm.example.com\"]", "\"romm.example.com\"", "\"ftp://romm.example.com\"",
                                  "\"https://\"", "\"https://romm.example.com/\"", "\"https://romm.example.com/api\"", "\"https://romm.example.com?a\"",
                                  "\"https://romm.example.com#a\"", "\"https://me@romm.example.com\"", "\"https://romm.example.com:0\"",
                                  "\"https://romm.example.com:99999\"", "\" https://romm.example.com\"", "\"https://romm.example.com\\\\a\""})
        CHECK(read(R"("token_server": )" + std::string(bad) + ", ") ==
              "\"token_server\" has to be like \"https://romm.server:8080\", with nothing behind it and without a user");
}

// The steps

TEST(notes_waits_and_open_games) {
    Console console;
    CHECK(console.run({note("Press X, " + token), {.what = ProbeDo::Wait, .seconds = 90}, {.what = ProbeDo::Running}}));
    CHECK(console.installer.names() == "notify" && console.installer.calls.at(0).about == "Press X, [hidden]");
    CHECK(console.time == 90'000);
    console.installer.open = rb::Running::Yes;
    CHECK(console.run({{.what = ProbeDo::Running}}));
    console.installer.open = rb::Running::Unknown;
    console.run({{.what = ProbeDo::Running}});
    const auto log = lines(console.text());
    CHECK(log.size() == 5);
    CHECK(has(log.at(0), "1 note | ok: Press X, [hidden] |"));
    CHECK(has(log.at(1), "   90.000 | 2 wait | ok: waited 90 s |"));
    CHECK(has(log.at(2), "3 running | ok: no game is open"));
    CHECK(has(log.at(3), "1 running | ok: CUSA00000 is open"));
    CHECK(has(log.at(4), "1 running | ok: the console doesn't say"));
}

TEST(a_streamed_package_reaches_the_installer_whole) {
    Console console;
    const std::string path = path_of(game(), "whole");
    CHECK(console.run({stream(path)}));
    CHECK(console.installer.names() == "install");
    const auto call = console.installer.calls.at(0);
    CHECK(call.package.titleId == one && call.package.contentId == contentId && call.size == packageSize);
    CHECK(console.installer.asked.size() == 1);
    // The offer is there after the steps.
    const std::string start = "http://127.0.0.1:" + std::to_string(console.server.port()) + "/";
    CHECK(call.about.starts_with(start) && call.about.ends_with(".pkg"));
    const std::string name = call.about.substr(start.size(), call.about.size() - start.size() - 4);
    CHECK(sim::install(console.server.port(), name, contentId, packageSize) == whole(game()));
    // Every request had the token in its header, and it is nowhere else.
    const std::string asked = requests(path);
    CHECK(count(asked, "GET /") > 3 && count(asked, "GET /") == count(asked, "authorization: Bearer " + token + "\n"));
    CHECK(count(asked, "GET /") == count(asked, "\nrange: bytes="));
    // All but the first say which version of the file they want.
    CHECK(count(asked, "GET /") == count(asked, "\nif-range: \"1500000-whole.pkg\"") + 1);
    CHECK(!has(call.about, "rmm_") && !has(console.text(), "rmm_") && !has(console.text(), "127.0.0.1"));
    CHECK(has(console.text(), "1 stream | ok: installing " + contentId + ", game 01.00, Alpha, with token |"));
}

std::string source_of(const Package& package, const std::string& name) {
    Console console;
    console.run({stream(path_of(package, name))});
    const std::string source = console.installer.calls.at(0).about;
    return source.substr(source.rfind('/'));
}
TEST(the_name_offered_comes_from_the_package) {
    const std::string first = source_of(game(), "name1");
    CHECK(source_of(game(), "name2") == first);
    // An update has the content id of its game.
    CHECK(source_of(update(), "name3") != first);
    CHECK(source_of(update(), "name3") != source_of(update("01.05"), "name4"));
    CHECK(source_of(a_ps4("gp", {{"APP_VER", "1/../\xC3\x96 "}}), "name5").ends_with(".pkg"));
}

TEST(a_task_from_before_a_restart_goes_on) {
    for (const InstallPhase phase : {InstallPhase::Working, InstallPhase::Paused}) {
        Console console;
        console.installer.found = {phase, 5, 10};
        console.installer.next = [&](const PackageInfo&) {
            // The installer may ask for bytes as soon as it goes on.
            if (console.installer.asked.size() == 1) CHECK(source_of(game(), "again") == "/" + std::string("EP0000-CUSA00000-00-ALPHA00000000000-game-01-00-1500000.pkg"));
            CHECK(console.server.state("EP0000-CUSA00000-00-ALPHA00000000000-game-01-00-1500000"));
            return console.installer.found;
        };
        CHECK(console.run({stream(path_of(game(), "again"))}));
        CHECK(console.installer.names() == "resume");
        CHECK(has(console.text(), "ok: goes on"));
    }
    for (const InstallPhase phase : {InstallPhase::Done, InstallPhase::Failed}) {
        Console console;
        console.installer.found = {phase};
        CHECK(console.run({stream(path_of(game(), "anew"))}));
        CHECK(console.installer.names() == "install");
    }
}

TEST(what_a_failed_install_stops) {
    Console console;
    console.installer.code = static_cast<int32_t>(0x80990004);
    CHECK(!console.run({stream(path_of(game(), "code")), until(InstallPhase::Done), start(), note("goes on"), uninstall()}));
    CHECK(console.installer.names() == "install notify uninstall");
    const auto log = lines(console.text());
    CHECK(log.size() == 5);
    CHECK(has(log.at(0), "failed: ") && has(log.at(0), "code 0x80990004"));
    CHECK(has(log.at(1), "2 status_until | skipped: "));
    CHECK(has(log.at(2), "3 start | skipped: "));
}

TEST(packages_that_cannot_be_read) {
    Console console;
    // The first one is no package, the second isn't there, the third has another size.
    CHECK(!console.run({stream("/file/1000/no.pkg", 1000), until(InstallPhase::Done), start(), stream("/status/404/file/1000/gone.pkg", 1000),
                        stream(path_of(game(), "size"), packageSize + 1), start("CUSA00001")}));
    CHECK(console.installer.calls.empty());
    const auto log = lines(console.text());
    CHECK(log.size() == 6);
    CHECK(has(log.at(0), "failed: This isn't a package the console can install"));
    CHECK(has(log.at(1), "skipped: ") && has(log.at(2), "skipped: "));
    CHECK(has(log.at(3), "failed: Couldn't read the package: the server doesn't have the file"));
    CHECK(has(log.at(4), "failed: Couldn't read the package: "));
    CHECK(has(log.at(5), "skipped: "));
}

TEST(a_server_that_is_away_is_asked_again_for_the_header) {
    Console console;
    // Every connection breaks after 100 bytes.
    CHECK(console.run({stream("/drop/100" + path_of(game(), "header"))}));
    CHECK(!console.waits.empty() && console.waits.front() == 1s);
    Console away;
    CHECK(!away.run({stream("/busy" + path_of(game(), "busy"))}));
    CHECK(away.time >= 120'000 && away.time < 180'000);
    CHECK(has(away.text(), "failed: Couldn't read the package: the server is busy"));
}

TEST(the_token_never_goes_to_another_server) {
    Console console;
    const std::string path = path_of(game(), "moved");
    CHECK(!console.run({stream("/away" + path), save("/away" + path)}));
    CHECK(requests(path, "away").empty());
    CHECK(count(console.text(), "the server sends elsewhere") == 2 && !has(console.text(), "rmm_"));
}

TEST(another_server_gets_no_token) {
    const std::string elsewhere = "http://127.0.0.1:" + port_of("RB_PORT_AWAY");
    const std::string streamed = path_of(game(), "stranger"), saved = path_of(game(), "stranger-saved");
    Console console;
    CHECK(console.run({{.what = ProbeDo::Stream, .url = elsewhere + streamed, .size = packageSize},
                       {.what = ProbeDo::Save, .url = elsewhere + saved, .size = packageSize, .file = "a.pkg"}}));
    const std::string source = console.installer.calls.at(0).about;
    const size_t slash = source.rfind('/') + 1;
    sim::install(console.server.port(), source.substr(slash, source.size() - slash - 4), contentId, packageSize);
    for (const std::string& path : {streamed, saved}) {
        const std::string asked = requests(path, "away");
        CHECK(has(asked, "GET /") && !has(asked, "authorization") && !has(asked, "rmm_"));
    }
    CHECK(count(console.text(), ", without token |") == 2 && !has(console.text(), ", with token"));
}

TEST(only_the_very_same_origin_gets_the_token) {
    // The same server for the network, but not the one that was named.
    const std::string port = port_of("RB_PORT_MAIN");
    const auto sent = [&](const std::string& tokenServer, const std::string& origin, const std::string& name) {
        Console console;
        console.tokenServer = tokenServer;
        const std::string path = path_of(game(), name);
        CHECK(console.run({{.what = ProbeDo::Save, .url = origin + path, .size = packageSize, .file = "a.pkg"}}));
        const std::string asked = requests(path);
        CHECK(has(asked, "GET /"));
        const bool with = has(asked, "authorization: Bearer " + token);
        CHECK(with == has(asked, "authorization") && has(console.text(), with ? ", with token |" : ", without token |"));
        return with;
    };
    CHECK(sent("http://127.0.0.1:" + port, "http://127.0.0.1:" + port, "origin1"));
    CHECK(sent("http://localhost:" + port, "HTTP://LocalHost:" + port, "origin2"));
    CHECK(!sent("http://localhost:" + port, "http://127.0.0.1:" + port, "origin3"));
    CHECK(!sent("https://127.0.0.1:" + port, "http://127.0.0.1:" + port, "origin4"));
    CHECK(!sent("http://127.0.0.1:80", "http://127.0.0.1:" + port, "origin5"));
    CHECK(!sent("", "http://127.0.0.1:" + port, "origin6"));
}

// Notes what it is asked for, and has nothing.
struct NotingHttp : rb::Http {
    std::vector<std::string>& bearers;
    explicit NotingHttp(std::vector<std::string>& bearers) : bearers(bearers) {}
    rb::Net send(const rb::Request&, rb::Reply&) override { return rb::Net::Offline; }
    rb::FetchEnd fetch(const rb::Fetch& request, const rb::Sink&) override {
        bearers.push_back(request.bearer);
        return rb::FetchEnd::Missing;
    }
};

TEST(look_alikes_get_no_token) {
    const auto sent = [](const std::string& origin) {
        std::vector<std::string> bearers;
        Console console;
        console.tokenServer = "https://romm.example.com:443";
        console.http = [&] { return std::make_unique<NotingHttp>(bearers); };
        const std::string url = origin + "/a.pkg";
        CHECK(!console.run({{.what = ProbeDo::Stream, .url = url, .size = 1000}, {.what = ProbeDo::Save, .url = url, .size = 1000, .file = "a.pkg"}}));
        CHECK(bearers.size() == 2 && bearers.at(0) == bearers.at(1) && (bearers.at(0).empty() || bearers.at(0) == token));
        const bool with = !bearers.at(0).empty();
        CHECK(count(console.text(), with ? ", with token |" : ", without token |") == 2);
        CHECK(!has(console.text(), "romm.example"));
        return with;
    };
    for (const char* const same : {"https://romm.example.com", "https://romm.example.com:443", "HTTPS://ROMM.example.COM"}) CHECK(sent(same));
    for (const char* const other : {"https://romm.example.evil.test", "https://romm.example.com.evil.test", "https://evil.romm.example.com",
                                    "https://romm.example.co", "https://romm.example.com:4433", "https://romm.example.com:44",
                                    "http://romm.example.com", "http://romm.example.com:443", "https://romm-example.com", "https://romm.example.com."})
        CHECK(!sent(other));
}

TEST(the_token_servers_name_is_hidden) {
    Console console;
    console.tokenServer = "https://romm.example.com:443";
    CHECK(console.run({note("romm.example.com")}));
    CHECK(has(console.text(), "ok: [hidden] |"));
}

TEST(the_file_changes_after_its_header_was_read) {
    Console console;
    CHECK(!console.run({stream("/changing" + path_of(game(), "changes"))}));
    CHECK(console.installer.calls.empty());
    CHECK(has(console.text(), "the file isn't the same any more"));
}

TEST(status_until_a_phase) {
    Console console;
    console.installer.next = [&](const PackageInfo&) -> InstallStatus {
        const long long seconds = console.time / 1000;
        if (console.installer.calls.empty()) return {InstallPhase::None};
        return {seconds < 25 ? InstallPhase::Working : InstallPhase::Done, static_cast<uint64_t>(seconds) * 1'000'000, 25'000'000};
    };
    CHECK(console.run({stream(path_of(game(), "until")), until(InstallPhase::Done), start()}));
    const auto log = lines(console.text());
    CHECK(log.size() == 5);
    CHECK(has(log.at(1), "   10.000 | 2 status_until | working of 25000000") && has(log.at(1), "| 10000000 bytes | 1.0 MB/s |"));
    CHECK(has(log.at(2), "   20.000 | 2 status_until | working"));
    CHECK(has(log.at(3), "   25.000 | 2 status_until | ok: done") && has(log.at(3), "| 25000000 bytes | 1.0 MB/s |"));
    CHECK(has(log.at(4), "3 start | ok: "));
    CHECK(console.installer.names() == "install start");
}

TEST(status_until_ends) {
    const auto after = [](InstallStatus found, InstallPhase wanted) {
        Console console;
        console.installer.next = [&, found](const PackageInfo&) { return console.installer.calls.empty() ? InstallStatus{InstallPhase::None} : found; };
        const bool good = console.run({stream(path_of(game(), "ends")), until(wanted, 2), start()});
        CHECK(good == (found.phase == wanted));
        return std::pair(console.time / 1000, console.installer.names());
    };
    const std::string started = "install start", not_started = "install";
    CHECK(after({InstallPhase::Working}, InstallPhase::Done) == std::pair(120LL, not_started));  // too slow
    CHECK(after({InstallPhase::Failed, 0, 0, 7}, InstallPhase::Done) == std::pair(0LL, not_started));  // won't come any more
    CHECK(after({InstallPhase::Done}, InstallPhase::Paused) == std::pair(0LL, started));
    CHECK(after({InstallPhase::Done}, InstallPhase::None) == std::pair(120LL, started));  // it may be being deleted
    CHECK(after({InstallPhase::Working}, InstallPhase::Working).first == 0);
}

// The phase that each step finds, by how many calls the installer has had: a list of (calls, phase), the last that fits counts.
std::function<InstallStatus(const PackageInfo&)> phases_by_calls(Console& console, std::vector<std::pair<size_t, InstallPhase>> phases) {
    return [&console, phases](const PackageInfo&) {
        InstallStatus status{InstallPhase::None};
        for (const auto& [calls, phase] : phases)
            if (console.installer.calls.size() >= calls) status.phase = phase;
        return status;
    };
}

TEST(a_removed_update_does_not_stop_a_later_game) {
    Console console;
    console.installer.next = phases_by_calls(console, {{1, InstallPhase::Failed}, {2, InstallPhase::None}, {3, InstallPhase::Done}});
    CHECK(!console.run({stream(path_of(update(), "forget1")), until(InstallPhase::Done), uninstall(), stream(path_of(game(), "forget2")),
                        until(InstallPhase::Done), start()}));
    CHECK(console.installer.names() == "install uninstall install start");
    CHECK(has(console.text(), "6 start | ok: started CUSA00000 |"));
}

TEST(what_an_uninstall_forgets) {
    const PackageKind kinds[] = {PackageKind::Game, PackageKind::Update};
    for (const PackageKind removed : kinds) {
        Console console;
        std::vector<ProbeStep> steps;
        if (removed == PackageKind::Game) steps.push_back(stream(path_of(game(), "forget3")));
        steps.push_back(stream(path_of(update(), "forget4")));
        steps.push_back(uninstall());
        steps.push_back(until(InstallPhase::Done));  // the last one is gone
        steps.push_back(uninstall());                // nothing that was read is left
        CHECK(!console.run(steps));
        CHECK(has(console.text(), "status_until | skipped: ") && console.time == 0);
        CHECK(console.installer.calls.back().package.contentId.empty());
    }
    // Not when it failed, and nothing of another title.
    Console console;
    console.installer.found = {InstallPhase::Done};
    CHECK(console.run({stream(path_of(game(), "forget5")), uninstall("CUSA00001"), until(InstallPhase::Done)}));
    console.installer.code = 5;
    const size_t asked = console.installer.asked.size();
    console.installer.found = {InstallPhase::Working};  // so that the error code doesn't make the install fail
    CHECK(!console.run({stream(path_of(game(), "forget5")), uninstall(), until(InstallPhase::Working)}));
    CHECK(console.installer.asked.size() == asked + 2);
}

TEST(only_the_game_itself_stops_start) {
    // A failed update is said, and one that wasn't done in time too.
    for (const InstallPhase phase : {InstallPhase::Failed, InstallPhase::Working}) {
        Console console;
        console.installer.next = phases_by_calls(console, {{1, InstallPhase::Done}, {2, phase}});
        CHECK(!console.run({stream(path_of(game(), "itself1")), until(InstallPhase::Done), stream(path_of(update(), "itself2")),
                            until(InstallPhase::Done), start()}));
        CHECK(console.installer.names() == "install install start");
        CHECK(has(console.text(), "5 start | ok: started CUSA00000, but its update 01.04 wasn't installed |"));
    }
    // The game was there before this run.
    Console before;
    before.installer.next = phases_by_calls(before, {{1, InstallPhase::Failed}});
    CHECK(!before.run({stream(path_of(update(), "itself3")), until(InstallPhase::Done), start()}));
    CHECK(before.installer.names() == "install start");
    // The game failed, and the update after it didn't.
    Console console;
    console.installer.next = phases_by_calls(console, {{1, InstallPhase::Failed}, {2, InstallPhase::Done}});
    CHECK(!console.run({stream(path_of(game(), "itself4")), until(InstallPhase::Done), stream(path_of(update(), "itself5")),
                        until(InstallPhase::Done), start()}));
    CHECK(console.installer.names() == "install install");
    CHECK(has(console.text(), "5 start | skipped: "));
}

ProbeStep until_named(InstallPhase phase, int minutes = 1) {
    ProbeStep step = until(phase, minutes);
    step.contentId = contentId;
    return step;
}
TEST(status_until_of_a_package_whose_address_could_not_be_read) {
    const ProbeStep gone = stream("/status/404/file/1000/gone.pkg", 1000);
    Console console;
    CHECK(!console.run({gone, until_named(InstallPhase::Done), start(), until_named(InstallPhase::None), start()}));
    CHECK(console.time == 0 && console.installer.calls.empty());
    CHECK(has(console.text(), "2 status_until | skipped: ") && has(console.text(), "3 start | skipped: "));
    CHECK(has(console.text(), "4 status_until | ok: none"));
    // The console knows it from before.
    Console known;
    known.installer.found = {InstallPhase::Working};
    CHECK(!known.run({gone, until_named(InstallPhase::Done)}));
    CHECK(known.time == 60'000);
    // Nothing is unread: it may take a while until the console knows the task.
    Console restarted;
    CHECK(!restarted.run({until_named(InstallPhase::Done)}));
    CHECK(restarted.time == 60'000);
    // This one was read in this run.
    Console read;
    CHECK(!read.run({stream(path_of(game(), "known")), gone, until_named(InstallPhase::Done)}));
    CHECK(read.time == 60'000);
}

TEST(nothing_begins_after_a_stop) {
    // It comes while a step runs that doesn't notice it. That one says what it did.
    Console console;
    console.installer.next = [&](const PackageInfo&) -> InstallStatus {
        console.stop = !console.installer.calls.empty();
        return {console.installer.calls.empty() ? InstallPhase::None : InstallPhase::Done, 7, 7, 3};
    };
    CHECK(!console.run({stream(path_of(game(), "stop1")), until(InstallPhase::Done), uninstall(), start()}));
    CHECK(console.installer.names() == "install");
    const auto log = lines(console.text());
    CHECK(log.size() == 3);
    CHECK(has(log.at(1), "2 status_until | ok: done of 7, code 0x00000003 | 7 bytes"));
    CHECK(has(log.at(2), "3 uninstall | not begun, because the program ends |"));
    // Before the first one.
    Console never;
    never.stop = true;
    CHECK(!never.run({uninstall(), note("a")}));
    CHECK(never.installer.calls.empty() && lines(never.text()).size() == 1);
    // While the package's header is read.
    Console reading;
    const auto real = reading.http;
    struct Stopping : rb::Http {
        std::unique_ptr<rb::Http> http;
        std::atomic<bool>& stop;
        Stopping(std::unique_ptr<rb::Http> http, std::atomic<bool>& stop) : http(std::move(http)), stop(stop) {}
        rb::Net send(const rb::Request&, rb::Reply&) override { return rb::Net::Offline; }
        rb::FetchEnd fetch(const rb::Fetch& request, const rb::Sink& sink) override {
            const bool last = request.offset > 0x100;  // after the header and the table
            const rb::FetchEnd end = http->fetch(request, sink);
            if (last) stop = true;
            return end;
        }
    };
    reading.http = [&] { return std::make_unique<Stopping>(real(), reading.stop); };
    CHECK(!reading.run({stream(path_of(game(), "stop2"))}));
    CHECK(reading.installer.calls.empty() && has(reading.text(), "1 stream | stopped: the package was read, but not installed,"));
}

TEST(a_wait_that_is_cut_short) {
    Console console;
    console.meanwhile = [&] { console.stop = true; };
    CHECK(!console.run({{.what = ProbeDo::Wait, .seconds = 90}}));
    CHECK(has(console.text(), "1 wait | stopped: ") && !has(console.text(), "ok"));
    Console status;
    status.meanwhile = [&] { status.stop = true; };
    status.installer.found = {InstallPhase::Working, 5, 9};
    CHECK(!status.run({until_named(InstallPhase::Done)}));
    CHECK(has(status.text(), "1 status_until | stopped: working of 9, and not done | 5 bytes |"));
}

TEST(status_until_can_wait_again) {
    Console console;
    console.installer.next = [&](const PackageInfo&) -> InstallStatus {
        if (console.installer.calls.empty()) return {InstallPhase::None};
        return {console.time < 90'000 ? InstallPhase::Working : InstallPhase::Done};
    };
    CHECK(!console.run({stream(path_of(game(), "longer")), until(InstallPhase::Done), start(), until(InstallPhase::Done), start()}));
    CHECK(console.time == 90'000 && console.installer.names() == "install start");
    CHECK(has(console.text(), "2 status_until | failed: working, and not done") && has(console.text(), "3 start | skipped: "));
}

TEST(status_until_of_a_package_from_before_a_restart) {
    Console console;
    console.installer.found = {InstallPhase::Failed};
    ProbeStep step = until(InstallPhase::Done);
    step.contentId = contentId;
    step.kind = PackageKind::Update;
    CHECK(!console.run({step, start(), until_named(InstallPhase::Done), start()}));
    const PackageInfo asked = console.installer.asked.at(0);
    CHECK(asked.contentId == contentId && asked.titleId == one && asked.kind == PackageKind::Update && asked.console == rb::PackageFor::Ps4);
    // Its update doesn't stop a game, but the game does.
    CHECK(console.installer.names() == "start" && has(console.text(), "2 start | ok: started CUSA00000, but its update wasn't installed |"));
    CHECK(has(console.text(), "4 start | skipped: "));
    // One that this run has read is given as it was read.
    Console again;
    again.installer.found = {InstallPhase::Done};
    CHECK(again.run({stream(path_of(update(), "read")), step}));
    CHECK(again.installer.asked.at(1).version == "01.04");
}

TEST(uninstall_passes_the_package_that_was_read) {
    Console console;
    CHECK(console.run({uninstall(), uninstall("PPSA00000"), stream(path_of(update(), "remove1")), uninstall(),
                       stream(path_of(game(), "remove2")), stream(path_of(update(), "remove3")), uninstall()}));
    std::vector<PackageInfo> removed;
    for (const auto& call : console.installer.calls)
        if (call.what == "uninstall") removed.push_back(call.package);
    CHECK(removed.size() == 4);
    CHECK(removed.at(0).titleId == one && removed.at(0).kind == PackageKind::Game && removed.at(0).contentId.empty());
    CHECK(removed.at(1).console == rb::PackageFor::Ps5);
    CHECK(removed.at(2).kind == PackageKind::Update && removed.at(2).version == "01.04");
    CHECK(removed.at(3).kind == PackageKind::Game && removed.at(3).contentId == contentId);
}

TEST(a_saved_package_is_installed_from_its_path) {
    Console console;
    const std::string path = path_of(game(), "saved");
    CHECK(console.run({save(path), install_saved()}));
    const std::string file = console.packages() + "/a.pkg";
    CHECK(content(file) == whole(game()));
    CHECK(console.installer.names() == "install");
    const auto call = console.installer.calls.at(0);
    CHECK(call.about == file && call.size == packageSize && call.package.title == "Alpha");
    // Nothing else is left in the folder.
    CHECK(std::distance(std::filesystem::directory_iterator(console.packages()), {}) == 1);
    CHECK(has(console.text(), "1 save | ok: saved, with token | 1500000 bytes |"));
    CHECK(has(requests(path), "authorization: Bearer " + token));
    // Not again.
    CHECK(console.run({save(path)}) && has(console.text(), "ok: it was there already, so nothing was asked |"));
    CHECK(count(requests(path), "GET /") == 1);
}

TEST(what_a_failed_save_stops) {
    Console console;
    CHECK(!console.run({save("/status/404/file/1000/a.pkg", 1000), install_saved(), until(InstallPhase::Done), install_saved("b.pkg")}));
    CHECK(console.installer.calls.empty());
    const auto log = lines(console.text());
    CHECK(has(log.at(0), "1 save | failed: the server doesn't have the file"));
    CHECK(has(log.at(1), "2 install_saved | skipped: ") && has(log.at(2), "3 status_until | skipped: "));
    CHECK(has(log.at(3), "4 install_saved | failed: "));
    CHECK(!exists(console.packages() + "/a.pkg"));
}

// Ends the program while the network is away for the first time, and says how much is in the .part file.
uint64_t interrupted(Console& console, const ProbeStep& step) {
    console.meanwhile = [&] { console.stop = true; };
    CHECK(!console.run({step, note("never")}));
    CHECK(console.installer.calls.empty());
    CHECK(has(console.text(), " 2 note | not begun, because the program ends | "));
    CHECK(has(console.text(), " 1 save | stopped: the server doesn't answer, with token | "));
    console.meanwhile = nullptr;
    console.stop = false;
    return std::filesystem::file_size(console.packages() + "/a.pkg.part");
}

TEST(a_download_goes_on_after_a_restart) {
    Console console;
    const std::string path = "/drop/400000" + path_of(game(), "part");
    CHECK(interrupted(console, save(path)) == 400'000);
    CHECK(!exists(console.packages() + "/a.pkg"));
    // Bytes that weren't surely on the disk before a power cut.
    std::ofstream(console.packages() + "/a.pkg.part", std::ios::app | std::ios::binary) << std::string(packageSize, '\0');
    console.waits.clear();
    CHECK(console.run({save(path)}));
    CHECK(console.waits == std::vector<milliseconds>{1s, 1s});  // each try brought something
    CHECK(content(console.packages() + "/a.pkg") == whole(game()));
    const std::string asked = requests(path);
    CHECK(count(asked, "GET /") == 4 && has(asked, "range: bytes=400000-") && has(asked, "range: bytes=1200000-"));
    CHECK(has(console.text(), "ok: saved, went on from 400000, with token |"));
}

TEST(a_download_starts_over_when_the_file_is_another_one) {
    const auto start_over = [](const std::function<void(Console&)>& between, const std::string& before, const std::string& after) {
        Console console;
        interrupted(console, save("/drop/400000" + before));
        between(console);
        CHECK(console.run({save(after)}));
        CHECK(content(console.packages() + "/a.pkg") == whole(game()));
        CHECK(!has(console.text(), "went on"));
    };
    const auto nothing = [](Console&) {};
    // The tag has the file's name in it. The bytes of the first one differ.
    start_over(nothing, path_of(update(), "tag1"), path_of(game(), "tag2"));
    // Without a tag nobody knows.
    start_over(nothing, "/notags" + path_of(update(), "tag3"), path_of(game(), "tag4"));
    // Files beside it that make no sense.
    const auto spoil = [](const std::string& data) {
        return [data](Console& console) { write(console.packages() + "/a.pkg.part.txt", data); };
    };
    const std::string tag = "\"1500000-tag5.pkg\"\n";
    for (const std::string& data : std::vector<std::string>{"", "x", "1500000\n400000", "1500000\n999999999\n" + tag, "1500001\n400000\n" + tag})
        start_over(spoil(data), path_of(game(), "tag5"), path_of(game(), "tag5"));
}

TEST(a_whole_part_is_compared_with_the_server_too) {
    Console console;
    interrupted(console, save("/drop/1499999" + path_of(update(), "end1")));
    // As a crash right before the last step leaves it.
    std::ofstream(console.packages() + "/a.pkg.part", std::ios::app | std::ios::binary) << pattern(packageSize - 1);
    const std::string note = content(console.packages() + "/a.pkg.part.txt");
    CHECK(has(note, "1499999"));
    write(console.packages() + "/a.pkg.part.txt", std::string(note).replace(note.find("1499999"), 7, "1500000"));
    CHECK(console.run({save(path_of(game(), "end2"))}));
    CHECK(content(console.packages() + "/a.pkg") == whole(game()));
}

TEST(a_file_that_changes_all_the_time) {
    Console console;
    CHECK(!console.run({save("/changing/drop/400000" + path_of(game(), "always"))}));
    CHECK(has(console.text(), "failed: the file isn't the same any more"));
    CHECK(!exists(console.packages() + "/a.pkg"));
}

TEST(a_network_that_is_away_for_long) {
    Console console;
    CHECK(!console.run({save("/busy/file/1000/a.pkg", 1000)}));
    CHECK(console.time >= 3'600'000 && console.time < 3'700'000);
    CHECK(std::vector(console.waits.begin(), console.waits.begin() + 6) == std::vector<milliseconds>{1s, 2s, 4s, 8s, 10s, 10s});
    const auto log = lines(console.text());
    CHECK(log.size() > 300 && has(log.at(0), "1 save | the server is busy, trying again, with token | 0 bytes"));
    CHECK(has(log.at(log.size() - 1), "failed: the server is busy"));
}

TEST(progress_of_a_download) {
    Console console;
    console.perLook = 1000;
    CHECK(console.run({save(path_of(game(), "progress"))}));
    const auto log = lines(console.text());
    CHECK(log.size() > 2);
    CHECK(has(log.at(0), "1 save | saving of 1500000, with token |") && has(log.at(0), " MB/s |"));
}

TEST(a_stop_ends_a_silent_download) {
    Console console;
    std::thread stopper([&] {
        std::this_thread::sleep_for(300ms);
        console.stop = true;
    });
    const auto begin = std::chrono::steady_clock::now();
    CHECK(!console.run({save("/stall/500" + path_of(game(), "silent"))}));
    CHECK(std::chrono::steady_clock::now() - begin < 3s);
    stopper.join();
    CHECK(std::filesystem::file_size(console.packages() + "/a.pkg.part") == 500);
}

TEST(a_disk_that_takes_nothing) {
    Console console;
    write(console.packages(), "a file in the folder's place");
    CHECK(!console.run({save(path_of(game(), "disk")), note("goes on")}));
    CHECK(has(console.text(), "1 save | failed: couldn't write the file, error "));
    CHECK(console.installer.names() == "notify");
}

TEST(an_installer_that_throws) {
    Console console;
    console.installer.next = [](const PackageInfo&) -> InstallStatus { throw std::runtime_error("about " + token); };
    CHECK(!console.run({stream(path_of(game(), "throws")), start(), note("goes on")}));
    CHECK(console.installer.names() == "notify");
    CHECK(has(lines(console.text()).at(0), "1 stream | failed: ") && !has(console.text(), "rmm_"));
}

TEST_MAIN
