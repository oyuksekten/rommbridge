#include "check.hpp"
#include "probe_plan.hpp"

#include <string>

using namespace probe;

namespace {

const std::string hash = "0123456789abcdef0123456789abcdef01234567";

std::string file_run(const std::string& name, const std::string& more = "") {
    return R"({"name":")" + name + R"(","url":"http://pc.test:8000/test.bin","size":4500000000,"sha1":")" + hash + "\"" +
           more + "}";
}
std::string plan(const std::string& runs) { return "{\"runs\":[" + runs + "]}"; }
std::string error_of(const std::string& text) {
    const auto result = parse_plan(text);
    return result ? "" : result.error();
}

Position position() {
    return {.sequence = 7, .offset = 4362076160, .size = 4500000000, .sha1 = hash, .validator = "\"a b\"", .hash = "00ff10"};
}
Run run() { return {.name = "B", .url = "http://pc.test/f", .sha1 = hash, .bearer = "", .size = 4500000000, .urls = {}}; }

}  // namespace

TEST(plan_with_every_kind) {
    const auto result = parse_plan(plan(
        file_run("A") + "," + file_run("C", R"(,"bearer":"secret-token")") + "," + file_run("Idle", R"(,"kind":"idle")") +
        R"(,{"name":"D","kind":"covers","urls":["http://pc.test/1.png","http://pc.test/2.png"]})" +
        R"(,{"name":"DNS","kind":"lookup","url":"http://example.com/"})"));
    CHECK(result.has_value());
    if (!result) return;
    const auto& runs = result->runs;
    CHECK(runs.size() == 5);
    CHECK(!result->automatic);
    CHECK(runs[0].kind == Kind::Download && runs[0].size == 4500000000 && runs[0].sha1 == hash);
    CHECK(runs[1].bearer == "secret-token");
    CHECK(runs[2].kind == Kind::Idle);
    CHECK(runs[3].kind == Kind::Covers && runs[3].urls.size() == 2);
    CHECK(runs[4].kind == Kind::Lookup);
}

TEST(plan_automatic) {
    const auto result = parse_plan("{\"auto\":true,\"runs\":[" + file_run("A") + "]}");
    CHECK(result && result->automatic);
}

TEST(plan_sha1_in_capitals) {
    std::string text = plan(file_run("A"));
    text.replace(text.find("abcdef"), 6, "ABCDEF");
    const auto result = parse_plan(text);
    CHECK(result && result->runs[0].sha1 == hash);
}

TEST(plan_refused) {
    CHECK(!error_of("").empty());
    CHECK(!error_of("{\"runs\":[").empty());
    CHECK(!error_of("[]").empty());
    CHECK(!error_of(plan("")).empty());
    CHECK(!error_of(plan(file_run("A")) + "x").empty());
    CHECK(!error_of(plan("1")).empty());
    CHECK(!error_of(plan(file_run("../A"))).empty());
    CHECK(!error_of(plan(file_run(""))).empty());
    CHECK(!error_of(plan(file_run("A") + "," + file_run("a"))).empty());
    CHECK(!error_of(plan(file_run("A", R"(,"kind":"upload")"))).empty());
    CHECK(!error_of(plan(R"({"name":"A","url":"http://pc.test/f","size":-1,"sha1":")" + hash + "\"}")).empty());
    CHECK(!error_of(plan(R"({"name":"A","url":"http://pc.test/f","size":"5","sha1":")" + hash + "\"}")).empty());
    CHECK(!error_of(plan(R"({"name":"A","url":"http://pc.test/f","size":5,"sha1":"12"})")).empty());
    CHECK(!error_of(plan(R"({"name":"A","url":"ftp://pc.test/f","size":5,"sha1":")" + hash + "\"}")).empty());
    CHECK(!error_of(plan(R"({"name":"D","kind":"covers","urls":[]})")).empty());
    CHECK(!error_of(plan(R"({"name":"D","kind":"covers","urls":["nope"]})")).empty());
    CHECK(!error_of(std::string(maxPlanBytes + 1, ' ')).empty());
}

TEST(plan_error_hides_secrets) {
    const std::string error = error_of(plan(file_run("A", R"(,"bearer":"bad\nsecret-token")")));
    CHECK(!error.empty() && error.find("secret-token") == error.npos);
    const std::string broken = error_of(plan(R"({"name":"A","url":"ftp://pc.test/f?key=secret-token","size":5,"sha1":"1"})"));
    CHECK(!broken.empty() && broken.find("secret-token") == broken.npos);
}

TEST(shown_url_has_no_query_or_login) {
    CHECK(shown_url("http://me:pw@pc.test:8000/a/b?key=1#x") == "http://pc.test:8000/a/b");
    CHECK(shown_url("https://pc.test?key=1") == "https://pc.test:443");
}

TEST(retry_waits) {
    const int expected[] = {5, 10, 20, 40, 60, 60, 60};
    for (int i = 0; i < 7; ++i) CHECK(retry_seconds(i) == expected[i]);
    CHECK(retry_seconds(1000) == 60);
}

TEST(position_round_trip) {
    const auto read = position_from(to_text(position()));
    CHECK(read.has_value());
    if (!read) return;
    CHECK(read->sequence == 7 && read->offset == 4362076160 && read->size == 4500000000);
    CHECK(read->sha1 == hash && read->validator == "\"a b\"" && read->hash == "00ff10");

    Position plain = position();
    plain.validator.clear();
    const auto empty = position_from(to_text(plain));
    CHECK(empty && empty->validator.empty());
}

TEST(position_damaged) {
    const std::string text = to_text(position());
    for (size_t length = 0; length < text.size(); ++length) CHECK(!position_from(text.substr(0, length)));
    for (size_t i = 0; i < text.size(); ++i) {
        std::string changed = text;
        changed[i] ^= 1;
        CHECK(!position_from(changed));
    }
}

TEST(newest_position) {
    Position older = position(), newer = position();
    newer.sequence = 8;
    newer.offset = 5;
    CHECK(newest(older, newer)->offset == 5);
    CHECK(newest(newer, older)->offset == 5);
    CHECK(newest(std::nullopt, older)->sequence == 7);
    CHECK(newest(older, std::nullopt)->sequence == 7);
    CHECK(!newest(std::nullopt, std::nullopt));
}

TEST(resume_decision) {
    CHECK(resume_at(position(), run(), 4362076160) == 4362076160);
    CHECK(resume_at(position(), run(), 4400000000) == 4362076160);  // the part is cut back
    CHECK(resume_at(position(), run(), 4362076159) == 0);           // bytes the record counts on are gone
    CHECK(resume_at(std::nullopt, run(), 4400000000) == 0);
    Run other = run();
    other.size += 1;
    CHECK(resume_at(position(), other, 4400000000) == 0);
    other = run();
    other.sha1[0] = 'f';
    CHECK(resume_at(position(), other, 4400000000) == 0);
    Position noVersion = position();
    noVersion.validator.clear();
    CHECK(resume_at(noVersion, run(), 4400000000) == 4362076160);
    Position past = position();
    past.offset = past.size + 1;
    CHECK(resume_at(past, run(), 4600000000) == 0);
}

TEST(hex) {
    const unsigned char bytes[] = {0x00, 0xff, 0x10};
    CHECK(to_hex(bytes, 3) == "00ff10");
    unsigned char back[3] = {};
    CHECK(from_hex("00ff10", back, 3) && back[1] == 0xff && back[2] == 0x10);
    CHECK(!from_hex("00ff", back, 3));
    CHECK(!from_hex("00fg10", back, 3));
}

TEST(receive_speed_counts_stalls) {
    Meter meter;
    meter.begin(1000000);
    meter.add(3000000, 2000000);
    meter.add(3000000, 12000000);  // a slow disk or server is part of the speed
    CHECK(meter.receiving() == 6000000 / 11);
    CHECK(Meter{}.receiving() == 0);
}

TEST(receive_speed_leaves_out_failed_connections) {
    Meter meter;
    meter.begin(1000000);
    meter.add(3000000, 2000000);
    meter.failed(4000000);         // two seconds passed before the failure was noticed
    meter.failed(20000000);        // the second try got nothing
    meter.add(3000000, 63000000);  // the network is back
    meter.add(3000000, 64000000);
    CHECK(meter.receiving() == 9000000 / 4);
    CHECK(meter.overall(64000000) == 9000000 / 63);
}

TEST(resume_past_4gib_is_needed_for_big_files) {
    constexpr uint64_t limit = 4294967296;
    CHECK(!resume_proven(5500000000, 0));
    CHECK(!resume_proven(5500000000, limit));
    CHECK(resume_proven(5500000000, limit + 1));
    CHECK(resume_proven(limit, 0));  // too small to test it
    CHECK(!resume_proven(limit + 1, 0));
}

TEST_MAIN
