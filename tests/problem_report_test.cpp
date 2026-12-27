// What a problem report says, and what it never says.
#include "check.hpp"
#include "../core/source/problem_report.hpp"

using rb::ProblemReport;
using rb::report_text;
using rb::without_secrets;

namespace {
bool has(const std::string& text, std::string_view part) { return text.find(part) != text.npos; }
rb::Item made_up(const std::string& name, const std::string& slug) {
    rb::Item item{};
    item.id = "12";
    item.rom.name = name;
    item.rom.platformSlug = slug;
    return item;
}
}  // namespace

TEST(what_a_report_says) {
    ProblemReport report{.signedIn = true, .https = true, .server = rb::Api::Ok, .romm = "5.5.2", .freeBytes = 1000, .consoles = 7, .playable = 4};
    report.settings = {{"sort", "Name A-Z"}};
    report.line = rb::Line::WaitingForNetwork;
    rb::Item item = made_up("Secret Game", "ps3");
    item.rom.cover = "/secret.png";
    rb::RomFile file{};
    file.name = "secret-game.pkg";
    item.place.files.emplace_back(file, rb::Place{});
    item.state = rb::State::NeedsAttention;
    item.reason = rb::notEnoughSpace;
    item.done = 200;
    item.total = 500;
    item.origin = "https://romm.example.com:443";
    report.items = {item};
    report.logs = {{"app.log", "     12 ms  start 1"}, {"app.old.log", "      7 ms  before 2\n"}};
    const std::string text = report_text(report, {});
    CHECK(has(text, "signed in: yes\nconnection: HTTPS\nserver: answers\nRomM: 5.5.2\nfree bytes: 1000\n"));
    CHECK(has(text, "consoles: 7, of which playable: 4\nsort: Name A-Z\n"));
    CHECK(has(text, "downloads: 1, waiting for the network\n1. ps3, needs attention, 200 of 500 bytes, files: 1, Not enough space\n"));
    CHECK(has(text, "---- app.log\n     12 ms  start 1\n\n---- app.old.log\n      7 ms  before 2\n"));
    for (const char* never : {"ecret", "example", "https://"}) CHECK(!has(text, never));
}

TEST(what_the_server_sends_is_not_trusted) {
    ProblemReport report{.server = rb::Api::TooOld, .romm = "5.4 from the house of someone"};
    report.items = {made_up("", "My Console")};
    const std::string text = report_text(report, {});
    CHECK(has(text, "RomM: not known") && !has(text, "house") && !has(text, "My Console") && has(text, "another console"));
    CHECK(!has(text, "connection:"));
}

TEST(secrets_are_taken_out) {
    CHECK(without_secrets("a HOME.example.com:8080 b", {"home.example.com"}) == "a (removed):8080 b");
    CHECK(without_secrets("x\n 3 ms  at http://a/b c\n", {}) == "x\n 3 ms  at (removed) c\n");
    CHECK(without_secrets("token=rmm_abcdef, me@example.com 192.168.1.20:80", {}) == "(removed) (removed) (removed)");
    CHECK(without_secrets("abcdef-long abcdef", {"abcdef", "abcdef-long"}) == "(removed) (removed)");
    CHECK(without_secrets("secret secret", {"secret"}) == "(removed) (removed)");
    // Other words stay: a server can be called "romm", and a version isn't an address.
    CHECK(without_secrets("RomMBridge 5.5.2 1.2.3 an", {"romm", "an", ""}) == "RomMBridge 5.5.2 1.2.3 an");
}

TEST_MAIN
