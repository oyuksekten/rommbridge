// RomM's collections: what the server is asked and what is read of its answers. All names are made up.
#include "rb/romm.hpp"
#include "../../core/source/text.hpp"
#include "../check.hpp"

#include <deque>

using rb::Api;
using rb::Collection;

namespace {

const std::string home = "https://romm.example.com:443";

// Gives these answers one after the other.
struct Canned final : rb::Http {
    std::deque<rb::Reply> replies;
    std::vector<rb::Request> asked;
    explicit Canned(std::deque<rb::Reply> all) : replies(std::move(all)) {}
    rb::Net send(const rb::Request& request, rb::Reply& out) override {
        asked.push_back(request);
        CHECK(!replies.empty());
        if (replies.empty()) return rb::Net::Offline;
        out = replies.front();
        replies.pop_front();
        return out.body.size() > request.maxBytes ? rb::Net::TooLarge : rb::Net::Ok;
    }
    rb::FetchEnd fetch(const rb::Fetch&, const rb::Sink&) override { return rb::FetchEnd::Offline; }
};
rb::Account paired() { return {home, "rmm_made-up", "device-7", std::string(32, 'a'), 41}; }

struct Answer {
    Api api;
    std::vector<Collection> found = {};
    bool notAllowed = false;
};
Answer ask(Canned& http) {
    Answer answer{};
    answer.found = {{{1, false}, "old", 1}};
    answer.api = rb::Romm(http, paired()).collections(answer.found, &answer.notAllowed);
    return answer;
}
Answer ask(const std::string& normal, const std::string& smart = "[]") {
    Canned http({{200, normal}, {200, smart}});
    return ask(http);
}

const std::string initReply = R"({"device_code":"secret-code","user_code":"ABCD2345","verification_path":"/pair/device",
    "verification_path_complete":"/pair/device?user_code=ABCD2345","expires_in":600,"interval":5})";

}  // namespace

TEST(a_server_that_refuses_the_new_rights_can_be_paired) {
    for (const long status : {400, 422}) {
        Canned http({{status, R"({"detail":"no"})"}, {201, initReply}});
        rb::PairCode code{};
        CHECK(rb::Romm(http, paired()).pair_start(code) == Api::Ok && code.userCode == "ABCD2345" && http.asked.size() == 2);
        CHECK(http.asked[0].body.contains("collections.read") && http.asked[0].body.contains("roms.read"));
        CHECK(!http.asked[1].body.contains("collections.read") && !http.asked[1].body.contains("firmware.read"));
        CHECK(http.asked[1].body.contains("platforms.read") && http.asked[1].body.contains("roms.read"));
        CHECK(http.asked[1].body.contains("client_device_identifier"));
    }
    // Once more, and no more than that.
    Canned never({{422, "{}"}, {422, "{}"}});
    rb::PairCode code{};
    CHECK(rb::Romm(never, paired()).pair_start(code) == Api::BadReply && never.asked.size() == 2);
    for (const long status : {404, 429, 500}) {
        Canned http({{status, "{}"}});
        CHECK(rb::Romm(http, paired()).pair_start(code) != Api::Ok && http.asked.size() == 1);
    }
}

