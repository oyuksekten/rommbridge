#ifndef RB_PSP
#include "emulators.hpp"

#include "rb/console.hpp"
#include "rb/places.hpp"
#include "text.hpp"

#include <algorithm>
#include <map>
#include <optional>

namespace rb {
namespace {

constexpr std::string_view installedIn = "/dev_hdd0/game/";
constexpr size_t largestList = 64 << 10;

// Read from the sources of RetroArch (frontend/drivers/platform_ps3.c, dist-scripts/dist-cores.sh), of the info files of its cores,
// and of ps3gba and SalsaDS. What a line can say:
//   id         for the setting, never shown. It stays the same when the name changes
//   folders    in /dev_hdd0/game. RetroArch's: SSNE10001 is today's, SSNE10000 the older one
//   core       of RetroArch
//   consoles   RomM's names for them
//   endings    of the files that it opens
//   needs      BIOS files without which no game starts
//   bios       other BIOS files that it looks for
//   bios folder  where they go, for an emulator that isn't a core
//   opens games  yes: it can be started with a game
constexpr std::string_view ownList = R"(
[ps3gba]
id = ps3gba
folders = PGBA00001
consoles = gb gbc gba
endings = gb gbc gba

[SalsaDS]
id = salsads
folders = SLDS*
consoles = nds
endings = nds

[RetroArch: Gambatte]
core = gambatte
consoles = gb gbc
endings = gb gbc zip
bios = gb_bios.bin, gbc_bios.bin

[RetroArch: mGBA]
core = mgba
consoles = gba gb gbc
endings = gb gbc gba zip
bios = gba_bios.bin, gb_bios.bin, gbc_bios.bin

[RetroArch: VBA Next]
core = vba_next
consoles = gba
endings = gba zip
bios = gba_bios.bin

[RetroArch: gpSP]
core = gpsp
consoles = gba
endings = gba zip
bios = gba_bios.bin

[RetroArch: SameBoy]
core = sameboy
consoles = gb gbc
endings = gb gbc zip

[RetroArch: Gearboy]
core = gearboy
consoles = gb gbc
endings = gb gbc zip

[RetroArch: TGB Dual]
core = tgbdual
consoles = gb gbc
endings = gb gbc zip

[RetroArch: FCEUmm]
core = fceumm
consoles = nes famicom fds
endings = nes unf unif fds zip
bios = disksys.rom

[RetroArch: Nestopia]
core = nestopia
consoles = nes famicom fds
endings = nes unf unif fds zip
bios = disksys.rom

[RetroArch: QuickNES]
core = quicknes
consoles = nes famicom
endings = nes zip

[RetroArch: Snes9x 2010]
core = snes9x2010
consoles = snes sfam
endings = sfc smc zip

[RetroArch: Snes9x 2005 Plus]
core = snes9x2005_plus
consoles = snes sfam
endings = sfc smc zip

[RetroArch: Snes9x 2005]
core = snes9x2005
consoles = snes sfam
endings = sfc smc zip

[RetroArch: Snes9x 2002]
core = snes9x2002
consoles = snes sfam
endings = sfc smc zip

[RetroArch: Snes9x]
core = snes9x
consoles = snes sfam
endings = sfc smc zip
bios = BS-X.bin, STBIOS.bin

[RetroArch: Genesis Plus GX]
core = genesis_plus_gx
consoles = genesis sms gamegear sg1000 segacd
endings = md gen smd bin sms gg sg cue iso chd zip
bios = bios_CD_E.bin, bios_CD_U.bin, bios_CD_J.bin, bios_E.sms, bios_U.sms, bios_J.sms, bios.gg

[RetroArch: PicoDrive]
core = picodrive
consoles = genesis sms gamegear sg1000 segacd
endings = md gen smd bin sms gg sg cue iso chd zip
bios = bios_CD_E.bin, bios_CD_U.bin, bios_CD_J.bin

[RetroArch: Gearsystem]
core = gearsystem
consoles = sms gamegear sg1000
endings = sms gg sg zip

[RetroArch: Beetle SuperGrafx]
core = mednafen_supergrafx
consoles = tg16 supergrafx turbografx-cd
endings = pce sgx cue chd zip
bios = syscard3.pce, syscard2.pce, syscard1.pce, gexpress.pce

[RetroArch: Beetle PCE Fast]
core = mednafen_pce_fast
consoles = tg16 turbografx-cd
endings = pce cue chd zip
bios = syscard3.pce, syscard2.pce, syscard1.pce, gexpress.pce

[RetroArch: Stella 2014]
core = stella2014
consoles = atari2600
endings = a26 bin zip

[RetroArch: Stella]
core = stella
consoles = atari2600
endings = a26 bin zip

[RetroArch: Atari800]
core = atari800
consoles = atari5200
endings = a52 bin zip
bios = 5200.rom

[RetroArch: ProSystem]
core = prosystem
consoles = atari7800
endings = a78 bin zip
bios = 7800 BIOS (U).rom

[RetroArch: Handy]
core = handy
consoles = lynx
endings = lnx zip
bios = lynxboot.img

[RetroArch: Beetle Lynx]
core = mednafen_lynx
consoles = lynx
endings = lnx zip
needs = lynxboot.img

[RetroArch: Virtual Jaguar]
core = virtualjaguar
consoles = jaguar
endings = j64 jag zip

[RetroArch: Hatari]
core = hatari
consoles = atari-st
endings = st msa stx zip
needs = tos.img

[RetroArch: FinalBurn Neo]
core = fbneo
consoles = arcade neogeoaes neogeomvs
endings = zip 7z
bios = fbneo/neogeo.zip, fbneo/pgm.zip, fbneo/decocass.zip, fbneo/isgsm.zip, fbneo/midssio.zip, fbneo/nmk004.zip, fbneo/skns.zip, fbneo/ym2608.zip, fbneo/cchip.zip, fbneo/bubsys.zip, fbneo/namcoc69.zip, fbneo/namcoc70.zip, fbneo/namcoc75.zip

[RetroArch: MAME 2003 Plus]
core = mame2003_plus
consoles = arcade neogeoaes neogeomvs
endings = zip

[RetroArch: MAME 2003]
core = mame2003
consoles = arcade neogeoaes neogeomvs
endings = zip

[RetroArch: Beetle NeoPop]
core = mednafen_ngp
consoles = neo-geo-pocket neo-geo-pocket-color
endings = ngp ngc zip

[RetroArch: Beetle WonderSwan]
core = mednafen_wswan
consoles = wonderswan wonderswan-color
endings = ws wsc zip

[RetroArch: Beetle VB]
core = mednafen_vb
consoles = virtualboy
endings = vb zip

[RetroArch: PokeMini]
core = pokemini
consoles = pokemon-mini
endings = min zip
bios = bios.min

[RetroArch: vecx]
core = vecx
consoles = vectrex
endings = vec bin zip

[RetroArch: O2EM]
core = o2em
consoles = odyssey-2
endings = bin zip
needs = o2rom.bin
bios = c52.bin, g7400.bin, jopac.bin

[RetroArch: FreeIntv]
core = freeintv
consoles = intellivision
endings = int bin zip
needs = exec.bin, grom.bin

[RetroArch: PUAE]
core = puae
consoles = amiga
endings = adf ipf lha zip
needs = kick34005.A500, kick40068.A1200
bios = kick33180.A500, kick37175.A500, kick37350.A600, kick40063.A600, kick39106.A1200, kick39106.A4000, kick40068.A4000

[RetroArch: Caprice32]
core = cap32
consoles = acpc
endings = dsk sna zip

[RetroArch: Fuse]
core = fuse
consoles = zxs
endings = tap tzx z80 sna zip
)";

std::string_view trimmed(std::string_view text) {
    const size_t start = text.find_first_not_of(" \t\r");
    return start == text.npos ? std::string_view() : text.substr(start, text.find_last_not_of(" \t\r") - start + 1);
}
std::vector<std::string> parts(std::string_view text, char separator) {
    std::vector<std::string> found;
    std::optional<std::string_view> rest = text;
    while (rest) {
        const auto [part, others] = split(*rest, separator);
        if (const std::string_view one = trimmed(part); !one.empty()) found.emplace_back(one);
        rest = others;
    }
    return found;
}
// Of a file or folder. None of the characters or parts that lead somewhere else.
bool plain_name(std::string_view name) {
    return !name.empty() && name.size() <= 100 && !name.starts_with('.') && safe_in_header(name) && name.find_first_of("/\\:*") == name.npos;
}
bool plain_path(std::string_view path) {
    if (path.empty() || path.ends_with('/')) return false;
    std::optional<std::string_view> rest = path;
    while (rest) {
        const auto [part, others] = split(*rest, '/');
        if (!plain_name(part)) return false;
        rest = others;
    }
    return true;
}

bool usable(Emulator& one) {
    if (!one.core.empty()) {
        if (one.id.empty()) one.id = "core " + one.core;
        if (one.folders.empty()) one.folders = {"SSNE10001", "SSNE10000"};
        one.opensGames = true;
    }
    const auto folder = [](std::string_view name) { return plain_name(name.ends_with('*') && name.size() > 4 ? name.substr(0, name.size() - 1) : name); };
    return !one.name.empty() && clean(one.name) == one.name && is_program_id(one.id) && !one.folders.empty() && !one.consoles.empty() &&
           !one.endings.empty() && (one.core.empty() || plain_name(one.core)) && std::ranges::all_of(one.folders, folder) &&
           std::ranges::all_of(one.needs, plain_path) && std::ranges::all_of(one.bios, plain_path) &&
           (one.biosFolder.empty() || (one.biosFolder.starts_with("/dev_hdd0/") && plain_path(std::string_view(one.biosFolder).substr(10))));
}

void take_line(Emulator& one, std::string_view line) {
    const auto [key, rest] = split(line, '=');
    if (!rest) return;
    const std::string_view name = trimmed(key), value = trimmed(*rest);
    if (name == "id") one.id = value;
    else if (name == "folders") one.folders = parts(value, ' ');
    else if (name == "core") one.core = value;
    else if (name == "consoles") one.consoles = parts(value, ' ');
    else if (name == "endings") one.endings = parts(lower(value), ' ');
    else if (name == "needs") one.needs = parts(value, ',');
    else if (name == "bios") one.bios = parts(value, ',');
    else if (name == "bios folder") one.biosFolder = value;
    else if (name == "opens games") one.opensGames = value == "yes";
}

// What is directly in a folder. Empty when there is none.
std::vector<std::string> names_in(Files& files, const std::string& folder) {
    std::vector<std::string> names;
    if (files.list(folder, names) != FileResult::Ok) names.clear();
    std::ranges::sort(names);
    return names;
}
bool is_file(Files& files, const std::string& path) {
    uint64_t bytes = 0;
    return files.size(path, bytes) == FileResult::Ok;
}

}  // namespace

