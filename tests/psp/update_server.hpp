// An update server for a PSP in memory, for app_updates_test.cpp and pages.hpp.
#pragma once
#include "../update_tools.hpp"
#include "app_tools_psp.hpp"

inline const std::string ownFolder = "ms0:/PSP/GAME/ROMMBRIDGE", ownProgram = ownFolder + "/EBOOT.PBP", oldFolder = ownFolder + "-SPARE";
inline const std::string oldNote = ownFolder + "/data/old-version.txt";

struct UpdateServer {
    Psp& psp;
    const std::string before = an_eboot("MG") + "before", after = an_eboot("MG") + "after" + bytes(90'000, 1);
    bool batteryLow = false;
    rb::UsbNow usb = rb::UsbNow::Off;

    // Before the app is made.
    explicit UpdateServer(Psp& of) : psp(of) {
        psp.put(ownProgram, before);
        psp.startsGames = true;
        psp.updates = {.url = "https://updates.example.invalid/rommbridge", .channel = "stable", .key = Signer().key(), .place = {ownFolder, oldFolder, false},
                       .batteryLow = [this] { return batteryLow; }, .usb = [this] { return usb; }};
    }
    void publish(const std::string& version, const std::string& notes) {
        const rb::updates::Feed feed{.base = psp.updates.url, .channel = psp.updates.channel, .key = psp.updates.key, .current = "0.1"};
        Release release(feed, version, after);
        release.with("notes", in_quotes(notes));
        psp.site.replies["/stable/psp.json"] = {200, release.envelope()};
        psp.downloads.served[feed.base + "/stable/" + version + "/" + feed.filename(version)] = {after};
    }
    int asked() const { return psp.site.count("updates.example.invalid"); }
};
