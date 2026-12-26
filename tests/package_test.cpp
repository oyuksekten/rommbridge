// What a PS4 or PS5 package is, from its first bytes.
#include "check.hpp"
#include "packages.hpp"
#include "rb/package.hpp"

#include <cstring>

using rb::PackageFor;
using rb::PackageInfo;
using rb::PackageKind;

namespace {

const char* const notOne = "This isn't a package the console can install";

uint64_t bytesRead;

// The package is the start of a file of `size` bytes, the rest of which is zeros.
std::optional<PackageInfo> read_start(const std::string& start, uint64_t size, std::string& why) {
    bytesRead = 0;
    return rb::read_package(size, [&](uint64_t offset, char* buffer, size_t length) {
        CHECK(offset <= size && length <= size - offset);
        bytesRead += length;
        std::memset(buffer, 0, length);
        if (offset < start.size()) start.copy(buffer, length, offset);
        return true;
    }, why);
}

PackageInfo read(const std::string& package) {
    std::string why = "old";
    const std::optional<PackageInfo> info = read_start(package, package.size(), why);
    if (!info) std::printf("  refused: %s\n", why.c_str());
    CHECK(info && why.empty());
    CHECK(bytesRead <= 1 << 20);
    return info.value_or(PackageInfo{});
}

void refused(const std::string& package, uint64_t size = 0) {
    std::string why;
    CHECK(!read_start(package, size ? size : package.size(), why));
    CHECK(why == notOne);
    CHECK(bytesRead <= 1 << 20);
}

std::string with(std::string package, size_t at, const std::string& bytes) {
    package.replace(at, bytes.size(), bytes);
    return package;
}

std::string ps5_of(const std::string& more) { return R"({"titleId": "PPSA00000", )" + more + "}"; }

}  // namespace

TEST(ps4_kinds) {
    CHECK(read(a_ps4("gd").bytes()).kind == PackageKind::Game);
    CHECK(read(a_ps4("gp").bytes()).kind == PackageKind::Update);
    CHECK(read(a_ps4("ac").bytes()).kind == PackageKind::AddOn);
    CHECK(read(a_ps4("al").bytes()).kind == PackageKind::AddOn);
    CHECK(read(a_ps4("gde").bytes()).kind == PackageKind::Other);
    CHECK(read(a_ps4("").bytes()).kind == PackageKind::Other);
}

TEST(a_ps4_package_says_what_it_is) {
    const PackageInfo info = read(a_ps4("gp", {{"APP_VER", "01.04"}, {"VERSION", "01.00"}}, {{"SYSTEM_VER", 0x11500000}}).bytes());
    CHECK(info.console == PackageFor::Ps4 && info.contentId == aContentId && info.titleId == "CUSA00000");
    CHECK(info.title == "Alpha" && info.version == "01.04" && info.firmware == 0x11500000);
}

TEST(an_add_on_without_a_version) {
    const PackageInfo info = read(a_ps4("ac", {{"VERSION", "01.00"}}).bytes());
    CHECK(info.version.empty() && info.firmware == 0);
}

TEST(texts_are_cleaned) {
    Package package = a_ps4("gd");
    package.entries[0].second = an_sfo({{"CATEGORY", "gd"}, {"TITLE", "A\nb\xff" + std::string(300, 'c')}, {"TITLE_ID", "CUSA00000"}});
    const PackageInfo info = read(package.bytes());
    CHECK(info.title.starts_with("A b\xEF\xBF\xBD" "cc") && info.title.size() == 128);
}

TEST(a_ps5_package_says_what_it_is) {
    for (const std::string& package : {in_fih(a_ps5().bytes()), a_ps5().bytes()}) {
        const PackageInfo info = read(package);
        CHECK(info.console == PackageFor::Ps5 && info.kind == PackageKind::Game && info.contentId == aContentId);
        CHECK(info.titleId == "PPSA00000" && info.title == "Älpha" && info.version == "01.000.002");
        CHECK(info.firmware == 0x09000040);
    }
}

