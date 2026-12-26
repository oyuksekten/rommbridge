#include "check.hpp"
#include "rb/tv_source.hpp"

#include <cstdlib>
#include <future>

namespace {
using namespace rb;
using namespace rb::tv;
std::string origin() { return "https://localhost:" + std::string(std::getenv("RB_PORT_TV")); }
auto client() { return curl_http(std::string(std::getenv("RB_CERTIFICATES")) + "/tv.pem"); }
constexpr uint64_t size = 12ULL << 30;
const SourceFile file{901, size, "Base.PKG"};

TEST(tv_file_source_parallel_resume) {
    std::atomic<bool> stop{false};
    StreamSource source;
    CHECK(open_source(source, file, origin(), "rmm_test", client, stop) == FetchEnd::Complete);
    CHECK(source.size == size && source.fetch);
    if (!source.fetch) return;
    const auto read = [&](uint64_t offset) {
        uint64_t pos = offset;
        const auto result = source.fetch(offset, offset + 8192, [&](const char* data, size_t n) {
            for (size_t i = 0; i < n; ++i, ++pos) if (data[i] != char(pos * 7 % 251)) return false;
            return true;
        }, stop);
        return result == FetchEnd::Complete && pos == offset + 8192;
    };
    auto last = std::async(std::launch::async, read, size - 8192);
    CHECK(read((5ULL << 30) + 13) && last.get());
    CHECK(source.fetch(3, 2, {}, stop) == FetchEnd::Changed);
    stop = true;
    CHECK(source.fetch(0, 8192, {}, stop) == FetchEnd::Stopped);
}

TEST(tv_file_source_loopback_delivery) {
    std::atomic<bool> stop{false};
    StreamSource source;
    CHECK(open_source(source, file, origin(), "rmm_test", client, stop) == FetchEnd::Complete);
    if (!source.fetch) return;
    StreamServer local(0);
    CHECK(local.start());
    local.offer("test", std::move(source));
    const auto url = "http://127.0.0.1:" + std::to_string(local.port()) + "/test.pkg";
    // The consumer has only a local URL. The upstream fixture requires a bearer.
    const uint64_t start = (1ULL << 32) - 123;
    uint64_t pos = start;
    auto result = curl_http("")->fetch({url, "", start, size, &stop, nullptr, nullptr, start + 32768},
                                      [&](const char* data, size_t n) {
        for (size_t i = 0; i < n; ++i, ++pos) if (data[i] != char(pos * 7 % 251)) return false;
        return true;
    });
    CHECK(result == FetchEnd::Complete && pos == start + 32768);
    local.withdraw("test");
    CHECK(!local.state("test"));
}

TEST(tv_file_source_rejects_invalid_or_changed_records) {
    std::atomic<bool> stop{false};
    StreamSource source;
    CHECK(open_source(source, {901, size + 1, file.name}, origin(), "rmm_test", client, stop) == FetchEnd::Changed);
    CHECK(!source.fetch);
    CHECK(open_source(source, {999999, size, file.name}, origin(), "rmm_test", client, stop) == FetchEnd::Missing);
    CHECK(open_source(source, file, origin(), "", client, stop) == FetchEnd::Unauthorized);
    CHECK(open_source(source, file, origin() + "/other", "rmm_test", client, stop) == FetchEnd::Missing);
    CHECK(open_source(source, {901, size, "../bad.pkg"}, origin(), "rmm_test", client, stop) == FetchEnd::Missing);
    CHECK(!source.fetch);
}
}
TEST_MAIN
