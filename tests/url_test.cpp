#include "check.hpp"
#include "rb/url.hpp"

using rb::address_on;

namespace {
const std::string origin = "https://romm.example.com:443";
void check_address(const std::string& address, const std::string& expected) {
    const std::string found = address_on(origin, address);
    if (found != expected) std::printf("  '%s' gave '%s'\n", address.c_str(), found.c_str());
    CHECK(found == expected);
}
}  // namespace

TEST(percent_encoding) {
    CHECK(rb::percent_encode("AZaz09-._~") == "AZaz09-._~");
    CHECK(rb::percent_encode("a b#ş?&=+%/\\\n") == "a%20b%23%C5%9F%3F%26%3D%2B%25%2F%5C%0A");
    CHECK(rb::percent_encode(std::string("\0\xff", 2)) == "%00%FF");
    CHECK(rb::percent_encode("") == "");
}

TEST(addresses_on_the_origin) {
    check_address("/pair/device", origin + "/pair/device");
    check_address("pair/device?code=1", origin + "/pair/device?code=1");
    check_address("?a=b", origin + "/?a=b");
    check_address("/a?at=2026-01-02 03:04:05+00:00", origin + "/a?at=2026-01-02%2003:04:05+00:00");
    check_address("/ş/%20#part", origin + "/%C5%9F/%20");
    check_address("/a?next=https://evil.example.com/", origin + "/a?next=https://evil.example.com/");
    check_address("https://romm.example.com/a", origin + "/a");
    check_address("HTTPS://ROMM.example.com:443/a?b", origin + "/a?b");
    check_address("https://romm.example.com", origin + "/");
    check_address("https://romm.example.com?a", origin + "/?a");
}

TEST(addresses_elsewhere) {
    for (const char* address :
         {"", "//evil.example.com/a", "///evil.example.com/a", "https://evil.example.com/a", "http://romm.example.com/a",
          "http://romm.example.com:443/a", "https://romm.example.com:444/a", "https://romm.example.com.evil.example/a",
          "https://romm.example.com@evil.example.com/a", "https://user@romm.example.com/a",
          "https://evil.example.com\\@romm.example.com/a", "\\\\evil.example.com/a", "/\\evil.example.com/a", "/a\\b",
          "https:/romm.example.com/a", "https:romm.example.com/a", "https:\\\\romm.example.com/a", "javascript:alert(1)",
          "file:///etc/passwd", "/a\r\nX: 1", "/a\tb", "\n//evil.example.com", "https://ş.example.com/a"})
        check_address(address, "");
    CHECK(address_on(origin, std::string_view("/a\0b", 4)).empty());
}

TEST(origin_has_to_be_normal) {
    for (const char* bad : {"", "romm.example.com", "https://romm.example.com", "https://romm.example.com:443/",
                            "https://user@romm.example.com:443"}) {
        CHECK(address_on(bad, "/a").empty());
        CHECK(rb::file_address(bad, 1, 2, "a").empty());
    }
}

TEST(file_addresses) {
    CHECK(rb::file_address(origin, 11, 101, "My game #1 ş.pkg") ==
          origin + "/api/roms/11/content/My%20game%20%231%20%C5%9F.pkg?file_ids=101");
    CHECK(rb::file_address(origin, 11, 101, "../../x?y") == origin + "/api/roms/11/content/..%2F..%2Fx%3Fy?file_ids=101");
}

TEST(names_that_only_a_home_network_may_know) {
    for (const char* origin : {"https://nas:443", "http://nas.:80", "https://romm.local:443", "https://romm.lan:8443", "https://a.b.home:443",
                               "https://romm.internal:443", "https://romm.home.arpa:443", "https://romm.lan.:443"})
        CHECK(rb::may_be_a_home_name(origin));
    for (const char* origin : {"https://romm.example.com:443", "https://lan.example.com:443", "https://mylan.com:443", "https://home.arpa.example:443",
                               "https://romm.arpa:443", "https://notlocal.org:443", ""})
        CHECK(!rb::may_be_a_home_name(origin));
}

TEST_MAIN
