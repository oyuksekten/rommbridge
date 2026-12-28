// What a game on the memory stick says of itself. All of it is made up.
#include "../check.hpp"
#include "../memory_files.hpp"
#include "../../core/source/game_facts.hpp"
#include "games.hpp"

#include <algorithm>

namespace {

const std::string iso = "ms0:/ISO/a.iso", cso = "ms0:/ISO/a.cso", eboot = "ms0:/PSP/GAME/a/EBOOT.PBP";
const std::string picture = "\x89PNG" + std::string(5000, 'p') + "end";

struct Stick {
    MemoryFiles files;
    size_t longest = 0, all = 0;  // bytes read
    Stick() = default;
    Stick(const std::string& path, const std::string& content) { files.files[path].data = content; }
    std::string title(const std::string& path) {
        const auto facts = rb::facts_of(files, path);
        return facts ? facts->title : "unread";
    }
    std::string icon(const std::string& path) { return rb::picture_of(files, path).value_or("unread"); }
};
std::string whole() { return a_named_disc("Alpha", "ABCD-12345", picture); }

}  // namespace

TEST(a_plain_disc) {
    Stick stick(iso, whole());
    CHECK(stick.title(iso) == "Alpha" && stick.icon(iso) == picture);
    CHECK(rb::facts_of(stick.files, iso)->category == "UG");
}

TEST(a_packed_disc) {
    for (const uint32_t block : {2048u, 4096u, 16384u, 65536u})
        for (const int shift : {0, 1, 5}) {
            Stick stick(cso, a_cso(whole(), block, shift));
            CHECK(stick.title(cso) == "Alpha" && stick.icon(cso) == picture);
        }
    // The name says nothing about which of the two it is.
    Stick other(iso, a_cso(whole()));
    CHECK(other.title(iso) == "Alpha");
}

TEST(formats_that_are_not_read) {
    for (const char* start : {"ZISO", "JISO", "DAX\0"}) {
        std::string data = a_cso(whole());
        data.replace(0, 4, start, 4);
        Stick stick("ms0:/ISO/a.zso", data);
        CHECK(stick.title("ms0:/ISO/a.zso").empty() && stick.icon("ms0:/ISO/a.zso").empty());
    }
}

TEST(an_eboot) {
    Stick stick(eboot, an_eboot_with("MG", "\u015eeker \u30b2\u30fc\u30e0", picture));
    CHECK(stick.title(eboot) == "\u015eeker \u30b2\u30fc\u30e0" && stick.icon(eboot) == picture);
    CHECK(rb::facts_of(stick.files, eboot)->category == "MG");
    stick.files.files[eboot].data = an_eboot("ME", "ABCD12345");
    CHECK(stick.icon(eboot).empty() && rb::facts_of(stick.files, eboot)->id == "ABCD12345");
}

TEST(a_disc_without_a_name_or_a_picture) {
    Stick stick(iso, a_disc({.sfo = an_sfo({{"CATEGORY", "UG"}})}));
    CHECK(stick.title(iso).empty() && stick.icon(iso).empty());
    stick.files.files[iso].data = a_disc({.picture = picture});
    CHECK(stick.title(iso).empty() && stick.icon(iso) == picture);
}

TEST(a_picture_that_is_too_large) {
    Stick stick(iso, a_named_disc("Alpha", "", std::string(rb::largestPicture + 1, 'p')));
    CHECK(stick.icon(iso).empty() && stick.title(iso) == "Alpha");
    stick.files.files[iso].data = a_named_disc("Alpha", "", std::string(rb::largestPicture, 'p'));
    CHECK(stick.icon(iso).size() == rb::largestPicture);
    stick.files.files[eboot].data = an_eboot_with("MG", "Alpha", std::string(rb::largestPicture + 1, 'p'));
    CHECK(stick.icon(eboot).empty() && stick.title(eboot) == "Alpha");
}

// Cut anywhere, and with any one byte changed: it ends, and says the truth or nothing.
TEST(damaged_files) {
    const std::pair<std::string, std::string> games[] = {{iso, whole()}, {cso, a_cso(whole())}, {eboot, an_eboot_with("MG", "Alpha", picture)}};
    for (const auto& [path, good] : games) {
        Stick stick(path, good);
        for (size_t cut = 0; cut < good.size(); cut += cut < 400 ? 1 : 777) {
            stick.files.files[path].data = good.substr(0, cut);
            CHECK(stick.title(path) != "unread" && (stick.icon(path).empty() || stick.icon(path) == picture));
        }
        for (size_t at = 0; at < good.size(); at += at < 400 || (at % 2048 < 250 && at / 2048 >= 16 && at / 2048 < 25) ? 1 : 501)
            for (const char value : {'\0', '\xff', '\x7f'}) {
                std::string bad = good;
                bad[at] = value;
                stick.files.files[path].data = std::move(bad);
                CHECK(stick.title(path) != "unread" && stick.icon(path).size() <= rb::largestPicture);
            }
    }
    Stick empty(iso, "");
    CHECK(empty.title(iso).empty() && empty.icon(iso).empty());
}

// A folder that has itself in it, or has no end.
TEST(a_disc_that_goes_in_circles) {
    std::string disc = whole();
    disc.replace(16 * 2048 + 156 + 10, 4, little(0xFFFFFFFF, 4));
    disc.replace(22 * 2048 + 68 + 33, 8, "PSP_GAMX");
    Stick stick(iso, disc);
    int calls = 0;
    stick.files.before = [&](std::string_view, const std::string&) { ++calls; };
    CHECK(stick.title(iso).empty() && calls < 50);
}

TEST(a_stick_that_does_not_answer) {
    for (const auto& [path, content] : {std::pair(iso, whole()), std::pair(cso, a_cso(whole())), std::pair(eboot, an_eboot("MG"))}) {
        Stick stick(path, content);
        CHECK(stick.title(path) == "Alpha");
        const int calls = stick.files.calls;
        for (int fail = 1; fail <= calls; ++fail) {
            Stick again(path, content);
            again.files.failAt = fail;
            CHECK(again.title(path) == "unread");
        }
    }
    MemoryFiles none;
    CHECK(rb::facts_of(none, iso) && rb::facts_of(none, iso)->title.empty());
}

TEST(little_is_read) {
    Stick stick(cso, a_cso(whole()));
    int calls = 0;
    stick.files.before = [&](std::string_view, const std::string&) { ++calls; };
    stick.title(cso);
    CHECK(calls <= 12);
    std::printf("  calls for a .cso: %d\n", std::exchange(calls, 0));
    stick.files.files[iso].data = whole();
    stick.title(iso);
    std::printf("  calls for an .iso: %d\n", calls);
    CHECK(calls <= 6);
}

TEST_MAIN