TEST(ps5_titles_without_the_default_language) {
    const auto title = [](const std::string& localized) {
        return read(a_ps5(ps5_of(R"("localizedParameters": )" + localized)).bytes()).title;
    };
    CHECK(title(R"({"defaultLanguage": "fr-FR", "ja-JP": {"titleName": "Beta"}, "en-US": {"titleName": "Alpha"}})") == "Alpha");
    CHECK(title(R"({"ja-JP": {"titleName": "Beta"}})") == "Beta");
    CHECK(title("{}") == "" && title("7") == "");
}

TEST(ps5_json_with_zeros_behind_it_and_odd_values) {
    CHECK(read(a_ps5(aParamJson + std::string(5, '\0')).bytes()).titleId == "PPSA00000");
    for (const char* firmware : {"9", "\"\"", "\"0x09\"", "\"0x09000000zz000000\"", "\"-x0900000000000000\""}) {
        const PackageInfo info = read(a_ps5(ps5_of(std::string(R"("contentVersion": 7, "requiredSystemSoftwareVersion": )") + firmware)).bytes());
        CHECK(info.firmware == 0 && info.version.empty());
    }
}

TEST(ps5_updates) {
    const auto kind = [](const Package& package) { return read(in_fih(package.bytes())).kind; };
    for (const uint32_t flags : {0x40000000u, 0x00100000u}) {
        Package package = a_ps5();
        package.flags = flags;
        CHECK(kind(package) == PackageKind::Update);
    }
    for (const uint32_t id : {0x1008u, 0x0407u, 0x0408u}) {
        Package package = a_ps5();
        package.entries.push_back({id, "x"});
        CHECK(kind(package) == PackageKind::Update);
    }
    for (const uint32_t type : {0x1eu, 0x41000000u}) {
        Package package = a_ps5();
        package.type = type;
        CHECK(kind(package) == PackageKind::Update);
    }
    CHECK(kind(a_ps5(ps5_of(R"("category": "gp")"))) == PackageKind::Update);
}

TEST(a_ps5_patch_of_differences_is_an_update) {
    const PackageInfo info = read(in_lih(a_ps5().bytes()));
    CHECK(info.console == PackageFor::Ps5 && info.kind == PackageKind::Update && info.titleId == "PPSA00000");
    // Another format number isn't known.
    refused(with(in_lih(a_ps5().bytes()), 6, little(2, 2)));
    refused(with(in_lih(a_ps5().bytes()), 0x30, std::string(8, '\xff')));
}

TEST(ps5_add_ons) {
    for (const char* category : {"ac", "al", "addcont"}) {
        CHECK(read(a_ps5(ps5_of(std::string(R"("category": ")") + category + "\"")).bytes()).kind == PackageKind::AddOn);
    }
    Package package = a_ps5(R"({"titleId": "PPSA00000"})");
    CHECK(read(package.bytes()).kind == PackageKind::Game);
    package.type = 1;
    CHECK(read(package.bytes()).kind == PackageKind::AddOn);
    // What only a game or an application has.
    for (const char* key : {"applicationDrmType", "applicationCategoryType", "contentBadgeType"}) {
        for (const char* value : {"0", "null"}) {
            package.entries[0].second = ps5_of(std::string("\"") + key + "\": " + value);
            CHECK(read(package.bytes()).kind == PackageKind::Game);
        }
    }
}

