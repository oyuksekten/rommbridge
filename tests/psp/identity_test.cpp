// Which games are the same, and what RomM's answer says about their names.
#include "app_tools.hpp"
#include "rb/identity.hpp"
#include "rb/romm.hpp"

namespace {

rb::Rom named(std::string fsName, std::string firstFile = "") {
    rb::Rom rom{1, "Alpha", "psp", "", {}};
    if (!firstFile.empty()) rom.files = {{11, std::move(firstFile), "", "game", 1000, "", "", "", false}};
    rom.fsName = std::move(fsName);
    return rom;
}

struct Answer final : rb::Http {
    std::string body;
    rb::Net send(const rb::Request&, rb::Reply& reply) override {
        reply = {200, body};
        return rb::Net::Ok;
    }
    rb::FetchEnd fetch(const rb::Fetch&, const rb::Sink&) override { return rb::FetchEnd::Offline; }
};

}  // namespace

TEST(ids_in_names) {
    for (const char* name : {"Harbor Racers [ABCD12345].iso", "abcd-12345", "Harbor Racers ABCD_12345.cso", "ABCD12345"})
        CHECK(rb::key_of_name(name).id == "ABCD12345");
    CHECK(rb::key_of_name("Harbor Racers (ABCD54321).iso").id == "ABCD54321");
    for (const char* name : {"Amber 12345.md", "ABCD123456.iso", "XABCD12345.iso", "ABC12345.iso", "ABCD1234.iso", "ABCD--12345", ""})
        CHECK(rb::key_of_name(name).id.empty());
}

TEST(stems_are_the_name_without_its_ending_in_lower_case) {
    CHECK(rb::key_of_name("Harbor Racers.ISO").stem == "harbor racers");
    CHECK(rb::key_of_name("Harbor Racers").stem == "harbor racers");
    CHECK(rb::key_of_name("Mr. Alpha").stem == "mr. alpha");
    CHECK(rb::key_of_name("Alpha v1.2").stem == "alpha v1.2");
}

TEST(a_dot_in_a_folder_name_is_no_ending) {
    CHECK(rb::key_of_name("Dr.Foo").stem == "dr.foo");
    CHECK(rb::same_game(rb::key_of_name("Dr.Foo"), rb::key_of_name("Dr.Foo.iso")));
    for (const char* name : {"Alpha.CSO", "Alpha.pbp", "Alpha.zip", "Alpha.gba", "Alpha.unif", "Alpha.z64"})
        CHECK(rb::key_of_name(name).stem == "alpha");
}

TEST(archives_and_discs_have_endings_too) {
    for (const char* name : {"Alpha.7z", "Alpha.rar", "Alpha.cue", "Alpha.img", "Alpha.M3U", "Alpha.chd", "Alpha.bin"})
        CHECK(rb::same_game(rb::key_of_name(name), rb::key_of_name("Alpha.gba")));
}

TEST(a_game_has_the_key_of_its_name_on_the_server) {
    CHECK(rb::key_of(named("Alpha [ABCD12345].iso", "other.iso")).id == "ABCD12345");
    CHECK(rb::key_of(named("", "Beta.iso")).stem == "beta");
    CHECK(rb::key_of(named("")).stem.empty());
}

TEST(the_same_game) {
    const auto same = [](const char* a, const char* b) {
        CHECK(rb::same_game(rb::key_of_name(a), rb::key_of_name(b)) == rb::same_game(rb::key_of_name(b), rb::key_of_name(a)));
        return rb::same_game(rb::key_of_name(a), rb::key_of_name(b));
    };
    CHECK(same("Alpha [ABCD12345].iso", "ABCD12345"));
    CHECK(!same("Alpha [ABCD12345].iso", "Alpha [ULES00001].iso"));
    CHECK(same("Alpha [ABCD12345].iso", "alpha [abcd12345].cso"));
    CHECK(same("Beta.iso", "BETA.cso"));
    CHECK(!same("Beta.iso", "Gamma.iso"));
    CHECK(!same("Alpha.iso", "Alpha [ABCD12345].iso"));
    CHECK(!same("", ""));
}

TEST(romm_says_the_name_and_the_folder) {
    Answer http;
    http.body = R"({"id":3,"name":"Alpha","fs_name":"Alpha [ABCD12345].iso","platform_slug":"genesis",)"
                R"("platform_fs_slug":"genesis-slash-megadrive","missing_from_fs":false,"files":[]})";
    rb::Rom rom;
    CHECK(rb::Romm(http, {origin, oldToken, "device-7", std::string(32, 'a'), 40}).rom(3, rom) == rb::Api::Ok);
    CHECK(rom.fsName == "Alpha [ABCD12345].iso" && rom.consoleFolder == "genesis-slash-megadrive");
}

TEST_MAIN
