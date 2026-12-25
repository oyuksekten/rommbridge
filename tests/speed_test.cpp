// The speed test's own measuring: what a made-up slow drive, a silent server and errors look like in its numbers, and that it
// touches nothing of the app's.
#include "check.hpp"
#include "files_ps3.hpp"
#include "rb/account.hpp"
#include "speed.hpp"
#include "test_disk.hpp"

#include <cstdlib>
#include <map>
#include <thread>

using rb::FetchEnd;
using speed::Column;
using speed::Result;
using speed::Setup;

namespace {

const std::string data = std::string(rb::data_folder());
const std::string token = "rmm_secret-token", host = "romm.example.com", game = "Secret Game";

bool has(const std::string& text, const std::string& part) { return text.contains(part); }
size_t count(const std::string& text, const std::string& part) {
    size_t found = 0;
    for (size_t at = text.find(part); at != text.npos; at = text.find(part, at + 1)) ++found;
    return found;
}

// A server in memory with one large file.
struct FakeHttp final : rb::Http {
    int fetches = 0, sent = 0;
    uint64_t size = 20'000'000;
    std::function<FetchEnd(int fetch, uint64_t position)> before = {};  // of each piece; Complete: go on
    std::vector<std::string> bearers, urls;
    rb::Net net = rb::Net::Ok;

    rb::Net send(const rb::Request& request, rb::Reply& reply) override {
        ++sent;
        urls.push_back(request.url);
        bearers.push_back(request.bearer);
        if (net != rb::Net::Ok) return net;
        if (has(request.url, "/api/platforms")) {
            reply = {200, R"([{"id":7,"slug":"ps3","name":"PlayStation 3","rom_count":1}])"};
            return rb::Net::Ok;
        }
        if (!has(request.url, "platform_ids=7") || !has(request.url, "offset=0&")) {
            reply = {200, R"({"total":1,"items":[]})"};
            return rb::Net::Ok;
        }
        reply = {200, R"({"total":1,"items":[{"id":5,"name":")" + game + R"(","fs_name":"x","platform_slug":"ps3","missing_from_fs":false,)"
                      R"("files":[{"id":8,"file_name":"small.pkg","file_size_bytes":100,"updated_at":"a","missing_from_fs":false},)"
                      R"({"id":9,"file_name":")" + game + R"(.pkg","file_size_bytes":)" + std::to_string(size) +
                      R"(,"updated_at":"a","missing_from_fs":false}]}]})"};
        return rb::Net::Ok;
    }
    FetchEnd fetch(const rb::Fetch& request, const rb::Sink& sink) override {
        ++fetches;
        urls.push_back(request.url);
        bearers.push_back(request.bearer);
        const std::string piece(16384, 'x');
        for (uint64_t position = 0; position < request.expectedSize; position += piece.size()) {
            if (*request.stop) return FetchEnd::Stopped;
            if (request.keepGoing && !request.keepGoing()) return FetchEnd::Stopped;
            if (const FetchEnd end = before ? before(fetches, position) : FetchEnd::Complete; end != FetchEnd::Complete) return end;
            if (!sink(piece.data(), std::min<uint64_t>(piece.size(), request.expectedSize - position))) return FetchEnd::SinkFailed;
        }
        return FetchEnd::Complete;
    }
};

struct Bench {
    TestDisk disk;
    FakeHttp fake;
    std::unique_ptr<rb::Http> real;
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> position{0};
    speed::Status status;
    std::vector<speed::Screen> screens;
    std::vector<std::string> shown;
    bool menu = false, clockStands = false;
    int slept = 0, clockAsked = 0;
    speed::Sizes sizes{.fetch = 8'000'000,
                       .mark = 2'000'000,
                       .flush = 4 << 20,
                       .least = 15'000'000,
                       .memoryMilliseconds = 2,
                       .silenceMilliseconds = 500,
                       .runMilliseconds = 20000};

