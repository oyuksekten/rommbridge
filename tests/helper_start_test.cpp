// How the console test helper starts and is ended.
#include <sys/stat.h>

#include <atomic>
#include <thread>

#include "../core/install/local_socket.hpp"
#include "check.hpp"
#include "installer_sim.hpp"
#include "probe_tools.hpp"
#include "rb/helper_start.hpp"

using namespace std::chrono_literals;

static const std::string key(64, 'a');

TEST(a_token_is_read_without_the_white_space_around_it) {
    const Folder folder;
    const std::string path = folder.path + "/token.txt";
    CHECK(rb::read_secret(path).empty());
    for (const std::string& text : {token, token + "\n", " \t" + token + " \r\n\r\n", "\xEF\xBB\xBF" + token + "\r\n"}) {
        write(path, text);
        CHECK(rb::read_secret(path) == token);
    }
    for (const std::string text : {"", " \r\n\t"}) {
        write(path, text);
        CHECK(rb::read_secret(path).empty());
    }
    CHECK(rb::read_secret(folder.path).empty());  // a folder
}

TEST(a_file_is_read_up_to_a_limit) {
    const Folder folder;
    const std::string path = folder.path + "/a", data(10'000, 'x');
    CHECK(!rb::read_file(path, 100));
    write(path, data);
    CHECK(rb::read_file(path, 100) == data.substr(0, 100) && rb::read_file(path, 10'000) == data && rb::read_file(path, 20'000) == data);
    write(path, "");
    CHECK(rb::read_file(path, 100) == "");
}

TEST(the_key_is_made_once) {
    const Folder folder;
    const std::string path = folder.path + "/key.txt";
    const std::string made = rb::own_key(path);
    CHECK(made.size() == 64 && made.find_first_not_of("0123456789abcdef") == made.npos);
    struct stat info {};
    CHECK(stat(path.c_str(), &info) == 0 && (info.st_mode & 0777) == 0600);
    CHECK(rb::own_key(path) == made && rb::read_secret(path) == made && !exists(path + ".new"));
    const Folder other;
    CHECK(rb::own_key(other.path + "/key.txt") != made);
}

TEST(a_broken_key_is_replaced) {
    const Folder folder;
    const std::string path = folder.path + "/key.txt";
    for (const std::string& text : {std::string(), key.substr(1), key + "a", std::string(64, 'A'), std::string(64, '/')}) {
        write(path, text);
        const std::string made = rb::own_key(path);
        CHECK(made.size() == 64 && made != text && rb::read_secret(path) == made);
    }
    struct stat info {};
    CHECK(stat(path.c_str(), &info) == 0 && (info.st_mode & 0777) == 0600);
    CHECK(rb::own_key(folder.path + "/missing/key.txt").empty());
}

TEST(a_key_that_is_there_gets_its_mode_too) {
    const Folder folder;
    const std::string path = folder.path + "/key.txt";
    write(path, key + "\n");
    chmod(path.c_str(), 0666);
    CHECK(rb::own_key(path) == key);
    struct stat info {};
    CHECK(stat(path.c_str(), &info) == 0 && (info.st_mode & 0777) == 0600);
}

TEST(a_replaced_file_is_whole) {
    const Folder folder;
    const std::string path = folder.path + "/a";
    write(path, "old");
    write(path + ".new", "left from before");
    CHECK(rb::replace_file(path, "new text", 0644) && content(path) == "new text" && !exists(path + ".new"));
    CHECK(!rb::replace_file(folder.path + "/missing/a", "b", 0644));
}

TEST(a_switch_is_seen_once) {
    const Folder folder;
    const std::string path = folder.path + "/stop";
    CHECK(!rb::take_switch(path));
    write(path, "");
    CHECK(rb::take_switch(path) && !exists(path) && !rb::take_switch(path));
}

struct Servers {
    rb::HelloServer hello;
    rb::StreamServer stream;
    Servers(uint16_t helloPort, uint16_t streamPort, const std::string& ownKey = key)
        : hello(helloPort, ownKey, "abc1234+", [] { return 61'999ms; }), stream(streamPort) {}
    rb::ServersStart start(const std::string& ownKey = key) { return rb::start_servers(hello, stream, *rb::curl_http(""), ownKey); }
};

TEST(a_second_helper_knows_the_first) {
    Servers first(0, 0);
    CHECK(first.start().how == rb::HelperStart::First);
    Servers second(first.hello.port(), first.stream.port());
    const rb::ServersStart start = second.start();
    CHECK(start.how == rb::HelperStart::Second && start.running == "abc1234+");
    const auto hello = rb::ask_hello(*rb::curl_http(""), first.hello.port(), key, 1s);
    CHECK(hello && hello->version == "abc1234+" && hello->seconds == 61);
    // Also while a client that says nothing holds the first one.
    const sim::Client silent(first.hello.port());
    std::this_thread::sleep_for(150ms);
    CHECK(second.start().how == rb::HelperStart::Second);
}

TEST(another_program_on_a_port_blocks_the_helper) {
    Servers first(0, 0);
    CHECK(first.start().how == rb::HelperStart::First);
    const std::string otherKey(64, 'b');
    Servers stranger(first.hello.port(), 0, otherKey);
    CHECK(stranger.start(otherKey).how == rb::HelperStart::Blocked);
    rb::StreamServer page(0);
    CHECK(page.start());
    Servers other(page.port(), 0);
    CHECK(other.start().how == rb::HelperStart::Blocked);
    Servers half(0, first.stream.port());
    CHECK(half.start().how == rb::HelperStart::Blocked);
}

TEST(a_second_helper_names_both_versions) {
    const rb::HelperWords same = rb::words_for({rb::HelperStart::Second, "abc1234"}, "abc1234", 9471, 9472);
    CHECK(has(same.log, "abc1234") && same.notice.empty());
    const rb::HelperWords other = rb::words_for({rb::HelperStart::Second, "abc1234"}, "def5678", 9471, 9472);
    CHECK(has(other.log, "abc1234") && has(other.log, "def5678"));
    CHECK(has(other.notice, "abc1234") && has(other.notice, "def5678") && has(other.notice, "stop"));
}

TEST(a_blocked_helper_says_what_can_have_the_port) {
    const rb::HelperWords words = rb::words_for({rb::HelperStart::Blocked, ""}, "abc1234", 9471, 9472);
    for (const std::string& text : {words.log, words.notice})
        CHECK(has(text, "9471") && has(text, "9472") && has(text, "another key") && has(text, "hangs") && has(text, "stop") &&
              has(text, "another program"));
}

TEST(no_answer_takes_no_longer_than_allowed) {
    uint16_t port = 0;
    const int silent = rb::listen_here(port);  // takes a connection and never answers
    const auto begin = std::chrono::steady_clock::now();
    CHECK(!rb::ask_hello(*rb::curl_http(""), port, key, 300ms));
    const auto time = std::chrono::steady_clock::now() - begin;
    CHECK(time >= 250ms && time < 1s);
    close(silent);
    CHECK(!rb::ask_hello(*rb::curl_http(""), port, key, 300ms));
}

TEST_MAIN