std::vector<Emulator> read_emulators(std::string_view text, int* problems) {
    std::vector<Emulator> found;
    std::optional<Emulator> now;
    int skipped = 0;
    const auto finish = [&] {
        if (!now) return;
        if (usable(*now)) found.push_back(std::move(*now));
        else ++skipped;
        now.reset();
    };
    std::optional<std::string_view> rest = text;
    while (rest) {
        const auto [whole, others] = split(*rest, '\n');
        const std::string_view line = trimmed(whole);
        if (line.starts_with('[') && line.ends_with(']')) {
            finish();
            now = Emulator{.name = std::string(trimmed(line.substr(1, line.size() - 2)))};
        } else if (now && !line.empty() && line[0] != '#') {
            take_line(*now, line);
        }
        rest = others;
    }
    finish();
    if (problems) *problems = skipped;
    return found;
}

const std::vector<Emulator>& own_emulators() {
    static const std::vector<Emulator> list = read_emulators(ownList);
    return list;
}

Emulators load_emulators(Files& files) {
    Emulators result{.all = own_emulators()};
    const std::string path = std::string(data_folder()) + "/emulators.txt";
    std::string text(largestList + 1, '\0');
    size_t got = 0;
    const FileResult read = files.read(path, 0, text.data(), text.size(), got);
    if (read == FileResult::Missing) return result;
    if (read != FileResult::Ok || got > largestList) {
        result.problem = "Your emulators.txt couldn't be read.";
        return result;
    }
    text.resize(got);
    int problems = 0;
    // Those of the player come first.
    std::vector<Emulator> own = read_emulators(text, &problems);
    if (problems > 0) result.problem = "Your emulators.txt has " + (problems == 1 ? std::string("an emulator") : std::to_string(problems) + " emulators") + " that can't be used.";
    std::erase_if(result.all, [&](const Emulator& one) { return std::ranges::contains(own, one.id, &Emulator::id); });
    result.all.insert(result.all.begin(), std::make_move_iterator(own.begin()), std::make_move_iterator(own.end()));
    return result;
}