    speed::Test test() {
        return speed::Test({.http = real ? *real : fake,
                            .files = [] { return std::make_unique<Ps3Files>(); },
                            .stop = stop,
                            .sleep = [this](int milliseconds) { slept += milliseconds; },
                            .seconds =
                                [this] {
                                    ++clockAsked;
                                    return clockStands ? 1000 : static_cast<uint64_t>(time(nullptr));
                                },
                            .screen = [this](speed::Screen screen) { screens.push_back(screen); },
                            .frames = [] { return speed::Frames{2, 180000, 10, 1000}; },
                            .show =
                                [this](const speed::Status& now) {
                                    status = now;
                                    shown.push_back(now.doing);
                                },
                            .curlCode = [] { return 7; },
                            .menu = [this] { return std::exchange(menu, false); },
                            .freeKilobytes = [] { return 1000LL; },
                            .memory = {{"made-up cipher", [](char*, size_t) {}}},
                            .position = position},
                           sizes);
    }
    void pair() {
        disk.put(data + "/account.txt", "RomMBridge account 1\norigin https://" + host + ":443\ntoken " + token +
                                            "\ntokenId 3\ndeviceId d\ninstallId i\nend\n");
    }
    std::string log() const { return disk.content(speed::logPath); }
    Result measure(const Setup& setup, const std::string& url = "https://" + host + "/x") {
        return test().measure(setup, url, token, fake.size);
    }
};

const Setup& today() { return speed::Test::split().back(); }

double spent(const Result& result, Column column) { return speed::milliseconds(result.meter.in(column)); }
// The column with the most time.
Column largest(const Result& result) {
    Column most = Column::Rest;
    for (size_t i = 0; i < speed::columnCount; ++i)
        if (result.meter.in(static_cast<Column>(i)) > result.meter.in(most)) most = static_cast<Column>(i);
    return most;
}

std::string server(const std::string& name) { return std::getenv(("RB_PORT_" + name).c_str()); }

}  // namespace

TEST(each_moment_belongs_to_one_column) {
    const auto wait = [](int milliseconds) { usleep(static_cast<useconds_t>(milliseconds) * 1000); };
    speed::meter.start();
    {
        const speed::Timed record(Column::Record);
        wait(10);
        {
            const speed::Timed receive(Column::Receive);
            wait(20);
        }
        wait(10);
    }
    {
        const speed::Timed small(Column::Small);
        const speed::Timed write(Column::Write);
        wait(15);
    }
    wait(5);
    speed::meter.stop();
    { const speed::Timed after(Column::Hash); }
    const speed::Meter& meter = speed::meter;
    const auto in = [&](Column column) { return speed::milliseconds(meter.in(column)); };
    CHECK(in(Column::Record) >= 20 && in(Column::Record) < 38);
    CHECK(in(Column::Receive) >= 20 && in(Column::Small) >= 15 && in(Column::Rest) >= 5);
    CHECK(meter.in(Column::Write) == 0 && meter.calls(Column::Write) == 0);
    CHECK(meter.calls(Column::Record) == 1 && meter.calls(Column::Hash) == 0 && meter.all_calls() == 3);
    CHECK(speed::milliseconds(meter.whole()) >= 60);
}

TEST(a_run_saves_as_the_queue_does) {
    Bench bench;
    const Result result = bench.measure(today());
    CHECK(result.ok && std::string(result.end) == "ok");
    CHECK(result.bytes == 8'000'000 && bench.position == 8'000'000);
    CHECK(bench.disk.content(speed::testPath) == std::string(8'000'000, 'x'));
    CHECK(bench.disk.opened == 0 || bench.disk.handles.empty());
    // One at 4 MiB and one at the end. With 256 KiB for each write: 8 MB are 30 whole ones and a rest.
    CHECK(result.meter.calls(Column::Flush) == 2);
    CHECK(result.meter.calls(Column::Write) == 31);
    CHECK(result.meter.calls(Column::Small) >= 2);  // the record; the lease comes every 3 seconds
    CHECK(result.marks.size() == 4);
    CHECK(bench.clockAsked == 2 * 489);  // for each block a round comes before it
    CHECK(result.meter.calls(Column::Hash) == 489 && result.frames.drawn == 2);
}

