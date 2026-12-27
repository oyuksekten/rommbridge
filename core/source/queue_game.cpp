#include "queue_game.hpp"

#ifdef RB_PSP
#include "app_text.hpp"
#include "place_names.hpp"
#include "rb/identity.hpp"

#include <algorithm>

namespace rb {

Rom rom_of(const Item& item) {
    Rom rom = item.rom;
    if (!rom.files.empty()) return rom;
    for (const auto& [file, to] : item.place.files) rom.files.push_back(file);
    if (rom.files.empty()) return rom;
    const Place& to = item.place.files[0].second;
    const std::string& folder = is_unpacked(to) ? to.gameFolder : to.folder;
    const std::string own = folder.substr(folder.rfind('/') + 1);
    if (same_text(to.name, "EBOOT.PBP")) {
        if (rom.fsName.empty()) rom.fsName = own;
        if (rom.files[0].discId.empty() && is_disc_id(own)) rom.files[0].discId = own;
    } else if (rom.consoleFolder.empty() && folder.ends_with("/ROMs/" + own)) {
        rom.consoleFolder = own;
    }
    return rom;
}

void keep_disc_ids(const Rom& known, Rom& fresh) {
    for (RomFile& file : fresh.files) {
        const auto same = std::ranges::find(known.files, file.id, &RomFile::id);
        if (file.discId.empty() && same != known.files.end()) file.discId = same->discId;
    }
}

std::string missing_text(const ServerSays& says, std::string_view origin) {
    std::string why;
    switch (says.stage) {
        case ServerSays::Asking: return "Asking the server about this game";
        case ServerSays::Here: return "";
        case ServerSays::Gone: return "This game is no longer on the server.";
        case ServerSays::OtherServer: return "This game is from another server.";
        case ServerSays::NoAnswer: break;
    }
    switch (says.api) {
        case Api::Offline: why = "The server can't be reached."; break;
        case Api::Busy: why = "The server is busy."; break;
        case Api::BadCertificate: why = certificate_text(origin); break;
        case Api::NoMemory: return outOfMemory;
        default: why = "The server's answer can't be used."; break;
    }
    if (!why.ends_with('.')) why += '.';
    return why + (says.saved ? " This is from the saved list." : " Some details are missing.");
}

}  // namespace rb
#endif
