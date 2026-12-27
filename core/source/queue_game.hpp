// A game whose page is opened from Downloads on a PSP: what the queue knows of it, and why the page doesn't say more.
#pragma once
#ifdef RB_PSP
#include "rb/queue.hpp"
#include "rb/romm.hpp"

#include <string>
#include <string_view>

namespace rb {

// After a restart the queue has only a part of what RomM said: the files are those that it downloads. The id of an EBOOT is in the
// name of its folder.
Rom rom_of(const Item&);
// The ids that were read from the game's files. RomM doesn't give them.
void keep_disc_ids(const Rom& known, Rom& fresh);

// What the server has said about it.
struct ServerSays {
    enum Stage { Asking, Here, Gone, OtherServer, NoAnswer } stage = Asking;
    Api api = Api::Ok;   // with NoAnswer: why
    bool saved = false;  // the page has what the saved lists know
    // Only an answer without the game means that nobody can download it any more.
    bool offered() const { return stage != Gone && stage != OtherServer; }
};
// Why the page doesn't say all, or an empty text. origin: of the game's server.
std::string missing_text(const ServerSays&, std::string_view origin);

}  // namespace rb
#endif
