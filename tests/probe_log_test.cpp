// The console test helper's log, and what it hides.
#include "check.hpp"
#include "packages.hpp"
#include "probe_tools.hpp"
#include "rb/probe_log.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace std::chrono_literals;
using rb::ProbeLog;
using std::chrono::milliseconds;

struct ALog {
    Folder folder;
    milliseconds time{0};
    std::string path = folder.path + "/log.txt";
    ProbeLog log;
    explicit ALog(const std::vector<std::string>& secrets = {}) : log(path, secrets, [this] { return time; }, [] { return 123'400'000; }) {}
};

TEST(a_line_of_the_log) {
    ALog a;
    a.time = 12'345ms;
    CHECK(a.log.add({"3 save", "saved", 1000, 12'340'000.0}));
    CHECK(content(a.path) == "   12.345 | 3 save | saved | 1000 bytes | 12.3 MB/s | 123 MB free\n");
    a.time = 100'000'005ms;
    CHECK(a.log.add({"start", "two\nlines"}));
    CHECK(lines(content(a.path)).size() == 2);
    CHECK(lines(content(a.path)).at(1) == "100000.005 | start | two lines | - | - | 123 MB free");
    // The next start writes behind it.
    ProbeLog next(a.path, {}, [] { return 1ms; }, [] { return 0; });
    next.add({"start", "again"});
    CHECK(lines(content(a.path)).size() == 3);
}

TEST(secrets_are_hidden) {
    ALog a({token + "\n", "", "https://romm.example.com:8443", "192.168.7.21", "k3y"});
    const auto hidden = [&](const std::string& text) { return a.log.hidden(text); };
    CHECK(hidden("with " + token + ".") == "with [hidden].");
    CHECK(hidden("at https://romm.example.com:8443/a.pkg") == "at https://[hidden]/a.pkg");
    CHECK(hidden("ROMM.Example.com is away") == "[hidden] is away");
    CHECK(hidden("192.168.7.21, 192.168.7.21:80") == "[hidden], [hidden]");
    CHECK(hidden("/hello?key=k3y&a") == "/hello?key=[hidden]&a");
    CHECK(hidden(token + token) == "[hidden]");
    // Parts.
    CHECK(hidden("rmm_0123456") == "[hidden]");
    CHECK(hidden("...6789abcdef") == "...[hidden]");
    CHECK(hidden("*.example.com") == "*[hidden]");
    // Written in other ways.
    CHECK(hidden("https%3A%2F%2Fromm.example.com%3A8443%2Fa") == "https%3A%2F%2F[hidden]%2Fa");
    CHECK(hidden("romm%2Eexample%2ecom") == "[hidden]");
    CHECK(hidden("romm%252Eexample%252Ecom!") == "[hidden]!");
    CHECK(hidden(R"("https:\/\/romm.example.com:8443\/a")") == R"("https:\/\/[hidden]\/a")");
    CHECK(hidden("romm\\u002eexample\\u002Ecom") == "[hidden]");
    CHECK(hidden("%72mm_0123456789abcdef") == "[hidden]");
    // What stays.
    CHECK(hidden("CUSA00000 " + aContentId + " Alpha 100% \\ %zz %") == "CUSA00000 " + aContentId + " Alpha 100% \\ %zz %");
    CHECK(hidden("").empty());
    a.log.add({"note " + token, "key k3y"});
    CHECK(!has(content(a.path), "0123") && !has(content(a.path), "k3y") && count(content(a.path), "[hidden]") == 2);
}

TEST(a_secret_with_other_characters) {
    ALog a({"http://[fd00::12]:80", "a/b+c", "nas:8080"});
    CHECK(a.log.hidden("http://[fd00::12]/") == "http://[[hidden]]/");
    CHECK(a.log.hidden("fd00::12") == "[hidden]");
    CHECK(a.log.hidden("a\\/b+c a%2Fb%2Bc") == "[hidden] [hidden]");
    CHECK(a.log.hidden("http://nas/x") == "http://[hidden]/x");
    a.log.hide("later");
    CHECK(a.log.hidden("see later") == "see [hidden]");
}

TEST(a_line_that_the_disk_refuses_comes_later) {
    Folder folder;
    const std::string path = folder.path + "/gone/log.txt";
    ProbeLog log(path, {}, [] { return 0ms; }, [] { return 0; });
    CHECK(!log.add({"1 note", "first"}));
    mkdir((folder.path + "/gone").c_str(), 0777);
    CHECK(log.add({"2 note", "second"}));
    const auto all = lines(content(path));
    CHECK(all.size() == 2 && has(all.at(0), "first") && has(all.at(1), "second"));
}

TEST(lines_that_were_left_out_are_counted) {
    Folder folder;
    const std::string path = folder.path + "/gone/log.txt";
    ProbeLog log(path, {}, [] { return 0ms; }, [] { return 0; });
    for (int i = 0; i < 100; ++i) CHECK(!log.add({std::to_string(i) + " note", std::string(1000, 'a')}));
    CHECK(!log.add({"100 note", "a short one, which would have room"}));
    mkdir((folder.path + "/gone").c_str(), 0777);
    CHECK(log.add({"101 note", "last"}));
    const auto all = lines(content(path));
    const size_t kept = all.size() - 2;
    CHECK(kept > 50 && kept < 100);
    for (size_t i = 0; i < kept; ++i) CHECK(has(all.at(i), "| " + std::to_string(i) + " note |"));
    CHECK(has(all.at(kept), "| log | " + std::to_string(101 - kept) + " lines were left out, because the disk took none |"));
    CHECK(has(all.at(kept + 1), "101 note | last"));
    CHECK(log.add({"102 note", "more"}) && lines(content(path)).size() == kept + 3);
}

TEST(a_line_that_cannot_be_synced_is_written_once) {
    Folder folder;
    const std::string path = folder.path + "/pipe";  // which takes lines, but no fsync
    CHECK(mkfifo(path.c_str(), 0600) == 0);
    const int reader = open(path.c_str(), O_RDWR | O_NONBLOCK);
    ProbeLog log(path, {}, [] { return 0ms; }, [] { return 0; });
    CHECK(!log.add({"1 note", "first"}) && !log.add({"2 note", "second"}));
    char data[1000];
    const ssize_t got = read(reader, data, sizeof data);
    close(reader);
    const auto all = lines(std::string(data, got > 0 ? static_cast<size_t>(got) : 0));
    CHECK(all.size() == 2 && has(all.at(0), "first") && has(all.at(1), "second"));
}

TEST_MAIN
