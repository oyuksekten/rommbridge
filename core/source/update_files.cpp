#ifdef RB_PSP
#include "update_files.hpp"

#include "sfo.hpp"
#include "text.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace rb {
namespace {

constexpr std::string_view programName = "/EBOOT.PBP", spareEnding = "-SPARE";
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
        // The player's own copy of a folder can have such a name too. That of an update has no data, and is beside the one that has.
        if (files.exists(main + "/data") && !files.exists(folder + "/data")) return UpdatePlace{std::move(main), std::move(folder), true};
        return {};
    }
    std::string spare = folder + std::string(spareEnding);
    return UpdatePlace{std::move(folder), std::move(spare), false};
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
        if (!copy.empty() && !files_.append(copy, std::string_view(piece.data(), got))) return FileResult::Failed;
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
bool UpdateFiles::is_a_program(const std::string& path) {
    std::string start(pbpStartBytes, '\0');
    size_t got = 0;
    if (files_.read(path, 0, start.data(), start.size(), got) != FileResult::Ok) return false;
    start.resize(got);
    const std::optional<Sfo> sfo = read_sfo(start);
    return sfo && sfo->category == "MG";
}

UpdateEnd UpdateFiles::load(Http& http, const updates::Feed& feed, const updates::Offer& offer, const Go& go, const Progress& progress) {
    uint64_t old = 0;
    if (!place_.fromSpare) {
        // The program that runs is in the app's folder, so an older copy isn't needed.
        if (!spare_is_ours()) return UpdateEnd::SpareTaken;
        if (files_.size(place_.program(), old) != FileResult::Ok || !remove_spare()) return UpdateEnd::Drive;
    }
    if (!files_.remove(part()) || !files_.remove(next())) return UpdateEnd::Drive;
    uint64_t free = 0;
    if (files_.free_bytes(place_.folder, free) != FileResult::Ok) return UpdateEnd::Drive;
    if (free < offer.size + old + spareRoom) return UpdateEnd::NoRoom;

    updates::Package came;
    const FetchEnd end = http.fetch({.url = offer.url, .bearer = "", .expectedSize = offer.size, .keepGoing = go}, [&](const char* data, size_t size) {
        came.add(data, size);
        progress(percent_of(came.size(), offer.size));
        return files_.append(part(), std::string_view(data, size));
    });
    const auto stop = [&](UpdateEnd why) {
        files_.remove(part());
        return go() ? why : UpdateEnd::Stopped;
    };
    switch (end) {
        case FetchEnd::Complete: break;
        case FetchEnd::Stopped: return stop(UpdateEnd::Stopped);
        case FetchEnd::Offline:
        case FetchEnd::ServerBusy: return stop(UpdateEnd::Offline);
        case FetchEnd::BadCertificate: return stop(UpdateEnd::BadCertificate);
        case FetchEnd::SinkFailed: return stop(UpdateEnd::Drive);
        default: return stop(UpdateEnd::BadReply);
    }
    if (!came.is(feed, offer)) return stop(UpdateEnd::BadReply);
    if (!files_.flush(part()) || !same_on_drive(part(), came, go)) return stop(UpdateEnd::Drive);
    if (!is_a_program(part())) return stop(UpdateEnd::BadReply);
    if (!files_.rename(part(), next())) return stop(UpdateEnd::Drive);
    return UpdateEnd::Done;
}

// The names in a folder that only updates write to.
bool UpdateFiles::spare_is_ours() {
    std::vector<std::string> names;
    if (files_.list(place_.spare, names) == FileResult::Failed) return false;
    return std::ranges::all_of(names, [](const std::string& name) { return same_text(name, "EBOOT.PBP") || same_text(name, "EBOOT.PBP.part"); });
}
bool UpdateFiles::remove_spare() {
    return files_.remove(place_.spare_program() + ".part") && files_.remove(place_.spare_program()) && files_.remove_folder(place_.spare);
}

UpdateEnd UpdateFiles::copy(const std::string& from, const std::string& to, const Go& go, const Progress& progress) {
    const std::string half = to + ".part";
    const auto stop = [&] {
        files_.remove(half);
        return go() ? UpdateEnd::Drive : UpdateEnd::Stopped;
    };
    if (!files_.remove(half)) return UpdateEnd::Drive;
    updates::Package source;
    if (hash(from, source, go, progress, half) != FileResult::Ok || source.size() == 0) return stop();
    if (!files_.flush(half) || !same_on_drive(half, source, go) || !files_.rename(half, to)) return stop();
    return UpdateEnd::Done;
}

UpdateEnd UpdateFiles::keep_old(const Go& go, const Progress& progress) {
    // The older version runs from there, so it is whole.
    if (place_.fromSpare) return UpdateEnd::Done;
    if (!is_a_program(place_.program())) return UpdateEnd::Drive;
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
    return finish();
}

UpdateEnd UpdateFiles::finish() {
    uint64_t bytes = 0;
    const FileResult old = files_.size(place_.program(), bytes), fresh = files_.size(next(), bytes);
    // The last try can have done more than it could say.
    if (old == FileResult::Ok && fresh == FileResult::Missing) return UpdateEnd::Done;
    // Also when another stick is there now.
    if (old == FileResult::Failed || fresh != FileResult::Ok || !is_there(place_.spare_program())) return UpdateEnd::Unfinished;
    if (old == FileResult::Ok && !files_.remove(place_.program())) return UpdateEnd::Unfinished;
    return files_.rename(next(), place_.program()) ? UpdateEnd::Done : UpdateEnd::Unfinished;
}

bool UpdateFiles::tidy() {
    if (place_.fromSpare || !is_there(place_.program())) return false;
    if (!files_.remove(part()) || !files_.remove(next())) return false;
    return !spare_is_ours() || remove_spare();
}

UpdateFiles::Found UpdateFiles::restore() {
    if (!place_.fromSpare) return Found::Program;
    uint64_t bytes = 0;
    const FileResult there = files_.size(place_.program(), bytes);
    if (there != FileResult::Missing) return there == FileResult::Ok ? Found::Program : Found::Unknown;
    // Only a checked program ever got this name.
    const bool finished = is_a_program(next())
                              ? files_.rename(next(), place_.program())
                              : copy(place_.spare_program(), place_.program(), [] { return true; }, {}) == UpdateEnd::Done;
    return finished ? Found::Restored : Found::Unknown;
}

}  // namespace rb
#endif
