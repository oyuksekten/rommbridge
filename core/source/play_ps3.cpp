#ifndef RB_PSP
#include "play_ps3.hpp"

#include "place_names.hpp"
#include "rb/url.hpp"
#include "same_ids.hpp"
#include "text.hpp"

#include <algorithm>
#include <array>

namespace rb {
namespace {

constexpr std::string_view installedIn = "/dev_hdd0/game/";
constexpr char isGone[] = "This game's file isn't where it was. Go back and open the page again.";
constexpr size_t longestRequest = 1900;  // webMAN reads 2047 bytes, and adds a few of its own

std::optional<uint64_t> bytes_of(Files& files, const std::string& path) {
    uint64_t bytes = 0;
    return files.size(path, bytes) == FileResult::Ok ? std::optional(bytes) : std::nullopt;
}
std::string name_of(const std::string& path) { return path.substr(path.rfind('/') + 1); }

// From the content id in the package, such as UP0000-BLUS00001_00-0000000000000000.
std::string id_of_package(Files& files, const std::string& path) {
    std::array<char, 0x24> id = {};
    size_t got = 0;
    if (files.read(path, 0x30, id.data(), id.size(), got) != FileResult::Ok || got != id.size()) return {};
    return plain_title_id(std::string_view(id.data(), id.size()));
}
bool is_installed(Files& files, const std::string& id) {
    return !id.empty() && bytes_of(files, std::string(installedIn) + id + "/USRDIR/EBOOT.BIN").has_value();
}

// "/" stays. webMAN takes a + for a space, and ends a request at the first space.
std::string encoded_path(std::string_view path) {
    std::string result;
    while (true) {
        const auto [part, rest] = split(path, '/');
        result += percent_encode(std::string(part));
        if (!rest) return result;
        result += '/';
        path = *rest;
    }
}

// The folder in /dev_hdd0/game that this file is in.
std::string home_of(std::string_view path) {
    if (!path.starts_with(installedIn)) return {};
    return std::string(split(path.substr(installedIn.size()), '/').first);
}

}  // namespace

bool can_start(std::string_view slug) { return slug == "ps3" || slug == "psx" || slug == "psp" || needs_program(slug); }

GameFiles find_game_files(Files& files, const Rom& rom, const Placement& placed, const std::optional<OtherName>& other) {
    GameFiles found;
    const auto add = [&](const std::string& path) {
        if (const auto bytes = bytes_of(files, path); bytes && !std::ranges::contains(found.files, path, &GameFile::path))
            found.files.push_back({.path = path, .bytes = *bytes, .name = name_of(path)});
    };
    if (rom.platformSlug == "ps3") {
        std::string id = plain_title_id(rom.titleId);
        bool package = other && other->installed;
        for (const auto& [file, to] : placed.files) {
            if (to.check != Check::Package) continue;
            package = true;
            if (id.empty()) id = id_of_package(files, to.folder + "/" + to.name);
        }
        if (package) {
            if (is_installed(files, id)) found.files.push_back({.path = std::string(installedIn) + id, .name = rom.name});
            else found.problem = "Install this game first: open Package Manager on the home screen.";
            return found;
        }
    }
    for (const auto& [file, to] : placed.files) {
        if (is_licence(to)) continue;
        if (other && !other->installed) add(to.folder + "/" + other->name);
        else if (!is_unpacked(to)) add(to.folder + "/" + to.name);
        else
            for (const std::string& path : game_paths(rom.platformSlug, to)) add(path);
    }
    // The tracks of a disc belong to its .cue.
    const auto is = [](const GameFile& file, std::string_view ending) { return same_text(ending_of(file.name), ending); };
    if (std::ranges::any_of(found.files, [&](const GameFile& file) { return is(file, "cue"); }))
        std::erase_if(found.files, [&](const GameFile& file) { return is(file, "bin"); });
    if (found.files.empty()) found.problem = isGone;
    return found;
}

Programs find_programs(Files& files, const std::vector<Emulator>& all, const Rom& rom, const GameFile& game, std::string_view set) {
    Programs found;
    const std::string ending = lower(ending_of(game.name));
    for (Program& program : installed_for(files, all, rom.platformSlug))
        (std::ranges::contains(program.endings, ending) ? found.programs : found.others).push_back(std::move(program));
    const auto has = [&](const std::vector<Program>& programs) { return std::ranges::contains(programs, set, &Program::id); };
    if (!set.empty() && !has(found.programs) && !has(found.others)) found.gone = program_name(all, set);
    if (found.programs.empty())
        found.problem = !found.others.empty() ? "None of your emulators opens ." + ending + " files."
                                              : "Install an emulator for this game first, such as " + std::string(played_with(rom.platformSlug)) + ".";
    return found;
}

HowToStart how_to_start(Files& files, const Rom& rom, const GameFile& game, const Program* program) {
    HowToStart how{.start = {.game = rom.name}};
    const bool installed = game.path.starts_with(installedIn);
    if (!installed && bytes_of(files, game.path) != game.bytes) {
        how.problem = isGone;
        return how;
    }
    if (!program) {
        // With a folder of /dev_hdd0/game it wants only the folder's name.
        how.webman = installed ? "/play.ps3?" + home_of(game.path) : "/play.ps3" + encoded_path(game.path);
        if (rom.platformSlug == "psp") how.hint = "webMAN loads the game. Then start it with PSP Launcher on the home screen.";
    } else {
        for (const WantedBios& bios : bios_for(files, {*program}))
            if (bios.needed && !bios.here) {
                how.problem = program->name + " needs the BIOS file " + bios.name + ". See Settings, Emulators and BIOS files.";
                return how;
            }
        if (program->opensGames) {
            how.start.program = program->file;
            how.start.argument = game.path;
        } else {
            // Its EBOOT.BIN is made for the home screen, and a program can't start one of those itself.
            how.webman = "/play.ps3?" + home_of(program->file);
            how.start.game = program->name;
            how.hint = program->name + " opens. Choose " + game.name + " there.";
        }
    }
    if (how.webman.size() > longestRequest) how.problem = "This game's file name is too long for webMAN.";
    return how;
}

std::string ask_webman(Files& files, Http& http, const std::function<uint64_t()>& seconds, const std::string& request) {
    if (!files.write_atomic(webmanRequest, request)) return "The PS3's drive can't be written now.";
    // The address doesn't matter: with the file there, webMAN reads that instead of what is asked. It answers only after it has done what
    // the file says, so no answer within a few seconds is the good one. Whatever does come is never kept.
    const uint64_t start = seconds();
    Reply reply;
    const Net net = http.send({.method = "GET", .url = "http://127.0.0.1/robots.txt", .body = "", .bearer = "", .maxBytes = 64u << 10,
                               .keepGoing = [&] { return seconds() < start + 3; }},
                              reply);
    if (net == Net::Stopped) return {};
    files.remove(webmanRequest);
    if (net == Net::Offline) return "webMAN MOD doesn't answer. Turn on HEN and start webMAN MOD, then try again.";
    return "This webMAN MOD can't start games for RomMBridge. Start it from webMAN's games.";
}

}  // namespace rb
#endif