TEST(receiving_only_saves_nothing) {
    Bench bench;
    const Result only = bench.measure(speed::Test::split()[0]);
    CHECK(only.ok && only.meter.calls(Column::Hash) == 0 && only.meter.calls(Column::Write) == 0 && only.meter.calls(Column::Check) == 0);
    const Result hashed = bench.measure(speed::Test::split()[1]);
    CHECK(hashed.ok && hashed.meter.calls(Column::Hash) > 400 && hashed.meter.calls(Column::Write) == 0);
    CHECK(!bench.disk.has(speed::testPath));
}

TEST(a_slow_write_is_in_write) {
    Bench bench;
    bench.disk.writeMilliseconds = 60;
    const Result result = bench.measure(today());
    CHECK(result.ok && largest(result) == Column::Write);
    CHECK(spent(result, Column::Write) >= 8 * 60);
    CHECK(spent(result, Column::Copy) < 480 && spent(result, Column::Flush) < 480);
    CHECK(spent(result, Column::Small) >= 60);  // the small files are on the same drive
    CHECK(result.longestSilence < 480);         // the server is not to blame
}

TEST(a_slow_flush_is_in_flush) {
    Bench bench;
    bench.disk.syncMilliseconds = 400;
    bench.clockStands = true;  // the lease is not renewed: with this drive that is a long silence of its own
    const Result result = bench.measure(today());
    CHECK(result.ok && largest(result) != Column::Write && spent(result, Column::Flush) >= 800 && spent(result, Column::Write) < 600);
}

TEST(a_silent_server_is_in_wait) {
    Bench bench;
    bench.real = rb::curl_http(std::string(std::getenv("RB_CERTIFICATES")) + "/tls_good.pem", &bench.stop);
    const std::string base = "https://localhost:" + server("TLS_GOOD");
    const Result quick = bench.measure(today(), base + "/file/20000000/a");
    CHECK(quick.ok && quick.bytes == 8'000'000);
    const Result silent = bench.measure(today(), base + "/pause/3000000/1500/file/20000000/a");
    CHECK(!silent.ok && silent.again && std::string(silent.end) == "silence" && silent.bytes == 8'000'000);
    CHECK(silent.longestSilence >= 800 && spent(silent, Column::Wait) >= 700);
    CHECK(spent(silent, Column::Write) < 700 && largest(silent) == Column::Wait);
    // It is in the part between 2 and 4 MB, too.
    CHECK(silent.marks.size() == 4 && silent.marks[1].silence >= 800 && silent.marks[0].silence < 800 && silent.marks[3].silence < 800);

    // Without waiting as long as bytes arrive: the same file, and fewer waits.
    Setup readOn = today();
    readOn.switches.readOn = true;
    const Result on = bench.measure(readOn, base + "/file/20000000/a");
    CHECK(on.ok && bench.disk.content(speed::testPath) != "nothing there");
    CHECK(on.meter.calls(Column::Wait) < quick.meter.calls(Column::Wait));
}

TEST(a_lost_connection_is_told) {
    Bench bench;
    bench.real = rb::curl_http(std::string(std::getenv("RB_CERTIFICATES")) + "/tls_good.pem", &bench.stop);
    const std::string base = "https://localhost:" + server("TLS_GOOD");
    const Result cut = bench.measure(today(), base + "/drop/3000000/file/20000000/a");
    CHECK(!cut.ok && cut.again && std::string(cut.end) == "offline" && cut.curlCode == 7);
    CHECK(cut.bytes > 0 && cut.bytes <= 3'000'000);
    const Result refused = bench.measure(today(), base + "/status/401/file/20000000/a");
    CHECK(!refused.ok && !refused.again && std::string(refused.end) == "signed out" && refused.bytes == 0);
    for (const std::string& line : speed::lines_of(refused, bench.sizes, 100)) CHECK(!has(line, "nan") && !has(line, "inf"));
}

TEST(a_full_drive_is_told) {
    Bench bench;
    bench.disk.space = 3'000'000;
    const Result result = bench.measure(today());
    CHECK(!result.ok && !result.again && std::string(result.end) == "drive");
}