TEST(not_a_package) {
    const std::string good = a_ps4("gd").bytes();
    refused("");
    refused("\x7f" "CNT");
    refused(with(good, 0, "\x7f" "PKG"));
    refused(with(good, 0x10, big(0xffffffff)));
    refused(with(good, 0x10, big(0xffffffff)), 1ull << 40);
    refused(with(good, 0x10, big(0)));
    refused(with(good, 0x18, big(0xffffffff)));
    refused(with(good, 0x18, big(good.size())));
    refused(with(good, 0x100 + 0x10, big(good.size())));
    refused(with(good, 0x100 + 0x14, big(good.size())));
    // An SFO of 4 GB, also in a file that is large enough for it.
    refused(with(good, 0x100 + 0x14, big(0xffffffff)));
    refused(with(good, 0x100 + 0x14, big(0xffffffff)), 1ull << 33);
    refused(with(good, 0x40, std::string(48, 'A')));
    refused(with(good, 0x40, std::string(1, '\0')));
    refused(with(good, 0x40, "A\n"));
    refused(Package{{{0x1001, "x"}}}.bytes());
    refused(Package{{{0x1000, "not an SFO"}}}.bytes());
    refused(a_ps5("{").bytes());
    refused(a_ps5("[]").bytes());
    refused(a_ps5("{} {}").bytes());
    const std::string fih = in_fih(a_ps5().bytes());
    refused(with(fih, 0x58, std::string(8, '\xff')));
    refused(with(fih, 0x58, little(0x100, 4)));
    refused(fih.substr(0, 0x60));
}

TEST(a_content_id_has_36_characters_of_its_own_kind) {
    Package package = a_ps4("gd");
    package.contentId = "EP0000-CUSA00000_00-alpha-_zZ0900000";
    CHECK(read(package.bytes()).contentId == package.contentId);
    for (const std::string& id : {aContentId.substr(1), aContentId + "0"}) {
        package.contentId = id;
        refused(package.bytes());
    }
    for (const char c : std::string("/\\. \"'%:\x80")) {
        package.contentId = aContentId;
        package.contentId[20] = c;
        refused(package.bytes());
    }
}

TEST(a_title_id_has_4_capital_letters_and_5_digits) {
    for (const std::string id : {"", "CUSA0000", "CUSA000000", "cusa00000", "CUS000000", "CUSAA0000", "CUSA0000/", "../../000"}) {
        refused(Package{{{0x1000, an_sfo({{"CATEGORY", "gd"}, {"TITLE_ID", id}})}}}.bytes());
        refused(a_ps5(R"({"titleId": ")" + id + "\"}").bytes());
    }
    refused(Package{{{0x1000, an_sfo({{"CATEGORY", "gd"}})}}}.bytes());
    refused(a_ps5("{}").bytes());
    refused(a_ps5(R"({"titleId": 7})").bytes());
}

TEST(the_edges_of_the_limits) {
    Package package = a_ps4("gd");
    package.entries.resize(2048, {0x1001, ""});
    CHECK(read(package.bytes()).titleId == "CUSA00000");
    package.entries.push_back({0x1001, ""});
    refused(package.bytes());
    const std::string most = aParamJson + std::string((256 << 10) - aParamJson.size(), '\0');
    CHECK(read(a_ps5(most).bytes()).titleId == "PPSA00000");
    refused(a_ps5(most + '\0').bytes());
}

TEST(a_param_json_goes_before_a_param_sfo) {
    Package package = a_ps5();
    package.entries.push_back(a_ps4("gd").entries[0]);
    CHECK(read(package.bytes()).console == PackageFor::Ps5);
    std::swap(package.entries[0], package.entries[1]);
    CHECK(read(package.bytes()).console == PackageFor::Ps5);
}

TEST(cut_anywhere) {
    const std::string good = a_ps4("gd").bytes();
    for (size_t length = 0; length < good.size(); ++length) refused(good.substr(0, length));
}

TEST(a_read_that_fails) {
    const std::string package = in_fih(a_ps5().bytes());
    for (int failing = 0;; ++failing) {
        int reads = 0;
        std::string why;
        const auto info = rb::read_package(package.size(), [&](uint64_t offset, char* buffer, size_t length) {
            if (reads++ == failing) return false;
            package.copy(buffer, length, offset);
            return true;
        }, why);
        if (info) {
            CHECK(failing == reads && failing >= 4);
            break;
        }
        CHECK(why == "Couldn't read the package");
    }
}

TEST_MAIN
