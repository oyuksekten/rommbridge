#ifdef RB_PSP
#include "update_files.hpp"

#include "place_names.hpp"
#include "rb/console.hpp"
#include "sfo.hpp"
#include "text.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace rb {
namespace {

constexpr std::string_view programName = "/EBOOT.PBP", spareEnding = "-SPARE", noteName = "/data/old-version.txt",
                           noteText = "An update of RomMBridge has made the folder with -SPARE in its name, and deletes it again.\n";
constexpr size_t pieceBytes = 32 << 10;

bool ends_with(std::string_view text, std::string_view ending) {
    return text.size() >= ending.size() && same_text(text.substr(text.size() - ending.size()), ending);
}
int percent_of(uint64_t done, uint64_t total) { return total == 0 ? 0 : static_cast<int>(done * 100 / total); }

}  // namespace

std::optional<UpdatePlace> update_place(Files& files, const std::string& program) {
    constexpr std::string_view menu = "/psp/game/";
    if (!ends_with(program, programName)) return {};
    std::string folder = program.substr(0, program.size() - programName.size());
    const size_t at = lower(folder).find(menu);
    if (at == folder.npos || folder.size() == at + menu.size()) return {};
    if (ends_with(folder, spareEnding)) {
        std::string main = folder.substr(0, folder.size() - spareEnding.size());
        // The player's own copy of a folder can have such a name too.
        if (files.exists(main + std::string(noteName)) && !files.exists(folder + "/data")) return UpdatePlace{std::move(main), std::move(folder), true};
        return {};
    }
    std::string spare = folder + std::string(spareEnding);
    return UpdatePlace{std::move(folder), std::move(spare), false};
}

Spare spare_at(Files& files, const UpdatePlace& place) {
    std::vector<std::string> names;
    const FileResult found = files.list(place.spare, names);
    if (found == FileResult::Missing) return Spare::None;
    uint64_t bytes = 0;
    const FileResult note = files.size(place.folder + std::string(noteName), bytes);
    if (found == FileResult::Failed || note == FileResult::Failed) return Spare::Unknown;
    const bool ours = std::ranges::all_of(names, [](const std::string& name) { return same_text(name, "EBOOT.PBP") || same_text(name, "EBOOT.PBP.update-part"); });
    return note == FileResult::Ok && ours ? Spare::Ours : Spare::Taken;
}
std::optional<bool> is_this_app(Files& files, std::string_view folder) {
    // Also without updates: the data is always in the app's own folder.
    const std::string own = data_folder().substr(0, data_folder().rfind('/'));
    if (same_name(folder, own)) return true;
    if (same_name(folder, own + std::string(spareEnding))) {
        const Spare found = spare_at(files, {own, std::string(folder)});
        return found == Spare::Unknown ? std::nullopt : std::optional(found == Spare::Ours);
    }
    return lower(folder.substr(folder.rfind('/') + 1)).contains("rommbridge");
}

bool UpdateFiles::is_there(const std::string& path) {
    uint64_t bytes = 0;
    return files_.size(path, bytes) == FileResult::Ok && bytes > 0;
}

// Adds a file to `package`, and to the end of `copy` when that is given.
FileResult UpdateFiles::hash(const std::string& path, updates::Package& package, const Go& go, const Progress& progress, const std::string& copy) {
    uint64_t total = 0;
    if (const FileResult found = files_.size(path, total); found != FileResult::Ok) return found;
    std::string piece(pieceBytes, '\0');
    for (uint64_t at = 0; at < total;) {
        size_t got = 0;
        if (!go()) return FileResult::Failed;
        if (files_.read(path, at, piece.data(), piece.size(), got) != FileResult::Ok || got == 0) return FileResult::Failed;
        package.add(piece.data(), got);
        if (!copy.empty() && !(may_write() && files_.append(copy, std::string_view(piece.data(), got)))) return FileResult::Failed;
        at += got;
        if (progress) progress(percent_of(at, total));
    }
    return package.size() == total ? FileResult::Ok : FileResult::Failed;
}
bool UpdateFiles::same_on_drive(const std::string& path, const updates::Package& expected, const Go& go) {
    updates::Package there;
    return hash(path, there, go) == FileResult::Ok && there.size() == expected.size() && there.digest() == expected.digest();
}

