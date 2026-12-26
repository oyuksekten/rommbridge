// Which chosen packages are installed, and in which order.
#include "check.hpp"
#include "rb/install_order.hpp"

using rb::Candidate;
using rb::InstalledGame;
using rb::InstallOrder;
using rb::PackageFor;
using rb::PackageKind;

namespace {

using Names = std::vector<std::string>;
using Reasons = std::vector<std::pair<std::string, std::string>>;  // name and reason

const char* const gameFirst = "Install the game first";
const char* const already = "Already installed";
const char* const newer = "A newer version is installed. Delete it first to go back";
const char* const ps5Package = "This is a PS5 package";
const char* const otherKind = "This kind of package can't be installed";

const std::string one = "CUSA00001", two = "CUSA00002";

// The name stands for the package in what comes out: it is its content id.
Candidate a(const std::string& name, PackageKind kind, const std::string& titleId, const std::string& version = "01.00") {
    Candidate candidate{};
    candidate.rom = 1;
    candidate.package.console = PackageFor::Ps4;
    candidate.package.kind = kind;
    candidate.package.contentId = name;
    candidate.package.titleId = titleId;
    candidate.package.version = version;
    return candidate;
}
Candidate game(const std::string& name, const std::string& version = "01.00", const std::string& titleId = one) {
    return a(name, PackageKind::Game, titleId, version);
}
Candidate update(const std::string& name, const std::string& version, const std::string& titleId = one) {
    return a(name, PackageKind::Update, titleId, version);
}
Candidate addOn(const std::string& name, const std::string& titleId = one) { return a(name, PackageKind::AddOn, titleId, ""); }
Candidate ps5(Candidate candidate) {
    candidate.package.console = PackageFor::Ps5;
    return candidate;
}
Candidate needing(uint32_t firmware, Candidate candidate) {
    candidate.package.firmware = firmware;
    return candidate;
}

Names steps(const InstallOrder& order) {
    Names names;
    for (const Candidate& each : order.steps) names.push_back(each.package.contentId);
    return names;
}
Reasons reasons(const std::vector<std::pair<Candidate, std::string>>& list) {
    Reasons found;
    for (const auto& [candidate, reason] : list) found.emplace_back(candidate.package.contentId, reason);
    return found;
}
InstallOrder on_ps4(std::vector<Candidate> chosen, const std::vector<InstalledGame>& installed = {}) {
    return rb::install_order(std::move(chosen), installed, PackageFor::Ps4, 0);
}

}  // namespace

TEST(game_then_update_then_add_ons_for_each_title_in_the_order_chosen) {
    const InstallOrder order = on_ps4({addOn("add two", two), update("update one", "01.01"), game("game two", "01.00", two),
                                       addOn("first add-on"), update("update two", "01.01", two), game("game one"),
                                       addOn("second add-on")});
    CHECK(steps(order) == Names{"game two", "update two", "add two", "game one", "update one", "first add-on", "second add-on"});
    CHECK(order.left.empty() && order.warned.empty());
}

TEST(what_comes_out_is_what_went_in) {
    Candidate chosen = game("game");
    chosen.rom = 7;
    chosen.file.id = 9;
    chosen.file.name = "a.pkg";
    const InstallOrder order = on_ps4({chosen});
    CHECK(order.steps.size() == 1 && order.steps[0].rom == 7 && order.steps[0].file.id == 9 && order.steps[0].file.name == "a.pkg");
}

TEST(several_updates_go_oldest_first) {
    const InstallOrder order = on_ps4({update("ten", "01.10"), update("nine", "01.9"), game("game"), update("two", "01.02")});
    CHECK(steps(order) == Names{"game", "two", "nine", "ten"});
    CHECK(order.left.empty());
}

TEST(versions_are_numbers_between_dots) {
    CHECK(rb::compare_versions("01.10", "01.9") > 0);
    CHECK(rb::compare_versions("01.9", "01.10") < 0);
    CHECK(rb::compare_versions("1.4", "01.04") == 0);
    CHECK(rb::compare_versions("01.004.003", "01.004.002") > 0);
    CHECK(rb::compare_versions("01.004", "01.004.000") == 0);
    CHECK(rb::compare_versions("01.004", "01.004.001") < 0);
    CHECK(rb::compare_versions("", "0.0") == 0);
    CHECK(rb::compare_versions("..1", "0.0.1") == 0);
    CHECK(rb::compare_versions("1.", "1") == 0);
}

