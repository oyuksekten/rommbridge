// A memory stick with the app on it and an update on its way, for update_files_test.cpp and updater_test.cpp.
#pragma once
#include "../../core/source/update_files.hpp"
#include "../update_tools.hpp"
#include "games.hpp"
#include "stick_files.hpp"

#include <optional>
#include <utility>
#include <vector>

using rb::UpdateEnd;
using rb::UpdateFiles;
using rb::UpdatePlace;

inline const std::string gameMenu = "ms0:/PSP/GAME/", appFolder = gameMenu + "ROMMBRIDGE", spareFolder = appFolder + "-SPARE";
// Says that an update has made the other folder.
inline const std::string spareNote = appFolder + "/data/old-version.txt";
inline const std::string appProgram = appFolder + "/EBOOT.PBP", spareProgram = spareFolder + "/EBOOT.PBP";

// Programs as the PSP's menu takes them. The names are only to tell them apart.
inline std::string a_program(const std::string& name, size_t size) {
    std::string file = an_eboot("MG", "", "RomMBridge") + name;
    return file + bytes(size - file.size(), static_cast<int>(name.size()));
}
inline const std::string oldProgram = a_program("old", 70'000), newProgram = a_program("newer", 80'000);

inline rb::updates::Feed a_feed() {
    return {.base = "https://updates.example.invalid/rommbridge", .channel = "stable", .key = Signer().key(), .current = "0.1"};
}

struct Stick : Psp {
    const Release release{a_feed(), "0.2.0", newProgram};
    rb::updates::Offer offer;
    FakeHttp http;
    const std::vector<std::pair<std::string, std::string>> data = {
        {appFolder + "/data/account.txt", "made up"}, {appFolder + "/data/lists/1.tsv", bytes(500, 3)}, {appFolder + "/assets/roots.pem", "roots"}};

    Stick() {
        CHECK(review(release.feed, release.envelope(), offer) == rb::updates::Check::Available);
        for (const auto& [path, content] : data) disk.put(path, content);
        disk.put(appProgram, oldProgram);
        http.chunk = 5000;
        http.served[offer.url] = {newProgram};
    }
    // The version from before an update, as an update leaves it.
    void put_spare(const std::string& program = oldProgram) {
        disk.put(spareNote, "made up");
        disk.put(spareProgram, program);
    }
    // Puts another stick in. It has the app too, but nothing of an update.
    void other_stick_with_the_app() {
        disk.exchange("with the app");
        disk.put(appProgram, oldProgram);
        disk.put(appFolder + "/data/account.txt", "another one");
    }
    bool data_is_untouched() const {
        return std::ranges::all_of(data, [&](const auto& file) { return disk.content(file.first) == file.second; });
    }
    static bool whole(const std::string& program) { return program == oldProgram || program == newProgram; }
    // What the PSP's menu can start now. The app's own folder first.
    std::optional<std::string> to_start() const {
        for (const std::string& path : {appProgram, spareProgram})
            if (whole(disk.content(path))) return path;
        return {};
    }
    // No name that the menu shows has a damaged program.
    bool names_are_right() const {
        for (const std::string& path : {appProgram, spareProgram})
            if (disk.has(path) && !whole(disk.content(path))) return false;
        return true;
    }
    std::vector<std::string> in(const std::string& folder) const {
        std::vector<std::string> names;
        if (disk.has(folder))
            for (const auto& entry : std::filesystem::directory_iterator(disk.real(folder))) names.push_back(entry.path().filename());
        std::ranges::sort(names);
        return names;
    }
    // Nothing is left of an update but its program.
    bool clean() const { return in(appFolder) == std::vector<std::string>{"EBOOT.PBP", "assets", "data"} && !disk.has(spareFolder) && !disk.has(spareNote); }
};