// That of a homebrew program, as the PSP's menu starts it.
std::optional<bool> UpdateFiles::is_a_program(const std::string& path) {
    std::string start(pbpStartBytes, '\0');
    size_t got = 0;
    if (const FileResult found = files_.read(path, 0, start.data(), start.size(), got); found != FileResult::Ok)
        return found == FileResult::Missing ? std::optional(false) : std::nullopt;
    start.resize(got);
    const std::optional<Sfo> sfo = read_sfo(start);
    return sfo && sfo->category == "MG";
}

UpdateEnd UpdateFiles::load(Http& http, const updates::Feed& feed, const updates::Offer& offer, const Go& go, const Progress& progress) {
    uint64_t old = 0;
    if (!place_.fromSpare) {
        // The program that runs is in the app's folder, so an older copy isn't needed.
        const Spare found = spare();
        if (found == Spare::Taken) return UpdateEnd::SpareTaken;
        if (found == Spare::Unknown || files_.size(place_.program(), old) != FileResult::Ok || !remove_spare()) return UpdateEnd::Drive;
    }
    if (!remove(part()) || !remove(next()) || !remove(this->old())) return UpdateEnd::Drive;
    uint64_t free = 0;
    if (files_.free_bytes(place_.folder, free) != FileResult::Ok) return UpdateEnd::Drive;
    if (free < offer.size + old + spareRoom) return UpdateEnd::NoRoom;

    updates::Package came;
    const FetchEnd end = http.fetch({.url = offer.url, .bearer = "", .expectedSize = offer.size, .keepGoing = go}, [&](const char* data, size_t size) {
        came.add(data, size);
        progress(percent_of(came.size(), offer.size));
        return may_write() && files_.append(part(), std::string_view(data, size));
    });
    const auto stop = [&](UpdateEnd why) {
        remove(part());
        return go() ? why : UpdateEnd::Stopped;
    };
    switch (end) {
        case FetchEnd::Complete: break;
        case FetchEnd::Stopped: return stop(UpdateEnd::Stopped);
        case FetchEnd::Offline: return stop(UpdateEnd::Offline);
        case FetchEnd::BadCertificate: return stop(UpdateEnd::BadCertificate);
        case FetchEnd::SinkFailed: return stop(UpdateEnd::Drive);
        case FetchEnd::Changed: return stop(UpdateEnd::BadReply);  // another size
        default: return stop(UpdateEnd::BadAnswer);
    }
    if (!came.is(feed, offer)) return stop(UpdateEnd::BadReply);
    if (!may_write() || !files_.flush(part()) || !same_on_drive(part(), came, go)) return stop(UpdateEnd::Drive);
    const std::optional<bool> starts = is_a_program(part());
    if (!starts.value_or(true)) return stop(UpdateEnd::BadReply);
    if (!starts || !rename(part(), next())) return stop(UpdateEnd::Drive);
    return UpdateEnd::Done;
}

Spare UpdateFiles::spare() {
    return may_write() ? spare_at(files_, place_) : Spare::Unknown;  // a look can already change something, see PspFiles::settle
}
// Only for None and Ours. The note goes last, so whatever is left of the folder is still known.
bool UpdateFiles::remove_spare() {
    const std::string program = place_.spare_program(), half = half_of(program);
    if (!remove(half)) return false;
    uint64_t bytes = 0;
    const FileResult there = files_.size(program, bytes);
    if (there == FileResult::Failed || (there == FileResult::Ok && !(rename(program, half) && remove(half)))) return false;
    return may_write() && files_.remove_folder(place_.spare) && remove(place_.folder + std::string(noteName));
}

UpdateEnd UpdateFiles::copy(const std::string& from, const std::string& to, const Go& go, const Progress& progress) {
    const std::string half = half_of(to);
    const auto stop = [&] {
        remove(half);
        return go() ? UpdateEnd::Drive : UpdateEnd::Stopped;
    };
    if (!remove(half)) return UpdateEnd::Drive;
    updates::Package source;
    if (hash(from, source, go, progress, half) != FileResult::Ok || source.size() == 0) return stop();
    if (!may_write() || !files_.flush(half) || !same_on_drive(half, source, go) || !rename(half, to)) return stop();
    return UpdateEnd::Done;
}

