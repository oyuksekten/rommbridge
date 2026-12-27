#include "game_page.hpp"

#ifdef RB_PSP
#include "app_text.hpp"
#include "play.hpp"
#include "rb/batch.hpp"
#include "text.hpp"

namespace rb {

void game_page(const Game& game, const Placement& placed, const Item* queued, const Progress& progress, uint64_t bytesPerSecond, bool offered,
               bool plays, bool deleting, std::vector<Row>& rows, std::vector<GameRow>& gameRows) {
    const auto add = [&](Row row, GameRow::Kind kind, int file = 0) {
        rows.push_back(std::move(row));
        gameRows.push_back({kind, file});
    };
    const auto fact = [&](std::string text, Tone tone = Tone::Plain) {
        add({.text = std::move(text), .kind = RowKind::Fact, .tone = tone}, GameRow::Fact);
    };
    std::string folder;
    bool unpacks = false;
    if (!placed.files.empty()) {
        const Place& to = placed.files[0].second;
        unpacks = is_unpacked(to);
        folder = unpacks ? to.gameFolder : to.folder;
        if (same_text(to.name, "EBOOT.PBP")) folder.resize(folder.rfind('/'));  // without the game's own one
    }
    const auto where_it_goes = [&] { fact((unpacks ? "Unpacked into " : "Goes to ") + folder_text(folder)); };
    const auto how_to_start = [&] {
        std::optional<std::string_view> rest = placed.whenReady;
        while (rest && !rest->empty()) {
            const size_t end = rest->find(". ");
            const std::string_view one = rest->substr(0, end);
            if (plays && one.starts_with("Open")) fact(first_sentence(play_text(game.rom.platformSlug, !game.onThisPs3)));
            else if (plays && one.starts_with("Start")) fact("Or s" + first_sentence(one).substr(1));
            else if (one.starts_with("Open") || one.starts_with("Start")) fact(first_sentence(one));
            else fact(std::string(one) + (one.ends_with('.') ? "" : "."), Tone::Warning);
            rest = end == rest->npos ? std::nullopt : std::optional(rest->substr(end + 2));
        }
    };
    // Only the size of what was seen, or of the one file that RomM has of it. The question knows it exactly.
    const auto offer_to_delete = [&] {
        const uint64_t bytes = game.hereBytes > 0 ? game.hereBytes : placed.files.size() == 1 && !unpacks && !game.hereElsewhere ? placed.files[0].first.size : 0;
        add({.text = "Delete from this " RB_DEVICE, .detail = bytes > 0 ? size_text(bytes) : "", .kind = RowKind::Button}, GameRow::Delete);
    };
    if (plays) add({.text = "Play", .kind = RowKind::Button}, GameRow::Play);
    const bool asZip = !queued && game.hereAsZip && !game.onThisPs3;
    if (asZip) fact("Its zip is on this " RB_DEVICE, Tone::Good);
    if (asZip && game.zipDiffers) fact("It has another size than RomM's", Tone::Warning);
    if (deleting && !queued) {
        fact("Being deleted from this " RB_DEVICE);
    } else if (queued) {
        Row row = download_rows({*queued}, progress)[0];
        row.text = "In your downloads";
        add(std::move(row), GameRow::Queued);
        if (!folder.empty()) where_it_goes();
        how_to_start();
    } else if (!offered && !game.onThisPs3) {
        if (asZip) {
            how_to_start();
            offer_to_delete();
        } else {
            fact("Not on this " RB_DEVICE);
        }
    } else if (!game.downloadable && !game.onThisPs3) {
        fact(why_not(game.rom, placed), Tone::Warning);
        if (asZip) offer_to_delete();
    } else if (game.onThisPs3) {
        fact("On this " RB_DEVICE, Tone::Good);
        if (game.hereBytes > 0) fact(size_text(game.hereBytes) + " in " + folder_text(game.hereIn));
        else if (!folder.empty()) fact("In " + folder_text(folder));
        how_to_start();
        if (offered && game.downloadable && !game.hereElsewhere) add({.text = "Download again", .kind = RowKind::Button}, GameRow::Download);
        offer_to_delete();
    } else {
        fact(size_text(game.bytes) + ", " + about_time(game.bytes, bytesPerSecond));
        add({.text = "Download", .kind = RowKind::Button}, GameRow::Download);
        where_it_goes();
        how_to_start();
        if (asZip) offer_to_delete();
    }
    if (placed.files.size() > 1)
        for (const auto& [file, to] : placed.files) add({to.name, size_text(file.size)}, GameRow::File, file.id);
    // One reason is said already when nothing can be downloaded.
    if (!placed.files.empty() || placed.refused.size() > 1)
        for (const auto& [file, why] : placed.refused) add({file.name, why}, GameRow::File, file.id);
}

}  // namespace rb
#endif