std::vector<Program> installed_for(Files& files, const std::vector<Emulator>& all, std::string_view slug) {
    std::vector<Program> found;
    std::optional<std::vector<std::string>> games;            // the folders in /dev_hdd0/game
    std::map<std::string, std::vector<std::string>> cores;  // by RetroArch's folder
    const auto with = [&](const Emulator& one, const std::string& folder) -> std::optional<Program> {
        const std::string home = std::string(installedIn) + folder + "/USRDIR";
        Program program{.id = one.id, .name = one.name, .endings = one.endings, .needs = one.needs, .bios = one.bios, .opensGames = one.opensGames};
        if (one.core.empty()) {
            program.file = home + "/EBOOT.BIN";
            program.system = one.biosFolder;
            return is_file(files, program.file) ? std::optional(std::move(program)) : std::nullopt;
        }
        const auto [entry, added] = cores.try_emplace(folder);
        if (added) entry->second = names_in(files, home + "/cores");
        for (const std::string& name : entry->second) {
            // Such as gambatte_libretro_psl1ght.SELF.
            const std::string small = lower(name);
            if (!small.starts_with(lower(one.core) + "_libretro") || !small.ends_with(".self")) continue;
            program.file = home + "/cores/" + name;
            program.system = one.biosFolder.empty() ? home + "/system" : one.biosFolder;
            return program;
        }
        return {};
    };
    for (const Emulator& one : all) {
        if (!std::ranges::contains(one.consoles, slug)) continue;
        std::vector<std::string> folders;
        for (const std::string& folder : one.folders) {
            if (!folder.ends_with('*')) {
                folders.push_back(folder);
                continue;
            }
            if (!games) games = names_in(files, "/dev_hdd0/game");
            for (const std::string& name : *games)
                if (name.starts_with(folder.substr(0, folder.size() - 1))) folders.push_back(name);
        }
        for (const std::string& folder : folders)
            if (std::optional<Program> program = with(one, folder)) {
                found.push_back(std::move(*program));
                break;
            }
    }
    return found;
}