UpdateEnd UpdateFiles::keep_old(const Go& go, const Progress& progress) {
    // The older version runs from there, so it is whole.
    if (place_.fromSpare) return UpdateEnd::Done;
    if (!is_a_program(place_.program()).value_or(false)) return UpdateEnd::Drive;
    // Looked at again: the download took a while.
    const Spare found = spare();
    if (found == Spare::Taken) return UpdateEnd::SpareTaken;
    if (found == Spare::Unknown || !may_write() || !files_.write_atomic(place_.folder + std::string(noteName), noteText)) return UpdateEnd::Drive;
    return copy(place_.program(), place_.spare_program(), go, progress);
}

UpdateEnd UpdateFiles::swap(const updates::Offer& offer) {
    uint64_t size = 0;
    if (files_.size(next(), size) != FileResult::Ok || size != offer.size) return UpdateEnd::Drive;
    if (!place_.fromSpare) {
        uint64_t old = 0, copied = 0;
        if (files_.size(place_.program(), old) != FileResult::Ok || files_.size(place_.spare_program(), copied) != FileResult::Ok || old != copied)
            return UpdateEnd::Drive;
    }
    return finish(offer);
}

UpdateEnd UpdateFiles::finish(const updates::Offer& offer) {
    if (!may_write()) return UpdateEnd::Unfinished;
    uint64_t size = 0, fresh = 0;
    const FileResult program = files_.size(place_.program(), size), ready = files_.size(next(), fresh);
    // Another stick can be there now, even one that has this app too.
    if (program == FileResult::Failed || ready == FileResult::Failed || !is_there(place_.spare_program())) return UpdateEnd::Unfinished;
    if (ready == FileResult::Ok) {
        if (fresh != offer.size) return UpdateEnd::Unfinished;
        if (program == FileResult::Ok && !(remove(old()) && rename(place_.program(), old()))) return UpdateEnd::Unfinished;
        if (!rename(next(), place_.program())) return UpdateEnd::Unfinished;
    } else if (program != FileResult::Ok || size != offer.size) {
        return UpdateEnd::Unfinished;
    }
    remove(old());  // else the new version does it, see tidy
    return UpdateEnd::Done;
}

bool UpdateFiles::tidy() {
    if (place_.fromSpare || !may_write() || !is_there(place_.program())) return false;
    if (!remove(part()) || !remove(next()) || !remove(old())) return false;
    const Spare found = spare();
    return found == Spare::Taken || (found != Spare::Unknown && remove_spare());
}

UpdateFiles::Found UpdateFiles::restore(const Go& go, const Go& begins) {
    if (!place_.fromSpare) return Found::Program;
    if (!go() || !may_write()) return Found::Unknown;
    uint64_t bytes = 0;
    const FileResult there = files_.size(place_.program(), bytes), ready = files_.size(next(), bytes);
    if (there == FileResult::Failed || ready == FileResult::Failed) return Found::Unknown;
    if (there == FileResult::Ok) {
        const std::optional<bool> starts = is_a_program(place_.program());
        if (!starts) return Found::Unknown;
        if (*starts) return ready == FileResult::Ok ? Found::Same : Found::Program;
    }
    if (begins && !begins()) return Found::Unknown;
    if (there == FileResult::Ok) {
        if (!remove(old()) || !rename(place_.program(), old())) return Found::Unknown;
    }
    // Only a checked program ever got this name.
    const std::optional<bool> fresh = is_a_program(next());
    if (!fresh || !go()) return Found::Unknown;
    const bool finished = *fresh ? rename(next(), place_.program()) : copy(place_.spare_program(), place_.program(), go, {}) == UpdateEnd::Done;
    if (!finished) return Found::Unknown;
    remove(old());  // else tidy does it
    return Found::Restored;
}

}  // namespace rb
#endif
