// Versions come out of packages and can be anything, so their numbers are compared as texts: no size is too large.
#include "rb/install_order.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>

namespace rb {
namespace {

// Takes the first part off the version: its number without leading zeros, so that 0 is empty.
std::string_view next_number(std::string_view& version) {
    const size_t dot = version.find('.');
    std::string_view part = version.substr(0, dot);
    version.remove_prefix(dot == version.npos ? version.size() : dot + 1);
    if (part.find_first_not_of("0123456789") != part.npos) return {};
    part.remove_prefix(std::min(part.find_first_not_of('0'), part.size()));
    return part;
}

// What the console has of one title, with the steps so far.
struct Title {
    bool installed = false;
    std::string version;
    std::set<std::string> addOns;
};

// Why the package can't or needn't be installed; null when it is to be.
const char* why_not(const PackageInfo& package, const Title& title, PackageFor console) {
    const char* const already = "Already installed";
    if (package.kind == PackageKind::Other) return "This kind of package can't be installed";
    // A PS5 also installs a PS4's.
    if (package.console == PackageFor::Ps5 && console == PackageFor::Ps4) return "This is a PS5 package";
    if (package.kind != PackageKind::Game && !title.installed) return "Install the game first";
    if (package.kind == PackageKind::AddOn) return title.addOns.contains(package.contentId) ? already : nullptr;
    if (!title.installed) return nullptr;
    const int newer = compare_versions(package.version, title.version);
    if (package.kind == PackageKind::Update) return newer <= 0 ? already : nullptr;
    if (newer < 0) return "A newer version is installed. Delete it first to go back";
    return newer == 0 ? already : nullptr;
}

// A firmware's first two bytes are its version, in hex digits that read as decimal: 0x12508000 is 12.50.
std::string firmware_warning(uint32_t firmware) {
    char version[8];
    std::snprintf(version, sizeof version, "%x.%02x", static_cast<unsigned>(firmware >> 24),
                  static_cast<unsigned>(firmware >> 16 & 0xff));
    return std::string("Made for system software ") + version + " or newer. It may not start";
}

}  // namespace

int compare_versions(std::string_view first, std::string_view second) {
    while (!first.empty() || !second.empty()) {
        const std::string_view a = next_number(first), b = next_number(second);
        // The longer number is the larger one.
        if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
        if (const int order = a.compare(b)) return order;
    }
    return 0;
}

std::vector<size_t> ticked_at_first(const std::vector<Candidate>& candidates) {
    std::map<std::string_view, size_t> newest;  // the update of each title id
    for (size_t i = 0; i < candidates.size(); ++i) {
        const PackageInfo& package = candidates[i].package;
        if (package.kind != PackageKind::Update) continue;
        const auto [at, first] = newest.try_emplace(package.titleId, i);
        if (!first && compare_versions(package.version, candidates[at->second].package.version) > 0) at->second = i;
    }
    std::vector<size_t> ticked;
    for (size_t i = 0; i < candidates.size(); ++i) {
        const PackageInfo& package = candidates[i].package;
        if (package.kind == PackageKind::Game || package.kind == PackageKind::AddOn ||
            (package.kind == PackageKind::Update && newest.at(package.titleId) == i)) {
            ticked.push_back(i);
        }
    }
    return ticked;
}

InstallOrder install_order(std::vector<Candidate> chosen, const std::vector<InstalledGame>& installed, PackageFor console,
                           uint32_t firmware) {
    std::map<std::string, Title> titles;
    for (const InstalledGame& game : installed) {
        titles[game.titleId] = {true, game.version, {game.addOns.begin(), game.addOns.end()}};
    }
    // The titles in the order chosen; in each the games, the updates from the oldest, and the add-ons.
    std::map<std::string, size_t> place;
    for (const Candidate& each : chosen) place.try_emplace(each.package.titleId, place.size());
    std::stable_sort(chosen.begin(), chosen.end(), [&](const Candidate& a, const Candidate& b) {
        const size_t first = place.at(a.package.titleId), second = place.at(b.package.titleId);
        if (first != second) return first < second;
        if (a.package.kind != b.package.kind) return a.package.kind < b.package.kind;
        return a.package.kind == PackageKind::Update && compare_versions(a.package.version, b.package.version) < 0;
    });

    InstallOrder order;
    for (Candidate& each : chosen) {
        const PackageInfo& package = each.package;
        Title& title = titles[package.titleId];
        if (const char* why = why_not(package, title, console)) {
            order.left.emplace_back(std::move(each), why);
            continue;
        }
        if (package.kind == PackageKind::AddOn) {
            title.addOns.insert(package.contentId);
        } else {
            title.installed = true;
            title.version = package.version;
        }
        // A PS4 package's firmware says nothing about a PS5's.
        if (firmware != 0 && package.console == console && package.firmware >> 16 > firmware >> 16) {
            order.warned.emplace_back(each, firmware_warning(package.firmware));
        }
        order.steps.push_back(std::move(each));
    }
    return order;
}

}  // namespace rb