TEST(a_slow_server_ends_the_run) {
    Bench bench;
    bench.sizes.runMilliseconds = 100;
    bench.fake.before = [](int, uint64_t) {
        usleep(10000);
        return FetchEnd::Complete;
    };
    const Result result = bench.measure(today());
    CHECK(!result.ok && result.again && std::string(result.end) == "too slow" && result.bytes < 8'000'000);
}

TEST(the_ps_menu_spoils_a_run) {
    Bench bench;
    bench.fake.before = [&](int, uint64_t position) {
        bench.menu = bench.menu || position > 100'000;
        return FetchEnd::Complete;
    };
    const Result result = bench.measure(today());
    CHECK(!result.ok && result.again && std::string(result.end) == "PS menu");
}

TEST(clearly_faster_needs_ten_percent_and_more_than_the_noise) {
    CHECK(speed::clearly_faster(5.0, 5.1, 6.0, 6.1));
    CHECK(!speed::clearly_faster(5.0, 5.1, 5.4, 5.5));
    CHECK(!speed::clearly_faster(4.0, 5.0, 6.0, 6.0));
    CHECK(!speed::clearly_faster(5.0, 5.0, 4.0, 4.0));
}

TEST(the_whole_test) {
    Bench bench;
    bench.pair();
    const std::map<std::string, std::string> others = {
        {"queue.tsv", "a queue"}, {"queue.lease", "a lease"}, {"queue.ask", "asked"}, {"view.txt", "v"}, {"sort.txt", "s"},
        {"app.log", "l"}, {"app.old.log", "o"}, {"account.txt.new", "half an account"}, {"account.txt.tmp", "more of it"}};
    for (const auto& [name, text] : others) bench.disk.put(data + "/" + name, text);
    const std::string account = bench.disk.content(data + "/account.txt");
    bench.disk.put(speed::testPath, "left by a run before");
    // The second run of SCREEN is spoiled once, and RCVBUF never works.
    bench.fake.before = [&](int fetch, uint64_t position) {
        if (fetch == 7 && position > 3'000'000) return FetchEnd::Offline;
        if (fetch >= 10 && fetch <= 12) return FetchEnd::ServerBusy;
        return FetchEnd::Complete;
    };
    bench.test().run();

    const std::string log = bench.log();
    for (const char* line : {" W 8.0 MB", " N1 8.0 MB", " N2 8.0 MB", " N3 8.0 MB", " N4 8.0 MB", " SCREEN 8.0 MB", " READON 8.0 MB",
                             " WRITE 8.0 MB", " CIPHER 8.0 MB", "SCREEN at 2 MB", "drive, write in pieces of 4096 KB",
                             "drive, read in pieces of 64 KB", "memory, made-up cipher, screen drawing", "memory, SHA-1 of the app, screen still",
                             " offline |", " busy |", "RCVBUF: failed", "today's way", "one use of the clock", "finished\n"})
        CHECK(has(log, line) || (std::printf("  missing: %s\n", line), false));
    CHECK(count(log, " RCVBUF 0.0 MB") == 3 && count(log, " SCREEN ") >= 3);
    CHECK(count(log, "clearly faster") + count(log, "CLEARLY FASTER") == 4);
    CHECK(count(log, " N4 8.0 MB") == 5);
    // W, 4 ways, 3 + 1 for SCREEN, 3 for RCVBUF, and 3 for each of the other three.
    CHECK(bench.fake.fetches == 1 + 4 + 4 + 3 + 9);
    CHECK(has(bench.status.end, "Everything was measured") && bench.status.minutesLeft == 0);
    CHECK(bench.screens.back() == speed::Screen::Still);

    // Nothing of the player's in the log, and the token only for the paired server.
    for (const std::string& secret : {token, host, game, std::string("https"), std::string(".pkg"), std::string("/dev_")}) CHECK(!has(log, secret));
    for (const std::string& url : bench.fake.urls) CHECK(url.starts_with("https://" + host));
    CHECK(bench.fake.bearers.front() == token && bench.fake.bearers.back() == token);

    // The app's files are as they were, and of the test only the log is left.
    CHECK(bench.disk.content(data + "/account.txt") == account);
    for (const auto& [name, text] : others) CHECK(bench.disk.content(data + "/" + name) == text);
    std::set<std::string> left;
    for (const auto& entry : std::filesystem::directory_iterator(bench.disk.root + data)) left.insert(entry.path().filename());
    CHECK(left.size() == others.size() + 2 && left.contains("speed-log.txt") && bench.disk.handles.empty());

    // A second start keeps the first log.
    bench.fake.before = {};
    bench.test().run();
    CHECK(bench.log().starts_with(log) && count(bench.log(), "speed test, version") == 2);
}