TEST(versions_that_make_no_sense) {
    const std::string huge(100, '9');
    CHECK(rb::compare_versions(huge, "1") > 0);
    CHECK(rb::compare_versions(huge, huge + "0") < 0);
    CHECK(rb::compare_versions("18446744073709551616", "18446744073709551615") > 0);
    CHECK(rb::compare_versions("000" + huge, huge) == 0);
    // A part that isn't a number is 0.
    CHECK(rb::compare_versions("1.x", "1.0") == 0);
    CHECK(rb::compare_versions("2b.5", "0.5") == 0);
    CHECK(rb::compare_versions("-1", "0") == 0);
    CHECK(rb::compare_versions("abc", "0.1") < 0);
}

TEST(an_update_or_add_on_needs_its_game) {
    const InstallOrder order = on_ps4({update("update", "01.01"), addOn("add-on"), game("other game", "01.00", two)});
    CHECK(steps(order) == Names{"other game"});
    CHECK(reasons(order.left) == Reasons{{"update", gameFirst}, {"add-on", gameFirst}});
    const InstallOrder installed = on_ps4({update("update", "01.01"), addOn("add-on")}, {{one, "01.00", {}}});
    CHECK(steps(installed) == Names{"update", "add-on"});
    CHECK(installed.left.empty());
}

TEST(a_game_that_is_left_is_no_game_for_the_rest) {
    const InstallOrder order = on_ps4({ps5(game("game")), update("update", "01.01"), addOn("add-on")});
    CHECK(order.steps.empty());
    CHECK(reasons(order.left) == Reasons{{"game", ps5Package}, {"update", gameFirst}, {"add-on", gameFirst}});
}

TEST(what_is_installed_already) {
    const std::vector<InstalledGame> installed = {{one, "01.05", {"old add-on"}}};
    const InstallOrder order = on_ps4({game("same game", "1.5"), update("same", "01.05"), update("older", "01.04"),
                                       update("newer", "01.06"), addOn("old add-on"), addOn("new add-on")}, installed);
    CHECK(steps(order) == Names{"newer", "new add-on"});
    CHECK(reasons(order.left) ==
          Reasons{{"same game", already}, {"older", already}, {"same", already}, {"old add-on", already}});
}

TEST(a_game_older_than_the_installed_one) {
    const InstallOrder order = on_ps4({game("game", "01.00"), addOn("add-on")}, {{one, "01.05", {}}});
    CHECK(steps(order) == Names{"add-on"});
    CHECK(reasons(order.left) == Reasons{{"game", newer}});
    CHECK(steps(on_ps4({game("game", "02.00")}, {{one, "01.05", {}}})) == Names{"game"});
}

TEST(each_package_is_judged_after_the_steps_before_it) {
    const InstallOrder twice = on_ps4({game("game"), game("game again"), addOn("add-on"), addOn("add-on")});
    CHECK(steps(twice) == Names{"game", "add-on"});
    CHECK(reasons(twice.left) == Reasons{{"game again", already}, {"add-on", already}});
    const InstallOrder contained = on_ps4({update("contained", "01.02"), game("game", "01.02")});
    CHECK(steps(contained) == Names{"game"});
    CHECK(reasons(contained.left) == Reasons{{"contained", already}});
    const InstallOrder updates = on_ps4({game("game"), update("first", "01.01"), update("second", "1.1")});
    CHECK(steps(updates) == Names{"game", "first"});
    CHECK(reasons(updates.left) == Reasons{{"second", already}});
}

TEST(games_of_one_title_are_judged_in_the_order_chosen) {
    const InstallOrder down = on_ps4({game("new", "02.00"), game("old", "01.00")});
    CHECK(steps(down) == Names{"new"});
    CHECK(reasons(down.left) == Reasons{{"old", newer}});
    CHECK(steps(on_ps4({game("old", "01.00"), game("new", "02.00")})) == Names{"old", "new"});
}

TEST(an_update_of_an_entry_of_its_own_joins_its_game) {
    Candidate patch = update("update", "01.01");
    patch.rom = 2;
    const InstallOrder order = on_ps4({patch, game("game")});
    CHECK(steps(order) == Names{"game", "update"});
}

TEST(the_console_a_package_is_for) {
    const InstallOrder order = on_ps4({ps5(game("game"))});
    CHECK(reasons(order.left) == Reasons{{"game", ps5Package}});
    const InstallOrder both = rb::install_order({game("old"), ps5(game("new", "01.00", two))}, {}, PackageFor::Ps5, 0);
    CHECK(steps(both) == Names{"old", "new"});
}