TEST(both_kinds_are_read) {
    const Answer answer = ask(R"([{"id":3,"name":"Fav","rom_ids":[1,2],"rom_count":2,"is_favorite":true,"created_at":"2026-01-02T03:04:05+00:00"},
        {"rom_ids" : [ 7 ] ,"id":4,"name":"Two","rom_count":1}])",
                              R"([{"id":3,"name":"Smart","rom_ids":[],"rom_count":9,"created_at":"2026-02-02"}])");
    CHECK(answer.api == Api::Ok && !answer.notAllowed);
    CHECK((answer.found == std::vector<Collection>{{{3, false}, "Fav", 2, true, "2026-01-02T03:04:05+00:00"}, {{4, false}, "Two", 1}, {{3, true}, "Smart", 9, false, "2026-02-02"}}));
}
// Read as they are, each would take 60 bytes.
TEST(the_numbers_of_the_games_need_no_memory) {
    std::string ids;
    for (int i = 0; i < 300'000; ++i) ids += (i ? ", " : "") + std::to_string(1'000'000 + i);
    CHECK(ask(R"([{"id":3,"name":"All","rom_count":300000,"rom_ids":[)" + ids + "]}]").found.size() == 0);  // too long: 2 MB are the most
    ids.resize(ids.find(", 1150000"));
    const Answer answer = ask(R"([{"id":3,"name":"All","rom_count":150000,"rom_ids":[)" + ids + R"(]},{"id":4,"name":"B","rom_count":0,"rom_ids":[]}])");
    CHECK(answer.api == Api::Ok && answer.found.size() == 2 && answer.found[0].games == 150000 && answer.found[1].name == "B");
}
TEST(names_that_look_like_a_list) {
    const Answer answer = ask(R"([{"id":3,"name":"\"rom_ids\":[1,2]","rom_count":2,"rom_ids":[1]},{"id":4,"name":"rom_ids","rom_count":1,"more":{"rom_ids":[5,6]}},
        {"id":5,"name":"\\","rom_count":1,"rom_ids":null}])");
    CHECK(answer.api == Api::Ok && answer.found.size() == 3);
    if (answer.found.size() != 3) return;
    CHECK(answer.found[0].name == "\"rom_ids\":[1,2]" && answer.found[1].name == "rom_ids" && answer.found[2].name == "\\");
}
TEST(what_the_server_sends_is_bounded) {
    std::string many;
    for (int i = 1; i <= 1500; ++i) many += (i > 1 ? "," : "") + std::string(R"({"id":)") + std::to_string(i) + R"(,"name":"x","rom_count":1})";
    CHECK(ask("[" + many + "]").found.size() == rb::mostCollections);
    std::string name;
    for (int i = 0; i < 500; ++i) name += "ü";
    const Answer answer = ask(R"([{"id":1,"name":"x)" + name + R"(","rom_count":1,"created_at":")" + name + R"("}])");
    CHECK(answer.found.size() == 1 && answer.found[0].name.size() == rb::longestCollectionName - 1 && rb::clean(answer.found[0].name) == answer.found[0].name);
    CHECK(answer.found[0].made.size() <= rb::longestMade && rb::clean(answer.found[0].made) == answer.found[0].made);
}
TEST(bad_answers) {
    for (const char* body : {"", "{}", "null", "[", "[1]", R"([{"id":0,"name":"x","rom_count":1}])", R"([{"id":1,"rom_count":1}])",
                             R"([{"id":1,"name":"x","rom_count":-1}])", R"([{"id":1,"name":"x","rom_count":1,"rom_ids":[1,2)", R"([{"rom_ids)",
                             R"([{"id":1,"name":"x\)", R"([{"rom_ids":)"}) {
        const Answer answer = ask(body);
        CHECK(answer.api == Api::BadReply && answer.found.empty() && !answer.notAllowed);
    }
}
TEST(without_the_right) {
    Canned refused({{403, R"({"detail":"Forbidden"})"}});
    Answer answer = ask(refused);
    CHECK(answer.api == Api::SignedOut && answer.notAllowed && refused.asked.size() == 1);
    Canned signedOut({{401, "{}"}});
    answer = ask(signedOut);
    CHECK(answer.api == Api::SignedOut && !answer.notAllowed);
    // Not from RomM.
    Canned page({{403, "<!DOCTYPE html><html></html>"}});
    answer = ask(page);
    CHECK(!answer.notAllowed && answer.found.empty());
    Canned half({{200, "[]"}, {403, "{}"}});
    answer = ask(half);
    CHECK(answer.notAllowed && answer.found.empty());
}

TEST_MAIN
