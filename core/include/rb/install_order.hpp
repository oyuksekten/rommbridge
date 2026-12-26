// Which of the chosen packages the console installs, and in which order: a game, then its updates, then its add-ons.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "package.hpp"
#include "romm.hpp"

namespace rb {

// A package the player chose, and the file it is in RomM.
struct Candidate {
    int rom;
    RomFile file;
    PackageInfo package;
};
// version: with its update. addOns: content ids.
struct InstalledGame {
    std::string titleId, version;
    std::vector<std::string> addOns;
};
struct InstallOrder {
    std::vector<Candidate> steps;
    std::vector<std::pair<Candidate, std::string>> left;    // with the reason to show
    std::vector<std::pair<Candidate, std::string>> warned;  // these are in steps too
};
// Negative, 0 or positive. Compares the numbers between the dots, of any length. A missing part is 0, and so is one that
// has anything but digits in it.
int compare_versions(std::string_view, std::string_view);
// The indexes to tick at first: games, add-ons, and only the newest update of each title id.
std::vector<size_t> ticked_at_first(const std::vector<Candidate>&);
// Each package is judged against what is installed and the steps before it. firmware: the console's own, as in PackageInfo;
// 0 when unknown.
InstallOrder install_order(std::vector<Candidate> chosen, const std::vector<InstalledGame>&, PackageFor console, uint32_t firmware);

}  // namespace rb