TEST(the_first_reason_that_fits) {
    const Candidate other = a("other", PackageKind::Other, one);
    CHECK(reasons(on_ps4({other}).left) == Reasons{{"other", otherKind}});
    CHECK(reasons(on_ps4({ps5(other)}).left) == Reasons{{"other", otherKind}});
    CHECK(reasons(on_ps4({other}, {{one, "09.00", {"other"}}}).left) == Reasons{{"other", otherKind}});
    // Wrong console before a missing game and before versions.
    CHECK(reasons(on_ps4({ps5(update("update", "01.01"))}).left) == Reasons{{"update", ps5Package}});
    CHECK(reasons(on_ps4({ps5(game("game"))}, {{one, "09.00", {}}}).left) == Reasons{{"game", ps5Package}});
    // A missing game before versions.
    CHECK(reasons(on_ps4({update("update", "")}).left) == Reasons{{"update", gameFirst}});
}

TEST(more_firmware_than_the_console_has) {
    const auto warned = [](uint32_t needed, uint32_t console, PackageFor kind = PackageFor::Ps4) {
        Candidate chosen = needing(needed, game("game"));
        chosen.package.console = kind;
        const InstallOrder order = rb::install_order({chosen}, {}, kind, console);
        CHECK(steps(order) == Names{"game"});
        return reasons(order.warned);
    };
    CHECK(warned(0x12508000, 0x12000000) == Reasons{{"game", "Made for system software 12.50 or newer. It may not start"}});
    CHECK(warned(0x09008000, 0x08520000) == Reasons{{"game", "Made for system software 9.00 or newer. It may not start"}});
    CHECK(warned(0x10010000, 0x10000000, PackageFor::Ps5) ==
          Reasons{{"game", "Made for system software 10.01 or newer. It may not start"}});
    // Only the version counts, not what is below it.
    CHECK(warned(0x12508000, 0x12500000).empty());
    CHECK(warned(0x11000000, 0x12500000).empty());
    CHECK(warned(0, 0x12500000).empty());
    CHECK(warned(0x12508000, 0).empty());
}

TEST(no_warning_for_a_ps4_package_on_a_ps5_or_for_what_is_left) {
    const InstallOrder order = rb::install_order({needing(0x12500000, game("game"))}, {}, PackageFor::Ps5, 0x04000000);
    CHECK(steps(order) == Names{"game"} && order.warned.empty());
    const InstallOrder left = rb::install_order({needing(0x12500000, update("update", "01.01"))}, {}, PackageFor::Ps4, 0x09000000);
    CHECK(left.warned.empty() && left.left.size() == 1);
}

TEST(firmware_is_only_compared_with_packages_for_the_same_console) {
    const std::vector<Candidate> chosen = {
        needing(0x12500000, game("ps4 game")), needing(0x12500000, update("ps4 update", "01.01")),
        needing(0x10010000, ps5(game("ps5 game", "01.00", two))), needing(0x09000000, ps5(update("ps5 update", "01.01", two)))};
    const InstallOrder onPs5 = rb::install_order(chosen, {}, PackageFor::Ps5, 0x10000000);
    CHECK(steps(onPs5) == Names{"ps4 game", "ps4 update", "ps5 game", "ps5 update"});
    CHECK(reasons(onPs5.warned) == Reasons{{"ps5 game", "Made for system software 10.01 or newer. It may not start"}});
    const InstallOrder onPs4 = rb::install_order(chosen, {}, PackageFor::Ps4, 0x09000000);
    const char* const old = "Made for system software 12.50 or newer. It may not start";
    CHECK(steps(onPs4) == Names{"ps4 game", "ps4 update"});
    CHECK(reasons(onPs4.warned) == Reasons{{"ps4 game", old}, {"ps4 update", old}});
}

TEST(what_is_ticked_at_first) {
    const std::vector<Candidate> chosen = {update("old", "01.01"), game("game"), a("other", PackageKind::Other, one),
                                           update("new", "01.10"), addOn("add-on"), update("as new", "1.10"),
                                           update("two's", "01.00", two), game("game again"), addOn("add-on two", two)};
    CHECK(rb::ticked_at_first(chosen) == std::vector<size_t>{1, 3, 4, 6, 7, 8});
    CHECK(rb::ticked_at_first({}).empty());
}

TEST_MAIN
