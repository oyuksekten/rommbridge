// RomM's collections: what the server is asked and what is read of its answers, and what is kept on the stick. All names are made up.
#include "../../core/source/saved_lists.hpp"
#include "../../core/source/text.hpp"
#include "../check.hpp"
#include "../memory_files.hpp"

#include <deque>

using rb::Api;
using rb::Collection;
using rb::CollectionId;
using rb::RomOrder;
using rb::SavedLists;
using rb::Sort;
using Result = SavedLists::Result;

namespace {

const std::string home = "https://romm.example.com:443", other = "https://other.example.com:443", folder = "/drive/lists";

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
    bool notAllowed = false, cut = false;
};
Answer ask(Canned& http) {
    Answer answer{};
    answer.found = {{{1, false}, "old", 1}};
    answer.api = rb::Romm(http, paired()).collections(answer.found, &answer.notAllowed, &answer.cut);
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
    const Answer more = ask("[" + many + "]");
    CHECK(more.found.size() == rb::mostCollections && more.cut && !ask("[]").cut);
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

// ---- What is kept

namespace {
const std::vector<Collection> two = {{{3, false}, "Süper", 2, true, "2026-01-02"}, {{3, true}, "Smart", 1000000, false, "2026-02-02"}};
const RomOrder order = {{14, 2, 30}, {{'#', 0}, {'A', 2}}}, second = {{5}, {}};

rb::Rom a_game(int id) { return {.id = id, .name = "Game " + std::to_string(id), .platformSlug = "psp", .cover = "", .files = {}, .fsName = "Game.iso"}; }

struct Kept {
    MemoryFiles files;
    uint64_t clock = 1000;
    std::unique_ptr<SavedLists> lists;
    Kept() { start(); }
    void start() { lists = std::make_unique<SavedLists>(files, folder, [this] { return clock; }); }
    bool has_order(const rb::ListOf& list, const RomOrder& expected) {
        RomOrder found;
        return lists->order(home, list, Sort::NameUp, found) && found == expected;
    }
    bool save_game(const rb::ListOf& list, int id) {
        while (lists->read_on(home, list)) {}
        return lists->save_games(home, list, {a_game(id)}) == Result::Ok;
    }
    bool has_game(const rb::ListOf& list, int id) {
        while (lists->read_on(home, list)) {}
        const auto found = lists->games(home, list, {id});
        return found[0] && found[0]->name == a_game(id).name;
    }
};
}  // namespace

TEST(the_list_comes_back) {
    Kept kept;
    std::vector<Collection> found = two;
    CHECK(!kept.lists->collections(home, found) && found.empty());
    CHECK(kept.lists->save_collections(home, two) == Result::Ok);
    kept.start();
    CHECK(kept.lists->collections(home, found) && found == two);
    CHECK(!kept.lists->collections(other, found) && found.empty());
    CHECK(kept.lists->save_collections(home, {}) == Result::Ok && kept.lists->collections(home, found) && found.empty());
    CHECK(kept.lists->save_collections(home, std::vector<Collection>(rb::mostCollections + 1)) == Result::TooLong);
    for (const auto& [path, content] : kept.files.files) CHECK(!path.contains("example") && !content.data.contains("example"));
}
TEST(a_damaged_list_is_none) {
    Kept kept;
    CHECK(kept.lists->save_collections(home, two) == Result::Ok && kept.files.files.size() == 1);
    const std::string path = kept.files.files.begin()->first, good = kept.files.files.begin()->second.data;
    std::vector<Collection> found;
    for (size_t at = 0; at < good.size(); ++at) {
        kept.files.files[path].data = good;
        kept.files.files[path].data[at] ^= 0x55;
        CHECK(!kept.lists->collections(home, found) && found.empty());
        kept.files.files[path].data = good.substr(0, at);
        CHECK(!kept.lists->collections(home, found) && found.empty());
    }
}
TEST(consoles_and_collections_dont_mix) {
    Kept kept;
    const rb::ListOf normal(two[0]), smart(two[1]);
    CHECK(kept.lists->save_order(home, normal, Sort::NameUp, order) == Result::Ok);
    CHECK(kept.save_game(normal, 14));
    CHECK(!kept.has_order(3, order) && !kept.has_order(smart, order) && !kept.has_game(3, 14) && !kept.has_game(smart, 14));
    CHECK(kept.lists->save_order(home, 3, Sort::NameUp, second) == Result::Ok);
    CHECK(kept.save_game(3, 5));
    kept.start();
    CHECK(kept.has_order(normal, order) && kept.has_order(3, second) && !kept.has_order(smart, order));
    CHECK(kept.has_game(normal, 14) && kept.has_game(3, 5) && !kept.has_game(normal, 5) && !kept.has_game(3, 14) && !kept.has_game(33, 14));
}
// A server can give a number again.
TEST(another_collection_with_the_same_number) {
    Kept kept;
    CHECK(kept.lists->save_order(home, two[0], Sort::NameUp, order) == Result::Ok);
    Collection later = two[0];
    later.made = "2026-03-03";
    RomOrder found = order;
    CHECK(!kept.lists->order(home, later, Sort::NameUp, found) && found.ids.empty());
    CHECK(kept.has_order(two[0], order));
    later = two[0];
    later.name = "Another name";
    CHECK(kept.has_order(later, order));
}
TEST(a_collection_that_is_gone) {
    Kept kept;
    for (const rb::ListOf& list : {rb::ListOf(two[0]), rb::ListOf(two[1]), rb::ListOf(3), rb::ListOf(CollectionId{33, false}, "x")}) {
        CHECK(kept.lists->save_order(home, list, Sort::NameUp, order) == Result::Ok);
        CHECK(kept.save_game(list, 14));
    }
    const uint64_t used = kept.lists->used();
    CHECK(kept.lists->remove_collection(home, {3, false}));
    CHECK(kept.lists->used() < used && !kept.has_order(two[0], order) && !kept.has_game(two[0], 14));
    for (const auto& [path, content] : kept.files.files) CHECK(!path.contains("/c3-"));
    for (int round = 0; round < 2; ++round) {
        CHECK(kept.has_order(two[1], order) && kept.has_order(3, order) && kept.has_order({CollectionId{33, false}, "x"}, order));
        CHECK(kept.has_game(two[1], 14) && kept.has_game(3, 14) && kept.has_game({CollectionId{33, false}, "x"}, 14));
        kept.start();
    }
    CHECK(kept.lists->remove_collection(home, {3, false}) && kept.lists->remove_collection(home, {99, true}));  // nothing is there
    // The shelf can be used again.
    CHECK(kept.save_game(two[0], 2) && kept.has_game(two[0], 2) && !kept.has_game(two[0], 14));
    CHECK(kept.lists->save_collections(home, two) == Result::Ok);
    CHECK(kept.lists->remove_server(home, [] { return true; }) && kept.files.files.empty());
}
TEST(only_those_of_the_server_are_kept) {
    enum What { Listed, Damaged, Cut, NotSaved, Stuck, None };
    for (const What what : {Listed, Damaged, Cut, NotSaved, Stuck, None}) {
        Kept kept;
        const Collection gone{{5, false}, "Gone", 1, false, "2026-03-03"}, again{{6, true}, "Again", 1, false, "2026-04-04"};
        const std::vector<Collection> before = {two[0], two[1], gone, again};
        for (const Collection& one : before) CHECK(kept.lists->save_order(home, one, Sort::NameUp, order) == Result::Ok && kept.save_game(one, 14));
        CHECK(kept.lists->save_order(home, 3, Sort::NameUp, order) == Result::Ok && kept.lists->save_order(other, gone, Sort::NameUp, order) == Result::Ok);
        CHECK(kept.lists->save_collections(home, before) == Result::Ok);
        for (auto& [path, file] : kept.files.files)
            if (what == Damaged && path.ends_with("/collections")) file.data[9] ^= 1;
        Collection another = again;  // with its number
        another.made = "2026-05-05";
        std::vector<Collection> now = {two[0], two[1], another};
        if (what == None) now.clear();
        if (what == Stuck)
            kept.files.before = [&kept](std::string_view call, const std::string& path) {
                if (call == "remove" && path.contains("/c5-")) kept.files.failAt = kept.files.calls + 1;
            };
        CHECK(kept.lists->keep_collections(home, now, what == Cut, what != NotSaved) == (what != Stuck));
        CHECK(kept.has_order(two[0], order) == (what != None) && kept.has_order(two[1], order) == (what != None));
        CHECK(kept.has_order(gone, order) == (what == Cut || what == Stuck) && !kept.has_order(again, order) && !kept.has_game(another, 14));
        CHECK(kept.has_order(3, order));
        RomOrder found;
        CHECK(kept.lists->order(other, gone, Sort::NameUp, found));
        std::vector<Collection> listed;
        CHECK(kept.lists->collections(home, listed));
        CHECK(listed == (what == Stuck ? before : what == NotSaved ? two : now));
        if (what != Stuck) continue;
        kept.files.before = nullptr;
        CHECK(kept.lists->keep_collections(home, now, false, true) && !kept.has_order(gone, order));
        CHECK(kept.lists->keep_collections(home, {}, false, false) && !kept.lists->collections(home, listed));
    }
}
TEST(a_file_that_stays) {
    Kept kept;
    CHECK(kept.save_game(two[0], 14));
    kept.files.before = [&kept](std::string_view call, const std::string&) {
        if (call == "remove") kept.files.failAt = kept.files.calls + 1;
    };
    CHECK(!kept.lists->remove_collection(home, {3, false}));
}

TEST_MAIN