bool needs_program(std::string_view slug) { return !played_with(slug).empty(); }
bool is_program_id(std::string_view id) { return !id.empty() && id.size() <= 100 && safe_in_header(id); }
std::string program_name(const std::vector<Emulator>& all, std::string_view id) {
    const auto found = std::ranges::find(all, id, &Emulator::id);
    return found == all.end() ? std::string() : found->name;
}

std::vector<WantedBios> bios_for(Files& files, const std::vector<Program>& programs) {
    std::vector<WantedBios> found;
    const auto add = [&](const Program& program, const std::string& file, bool needed) {
        const std::string path = program.system + "/" + file;
        const auto same = std::ranges::find(found, path, &WantedBios::path);
        if (same != found.end()) same->needed = same->needed || needed;
        else found.push_back({.path = path, .name = file.substr(file.rfind('/') + 1), .needed = needed, .here = is_file(files, path)});
    };
    for (const Program& program : programs) {
        if (program.system.empty()) continue;
        for (const std::string& file : program.needs) add(program, file, true);
        for (const std::string& file : program.bios) add(program, file, false);
    }
    std::ranges::stable_partition(found, &WantedBios::needed);
    return found;
}

bool save_bios(Files& files, const std::string& path, const std::string& data) {
    // Not on the way to the real name: an emulator must never see a part of it.
    const std::string part = path + ".rommbridge";
    uint64_t bytes = 0;
    const bool written = files.remove(part) && files.append(part, data) && files.flush(part) && files.size(part, bytes) == FileResult::Ok &&
                         bytes == data.size();
    if (written && files.rename(part, path)) return true;
    files.remove(part);
    return false;
}

}  // namespace rb
#endif
