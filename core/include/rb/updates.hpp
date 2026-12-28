// Updates of the app itself, on a PSP. See docs/updates.md.
#pragma once
#ifdef RB_PSP
#include "rb/files.hpp"

#include <functional>
#include <optional>
#include <string>

namespace rb {

// Where the app is, and the folder beside it that has the version from before an update until the new one has started.
struct UpdatePlace {
    std::string folder = {}, spare = {};
    bool fromSpare = false;  // that older version is the one that runs
    std::string program() const { return folder + "/EBOOT.PBP"; }
    std::string spare_program() const { return spare + "/EBOOT.PBP"; }
};
// program: the one that runs, such as "ms0:/PSP/GAME/ROMMBRIDGE/EBOOT.PBP". Empty when it isn't where the PSP's menu has its programs.
std::optional<UpdatePlace> update_place(Files&, const std::string& program);

// Whether a PC may have the memory stick. Unknown: the PSP doesn't say.
enum class UsbNow { Off, On, Unknown };

struct Updates {
    std::string url = {}, channel = {}, key = {};  // from the build, see tools/update_config.sh. Without them there are no updates
    UpdatePlace place = {};
    std::function<bool()> batteryLow = {};  // called by the main and the Downloads thread
    // Called by the main, the Jobs and the Downloads thread, before each step that changes something on the stick: it has to be quick, and must not throw.
    std::function<UsbNow()> usb = {};
};

}  // namespace rb
#endif