TEST(the_cipher_is_not_tried_when_the_server_chooses_it) {
    Bench bench;
    bench.pair();
    bench.fake.before = [](int, uint64_t) {
        speed::facts.cipher = "TLS-ECDHE-RSA-WITH-CHACHA20-POLY1305-SHA256";
        return FetchEnd::Complete;
    };
    bench.test().run();
    CHECK(has(bench.log(), "CIPHER: left out") && !has(bench.log(), " CIPHER 8.0 MB"));
    CHECK(has(bench.log(), "| cipher TLS-ECDHE-RSA-WITH-CHACHA20-POLY1305-SHA256 |"));
    CHECK(bench.fake.fetches == 17 && std::ranges::contains(bench.shown, "Run 17 of 17: as the app does today"));
}

TEST(a_server_that_is_gone_ends_the_test_early) {
    Bench bench;
    bench.pair();
    bench.fake.before = [](int fetch, uint64_t) { return fetch > 5 ? FetchEnd::Offline : FetchEnd::Complete; };
    bench.test().run();
    CHECK(bench.fake.fetches <= 5 + 9);
    CHECK(has(bench.log(), "too many runs failed") && has(bench.status.end, "kept failing"));

    Bench never;
    never.pair();
    never.fake.net = rb::Net::Offline;
    never.test().run();
    CHECK(never.fake.fetches == 0 && has(never.log(), "drive, write") && has(never.status.end, "no large file"));
}

TEST(without_an_account_the_drive_is_measured) {
    Bench bench;
    bench.disk.put(data + "/queue.tsv", "a queue");
    bench.test().run();
    CHECK(bench.fake.sent == 0 && bench.fake.fetches == 0);
    CHECK(has(bench.log(), "not paired") && has(bench.log(), "drive, write") && has(bench.status.end, "isn't paired"));
}

TEST(a_drive_that_is_nearly_full_is_left_alone) {
    Bench bench;
    bench.pair();
    bench.disk.space = 1'900'000'000;
    bench.test().run();
    CHECK(bench.fake.fetches == 0 && !has(bench.log(), "drive, write") && has(bench.status.end, "2 GB"));
}

TEST(circle_ends_the_test) {
    Bench bench;
    bench.pair();
    bench.fake.before = [&](int fetch, uint64_t position) {
        if (fetch == 5 && position > 3'000'000) bench.stop = true;
        return FetchEnd::Complete;
    };
    bench.test().run();
    CHECK(bench.fake.fetches == 5 && has(bench.log(), " N4 3.") && has(bench.log(), " stopped |") && has(bench.log(), "ended early"));
    CHECK(has(bench.status.end, "is saved") && !bench.disk.has(speed::testPath));
}

TEST(no_run_starts_after_the_time_is_up) {
    Bench bench;
    bench.pair();
    bench.sizes.startMilliseconds = 1;
    bench.test().run();
    CHECK(bench.fake.fetches == 0 && has(bench.log(), "W: no time left") && has(bench.status.end, "time was up"));
}

TEST(the_page_says_which_run_is_on) {
    const rb::View run = speed::page({"Run 4 of 14: as the app does today", "", 9}, 64'000'000, 5'750'000, 256'000'000);
    CHECK(run.rows.front().text == "Run 4 of 14: as the app does today" && run.rows.front().percent == 25);
    CHECK(run.rows.front().detail == "64 MB of 256 MB, 25%, 5.8 MB/s" && run.detail == "About 9 min left");
    const rb::View end = speed::page({"x", "Everything was measured.", 0}, 0, 0, 256'000'000);
    CHECK(end.rows.front().text == "Finished" && end.rows.front().detail == "Everything was measured.");
}

TEST_MAIN
