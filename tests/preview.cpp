// Pictures of the app's screens, see preview.sh. The real App and Shell draw them. All games and covers are made up.
#include "app_tools.hpp"
#include "ps/gfx.hpp"
#include "ps3_games.hpp"
#include "sbui/theme.hpp"
#include "sbui/widgets.hpp"
#include "shell.hpp"
#include "short_memory.hpp"
#include "zips.hpp"

#include <zlib.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

namespace {

std::string number(size_t value) {
    std::string text;
    for (const int shift : {24, 16, 8, 0}) text += static_cast<char>(value >> shift & 255);
    return text;
}
std::string chunk(const std::string& name, const std::string& content) {
    const std::string checked = name + content;
    const auto check = crc32(0, reinterpret_cast<const Bytef*>(checked.data()), static_cast<uInt>(checked.size()));
    return number(content.size()) + checked + number(check);
}
// rows: each starts with a 0, then three bytes for each pixel, or four with transparency.
std::string png(int width, int height, const std::string& rows, bool transparent = false) {
    uLongf size = compressBound(rows.size());
    std::string packed(size, '\0');
    compress(reinterpret_cast<Bytef*>(packed.data()), &size, reinterpret_cast<const Bytef*>(rows.data()), rows.size());
    packed.resize(size);
    return "\x89PNG\r\n\x1a\n" +
           chunk("IHDR", number(static_cast<size_t>(width)) + number(static_cast<size_t>(height)) + "\x08" + (transparent ? "\x06" : "\x02") + std::string(3, '\0')) +
           chunk("IDAT", packed) + chunk("IEND", "");
}

// A sun over hills, in one of a few palettes. Some are square or wide, as on real servers.
std::string cover(int game) {
    constexpr std::array<std::array<uint32_t, 3>, 7> palettes = {{{0x3A2A80, 0x8D6AE8, 0x0F0A28},
                                                                  {0xB83F2A, 0xF2A53F, 0x2C1022},
                                                                  {0x7FA3C8, 0xDFE8F0, 0x24405F},
                                                                  {0xEF974B, 0xF4D45F, 0x5C2030},
                                                                  {0x2F7D4C, 0x9BD27A, 0x10281E},
                                                                  {0xA62A50, 0xFF7D7D, 0x2A0A1C},
                                                                  {0x1F5E8C, 0x6CC5D8, 0x0A1A2C}}};
    const auto& [sky, sun, hills] = palettes[static_cast<size_t>(game) % palettes.size()];
    const int width = 200, height = game % 11 == 5 ? 200 : game % 13 == 7 ? 120 : 270;
    std::string rows;
    for (int y = 0; y < height; ++y) {
        rows += '\0';
        for (int x = 0; x < width; ++x) {
            const double hill = height * (0.62 + 0.13 * std::sin((x + game * 37) / (18.0 + game % 5 * 6)));
            const bool inSun = std::hypot(x - 60 - game * 29 % 90, y - height * 0.4) < 34 + game % 3 * 8;
            const uint32_t color = y > hill ? hills : inSun ? sun : sky;
            for (const int shift : {16, 8, 0}) rows += static_cast<char>(color >> shift & 255);
        }
    }
    return png(width, height, rows);
}

// A game pad that no console ever had, in one of a few colours. The first is nearly black.
std::string pad(size_t kind) {
    constexpr std::array<uint32_t, 5> bodies = {0x101114, 0xD8D8DC, 0x6A5ACD, 0x9A2F3A, 0x3E7A5A};
    constexpr int side = 256;
    const uint32_t body = bodies[kind % bodies.size()];
    std::string rows;
    for (int y = 0; y < side; ++y) {
        rows += '\0';
        for (int x = 0; x < side; ++x) {
            const auto disc = [&](double cx, double cy, double radius) { return std::hypot(x - cx, y - cy) < radius; };
            const bool inside = (x > 60 && x < 196 && y > 78 && y < 160) || disc(62, 128, 50) || disc(194, 128, 50);
            const bool cross = (std::abs(x - 66) < 7 && std::abs(y - 120) < 22) || (std::abs(y - 120) < 7 && std::abs(x - 66) < 22);
            const uint32_t color = cross               ? 0x5A5F68
                                   : disc(180, 128, 9) ? 0xE0B040
                                   : disc(204, 110, 9) ? 0x50B0E0
                                                       : body;
            for (const int shift : {16, 8, 0}) rows += static_cast<char>(color >> shift & 255);
            rows += static_cast<char>(inside ? 255 : 0);
        }
    }
    return png(side, side, rows, true);
}
// A picture that fills all of its square.
std::string full_square() {
    constexpr int side = 256;
    std::string rows;
    for (int y = 0; y < side; ++y) {
        rows += '\0';
        for (int x = 0; x < side; ++x) {
            const bool edge = std::min({x, y, side - 1 - x, side - 1 - y}) < 14, mark = std::abs(x - 128) + std::abs(y - 128) < 70;
            const uint32_t color = edge ? 0xE8B04A : mark ? 0xF4F4F0 : 0x2F6DB5;
            for (const int shift : {16, 8, 0}) rows += static_cast<char>(color >> shift & 255);
            rows += '\xFF';
        }
    }
    return png(side, side, rows, true);
}
rb::Reply pad_for(const std::string& url) {
    const std::string name = url.substr(url.rfind('/') + 1);
    if (name == "vsmile.ico" || name == "arcade.ico") return {404, ""};
    static std::map<std::string, std::string> made;  // drawing takes long
    std::string& icon = made[name];
    if (icon.empty()) icon = an_ico(name == "nes.ico" || name == "gb.ico" ? full_square() : pad(name == "ps3.ico" ? 0 : std::hash<std::string>{}(name)));
    return {200, icon};
}

struct Machine {
    const char *slug, *name;
    int games;
};
std::string platforms(const std::vector<Machine>& machines) {
    std::string all;
    int id = 1;
    for (const auto& [slug, name, games] : machines) {
        const std::string number = std::to_string(id++);  // the PS3's has to be 1, see app_tools.hpp
        all += std::string(all.empty() ? "" : ",") + R"({"id":)" + number + R"(,"slug":")" + slug + R"(","name":")" + name +
               R"(","rom_count":)" + std::to_string(games) + "}";
    }
    return "[" + all + "]";
}
const std::vector<Machine> machines = {
    {"ps3", "PlayStation 3", 48}, {"snes", "Super Nintendo", 120}, {"psx", "PlayStation", 112}, {"psp", "PlayStation Portable", 36},
    {"nes", "Nintendo Entertainment System", 131}, {"genesis", "Sega Mega Drive/Genesis", 97}, {"gba", "Game Boy Advance", 151},
    {"gb", "Game Boy", 88}, {"sms", "Sega Master System/Mark III", 53}, {"gbc", "Game Boy Color", 64}, {"arcade", "Arcade", 260},
    {"gamegear", "Sega Game Gear", 1}};

const std::string longName = "The Extraordinarily Long Voyage of the Little Paper Boat: Complete Harbour Edition";

// In RomM's order, for most letters.
std::vector<Game> made_up_games() {
    std::vector<std::string> names = {"3 Lanterns", "Amber Road", "Brick Harbor", "Cloud Courier", "Deep Orbit", "Echo Valley",
                                      "Frost Line", "Garden Heist", "Hollow Peak", "Iron Tide", "Jade Runner", "Kite City",
                                      "Lantern Bay", "Moon Depot", "Night Ferry", "Ocean Drift", "Paper Knights", "Quiet Engine",
                                      "River Patrol", "Silver Maze", longName, "Velvet Kart", "Winter Signal", "Yonder"};
    for (const char* first : {"Copper", "Dusty", "Glass", "Little", "Northern", "Red", "Sunken", "Tiny"})
        for (const char* second : {"Airfield", "Bakery", "Canyon", "Detective", "Expedition", "Foundry", "Gardeners", "Highway",
                                   "Islands", "Jungle", "Kingdom", "Lighthouse"})
            names.push_back(std::string(first) + " " + second);
    std::ranges::sort(names);
    std::vector<Game> games;
    for (size_t i = 0; i < names.size(); ++i) {
        const int id = static_cast<int>(i) + 1;
        const uint64_t size = names[i] == "Iron Tide" ? 1000 : (400 + i * i * 7919 % 7600) << 20;
        games.push_back({id, names[i], "snes", {{1000 + id, names[i] + ".sfc", size}}});
    }
    return games;
}

// SDL's memory runs out together with ours.
std::atomic<int> sdlBlocks = 0;
void* sdl_malloc(size_t size) {
    void* memory = ShortMemory::allocate(size);
    sdlBlocks += memory != nullptr;
    return memory;
}
void* sdl_calloc(size_t count, size_t size) {
    void* memory = sdl_malloc(count * size);
    return memory ? std::memset(memory, 0, count * size) : nullptr;
}
void* sdl_realloc(void* old, size_t size) {
    sdlBlocks += old == nullptr;
    return std::realloc(old, size);
}
void sdl_free(void* memory) {
    sdlBlocks -= memory != nullptr;
    std::free(memory);
}

class Preview {
public:
    explicit Preview(std::string folder) : folder_(std::move(folder)) {
        canvas_ = SDL_CreateRGBSurfaceWithFormat(0, 1280, 720, 32, SDL_PIXELFORMAT_ARGB8888);
        renderer_ = SDL_CreateSoftwareRenderer(canvas_);
        ps::gfx::initialize(renderer_, 1);
        ps::gfx::set_menu_label("START");
        start_fonts();
    }
    // Wherever the memory runs out, the app goes on, and the next picture has all shapes and letters again.
    void draw_with_little_memory() {
        const auto draw = [] {
            using namespace sbui;
            sb::gfx::fill(0, 0, 1280, 720, theme::GROUND);
            fill_round({20, 20, 200, 60}, 9, theme::ACCENT);
            draw_glyph({20, 100, 30, 30}, "cross", ps::Size::Big);
            draw_glyph({60, 100, glyph_size("SELECT", ps::Size::Big), 30}, "SELECT", ps::Size::Big);
            sb::gfx::text(20, 150, 24, sb::gfx::NO_WRAP, theme::TEXT, "Bag");
            sb::gfx::text(20, 200, 18, sb::gfx::NO_WRAP, theme::TEXT, "Bag");
        };
        const auto pixels = [&] {
            SDL_RenderPresent(renderer_);
            return std::string(static_cast<const char*>(canvas_->pixels), static_cast<size_t>(canvas_->pitch) * 720);
        };
        draw();
        const std::string whole = pixels();
        bool done = false;
        int tries = 0;
        for (; tries < 5000 && !done; ++tries) {
            ps::gfx::fonts_stop();
            start_fonts();
            try {
                const ShortMemory memory(tries);
                draw();
                SDL_RenderPresent(renderer_);
            } catch (const std::bad_alloc&) {
            }
            done = !ShortMemory::failed();
            draw();
            if (pixels() == whole) continue;
            std::printf("  something is missing after allocation %d\n", tries);
            CHECK(false);
            break;
        }
        std::printf("drawn with little memory %d times\n", tries);
        CHECK(done);
    }
    // No texture is left behind when a picture can't be taken over.
    void take_pictures_with_little_memory(const Ps3& ps3) {
        const View view = ps3.view();
        const auto update = [&](int good) {
            CoverDecoder decoder([&](const Cover& cover) { return ps3.app->cover(cover.name); });
            Shell shell(decoder, false);
            shell.update(view, "", 900);
            while (decoder.work()) {}
            View copy = view;
            try {
                const ShortMemory memory(good);
                shell.update(std::move(copy), "", 900);
            } catch (const std::bad_alloc&) {
            }
            shell.forget_pictures();
        };
        SDL_SetError("%s", std::string(500, 'x').c_str());  // keeps its memory
        update(1000000);
        const int before = sdlBlocks;
        bool done = false;
        for (int good = 0; good < 5000 && !done; ++good) {
            update(good);
            done = !ShortMemory::failed();
            if (sdlBlocks <= before) continue;
            std::printf("  %d blocks of SDL too many after allocation %d\n", sdlBlocks - before, good);
            CHECK(false);
            return;
        }
        CHECK(done);
    }
    void draw(const std::string& name, const Ps3& ps3, const std::string& notice = "") {
        CoverDecoder decoder([&](const Cover& cover) { return cover.icon ? ps3.app->icon(cover.name) : ps3.app->cover(cover.name); });
        Shell shell(decoder, false);
        shell.set_logo(logo_);
        shell.update(ps3.view(), "", 900);
        while (decoder.work()) {}
        shell.update(ps3.view(), notice, 900);
        shell.draw();
        SDL_RenderPresent(renderer_);
        std::string rows;
        for (int y = 0; y < 720; ++y) {
            rows += '\0';
            const auto* line = reinterpret_cast<const uint32_t*>(static_cast<const char*>(canvas_->pixels) + y * canvas_->pitch);
            for (int x = 0; x < 1280; ++x)
                for (const int shift : {16, 8, 0}) rows += static_cast<char>(line[x] >> shift & 255);
        }
        const std::string content = png(1280, 720, rows), path = folder_ + "/" + name + ".png";
        CHECK(!logo_.empty());
        std::FILE* file = std::fopen(path.c_str(), "wb");
        CHECK(file && std::fwrite(content.data(), 1, content.size(), file) == content.size());
        if (file) std::fclose(file);
        std::printf("%s\n", path.c_str());
    }

private:
    static void start_fonts() {
        CHECK(ps::gfx::fonts_start("shared/fonts/IBMPlexSans-Regular.ttf", "shared/fonts/IBMPlexSans-SemiBold.ttf"));
    }
    static std::string file(const char* path) {
        std::ifstream stream(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(stream), {}};
    }

    const std::string folder_, logo_ = file("ps3/assets/logo.png");
    SDL_Surface* canvas_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
};

// As if the PS3 had finished a download before.
void with_speeds(Ps3& ps3) {
    const std::string speeds = "download 8283750\ncheck 62914560\nunpack 20971520\n";
    ps3.files.files[data + "/speeds.txt"] = {speeds, speeds.size(), true};
}
void set_up(Ps3& ps3) {
    ps3.site.games = made_up_games();
    ps3.site.picture = [](const std::string& url) { return cover(std::atoi(url.c_str() + url.rfind('/') + 1)); };
    ps3.site.platforms = platforms(machines);
    ps3.site.icon = pad_for;
    ps3.site.replies["/covers/6.png"] = {404, ""};
    ps3.files.space = 118 * GB;
    for (const char* name : {"Brick Harbor", "Copper Bakery"})
        ps3.files.files["/dev_hdd0/ROMS/snes/" + std::string(name) + ".sfc"] = {"game", 4, true};
    ps3.serve();
    ps3.start();
}
void times(Ps3& ps3, Key key, int count) {
    for (int i = 0; i < count; ++i) ps3.press(key);
}
void go_to_game(Ps3& ps3, const std::string& name) {
    const auto at = std::ranges::find(ps3.site.games, name, &Game::name) - ps3.site.games.begin();
    times(ps3, Key::Down, static_cast<int>(at / 5));
    times(ps3, Key::Right, static_cast<int>(at % 5));
    const View view = ps3.view();
    CHECK(view.cells.at(static_cast<size_t>(view.cursor)).name == name);
}

void go_to_row(Ps3& ps3, const std::string& name) {
    times(ps3, Key::Down, static_cast<int>(std::ranges::find(ps3.site.games, name, &Game::name) - ps3.site.games.begin()));
    CHECK(ps3.view().cells.at(static_cast<size_t>(ps3.view().cursor)).name == name);
}

void library(Preview& preview) {
    Ps3 ps3;
    set_up(ps3);
    ps3.go_to_tile("Super Nintendo").app->key(Key::Ok);
    preview.draw("library-opening", ps3);
    preview.draw("library-start", ps3.settle());
    times(ps3, Key::Down, 9);
    preview.draw("library-scrolled", ps3.press(Key::Right));
    preview.draw("library-notice", ps3, "The PS3's keyboard didn't open. Close RomMBridge and start it again.");
    ps3.press({Key::Select, Key::Right, Key::Select});
    preview.draw("library-scrolled-selected", ps3);
    ps3.press({Key::Select, Key::Left, Key::Select});
    times(ps3, Key::Down, 30);
    preview.draw("library-last-row", ps3);

    ps3.press(Key::Search).type("Harbor");
    ps3.press({Key::Select});
    preview.draw("library-search-selected", ps3);
    ps3.press(Key::Select).press(Key::Search).type("o");
    preview.draw("library-searching", ps3.press(Key::Down));
    ps3.press(Key::Search).type("nothing like it");
    preview.draw("library-nothing-found", ps3);
}

void library_as_a_list(Preview& preview) {
    {
        Ps3 ps3;
        set_up(ps3);
        ps3.files.files[data + "/reminded.txt"] = {"1", 1, true};
        // The names, sizes and states of the picture that this view was made after.
        ps3.site.games = {{1, "3 Lanterns", "snes", {{11, "a.sfc", 200 << 20}}},
                          {2, "Copper Bakery", "snes", {{21, "Copper Bakery.sfc", 12 * GB / 10}}},
                          {3, "Copper Detective", "snes", {{31, "c.sfc", 831 << 20}}},
                          {4, "Crystal Harbour", "snes", {{41, "d.sfc", 46 * GB / 10}}},
                          {5, "Dawn Riders", "snes", {{51, "e.sfc", 60000}}},
                          {6, "Deep Signal", "snes", {{61, "f.sfc", 21 * GB / 10}}},
                          {7, "Desert Post: The Very Long Road Home to the Coast", "snes", {{71, "g.sfc", 78 * GB / 10}}},
                          {8, "Drift Garden", "snes", {{81, "Drift Garden.sfc", 380 << 20}}},
                          {9, "Echo Tower", "snes", {{91, "i.txt", 19 * GB / 10}}},
                          {10, "Echo Valley", "snes", {{101, "j.sfc", 900 << 20}}},
                          {11, longName, "snes", {{111, "k.sfc", 1023 << 20}}}};
        ps3.files.files["/dev_hdd0/ROMS/snes/Drift Garden.sfc"] = {"game", 4, true};
        ps3.serve();
        ps3.start().open_platform("Super Nintendo").press(Key::ChangeView);
        times(ps3, Key::Down, 4);
        ps3.press({Key::Select, Key::Downloads});
        ps3.go_to("Download").press({Key::Ok, Key::Downloads});
        times(ps3, Key::Down, 4);
        times(ps3, Key::Up, 3);
        ps3.press({Key::Select, Key::Up, Key::Up, Key::Up, Key::Select});
        preview.draw("list-waiting", ps3);
        ps3.downloads.chunk = 600;
        ps3.downloads.beforeSink = [&](size_t sent) {
            if (sent != 27000) return;
            ++ps3.clock;
            ps3.app->tick();
            preview.draw("list-downloading", ps3);
        };
        ps3.download();
        preview.draw("list-menu", ps3.press(Key::Left));
    }
    Ps3 ps3;
    set_up(ps3);
    ps3.open_platform("Super Nintendo").press(Key::ChangeView);
    preview.draw("list-start", ps3);
    for (int i = 0; i < 3; ++i) ps3.press({Key::Select, Key::Down});
    preview.draw("list-selected", ps3);
    preview.draw("list-notice", ps3, "The PS3's keyboard didn't open. Close RomMBridge and start it again.");
    for (int i = 0; i < 3; ++i) ps3.press({Key::Up, Key::Select});
    go_to_row(ps3, longName);
    preview.draw("list-long-name", ps3);
    times(ps3, Key::Next, 20);
    preview.draw("list-last-row", ps3);

    ps3.press(Key::Search).type("nothing like it");
    preview.draw("list-nothing-found", ps3);
    ps3.press(Key::Search).type("o");
    preview.draw("list-searching", ps3.press(Key::Down));
    ps3.press({Key::Back, Key::Back, Key::Search}).type("a");
    ps3.press({Key::Down, Key::Select, Key::Down, Key::Down});
    preview.draw("list-search-all", ps3);

    ps3.press(Key::Back).open_platform("Super Nintendo");
    for (int i = 0; i < 9; ++i) ps3.app->key(Key::Next);
    preview.draw("list-loading", ps3);
    ps3.site.nets["https://"] = rb::Net::Offline;
    preview.draw("list-failed", ps3.settle());
    ps3.site.nets["https://"] = rb::Net::BadCertificate;
    preview.draw("list-certificate", ps3.press(Key::Ok));
}

void sorting(Preview& preview) {
    Ps3 ps3;
    set_up(ps3);
    ps3.open_platform("Super Nintendo").press({Key::Down, Key::Right, Key::Sort, Key::Down});
    preview.draw("sort-card", ps3);
    ps3.press(Key::Down).press({Key::Down, Key::Ok});
    preview.draw("sort-footer", ps3);
    preview.draw("sort-footer-selected", ps3.press({Key::Select, Key::Right, Key::Select}));
    ps3.press({Key::ChangeView, Key::Down, Key::Sort});
    preview.draw("sort-card-list", ps3);
    ps3.press({Key::Up, Key::Up, Key::Ok});
    times(ps3, Key::Down, 4);
    preview.draw("sort-from-z", ps3);
}

void little_memory(Preview& preview) {
    preview.draw_with_little_memory();
    Ps3 ps3;
    set_up(ps3);
    ps3.open_platform("Super Nintendo");
    preview.take_pictures_with_little_memory(ps3);
}

void home(Preview& preview) {
    {
        Ps3 ps3;
        set_up(ps3);
        preview.draw("home", ps3);  // the first icon is nearly black
        preview.draw("home-menu", ps3.press(Key::Back));
        ps3.press({Key::Down, Key::Down});
        preview.draw("settings-menu", ps3);
        ps3.press(Key::Right).go_to("Show all consoles");
        preview.draw("settings-show-all", ps3);
        ps3.go_to("Delete zips");
        preview.draw("settings-zips", ps3);
        ps3.go_to("Save a problem report").press(Key::Ok);
        preview.draw("settings-report", ps3);
        ps3.go_to("RomM server").press(Key::Ok);
        preview.draw("server-page", ps3);
        ps3.press(Key::Ok).type("games.example.com");
        preview.draw("server-question", ps3);
        ps3.press(Key::Ok).site.nets["https://games.example.com"] = ps3.site.nets["http://games.example.com"] = rb::Net::Offline;
        ps3.press(Key::Ok).type("games.example.com");
        preview.draw("server-gone", ps3);
        ps3.site.nets.clear();
        ps3.press(Key::Back).go_to("Delete zips");
        ps3.press({Key::Ok, Key::Down});
        ps3.go_to("Show all consoles").press({Key::Ok, Key::Next});
        preview.draw("settings", ps3);
        preview.draw("question", ps3.press(Key::Ok));
        ps3.press({Key::Back, Key::Left, Key::Up});
        preview.draw("downloads-empty", ps3);
        ps3.press({Key::Up, Key::Right, Key::Search}).type("a");
        ps3.press({Key::Right, Key::Select, Key::Right, Key::Right});
        preview.draw("search-all", ps3);
        preview.draw("search-all-menu", ps3.press({Key::Left, Key::Left, Key::Left, Key::Left}));
    }
    {
        Ps3 ps3;
        set_up(ps3);
        std::vector<Machine> more = machines;
        for (const Machine& machine : {Machine{"vsmile", "V.Smile", 7}, Machine{"ps2", "PlayStation 2", 61}, Machine{"n64", "Nintendo 64", 42},
                                       Machine{"dc", "Dreamcast", 19}, Machine{"3ds", "Nintendo 3DS", 23}})
            more.push_back(machine);
        ps3.site.platforms = platforms(more);
        ps3.start();
        preview.draw("home-hidden", ps3);
        ps3.show_all_consoles();
        preview.draw("home-all", ps3);
        ps3.press({Key::Down, Key::Down, Key::Down, Key::Right});
        preview.draw("home-scrolled-unsupported", ps3);
        times(ps3, Key::Down, 2);
        preview.draw("home-last-row", ps3);
    }
    {
        Ps3 ps3;
        set_up(ps3);
        ps3.site.icon = [](const std::string&) { return rb::Reply{404, ""}; };
        ps3.start();
        preview.draw("home-without-icons", ps3);
        ps3.site.platforms = platforms({{"vsmile", "V.Smile", 7}, {"ps2", "PlayStation 2", 61}});
        ps3.start();
        preview.draw("home-none-playable", ps3);
        ps3.site.platforms = "[]";
        ps3.start();
        preview.draw("home-no-consoles", ps3);
        ps3.app->key(Key::Ok);
        preview.draw("home-loading", ps3);
        ps3.site.nets["https://"] = rb::Net::Offline;
        preview.draw("home-failed", ps3.settle());
    }
}

void pairing(Preview& preview) {
    Ps3 ps3(false);
    set_up(ps3);
    preview.draw("address", ps3);
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.pair_with("romm.example.com");
    preview.draw("question-http", ps3);
    ps3.site.nets.clear();
    ps3.press(Key::Back).pair_with("romm.example.com");
    preview.draw("pairing", ps3);
    ps3.site.polls = {"approved"};
    ps3.files.before = [&](std::string_view name, const std::string& path) {
        if (name == "write_atomic" && path == accountFile) ps3.files.failAt = ps3.files.calls + 1;
    };
    preview.draw("home-notice", ps3.pass(8));
}

// PS3 games. Those of 100 MB or less can really be downloaded.
constexpr uint64_t MB = 1 << 20;
const std::string licence = "UP0001-ABCD12345_00-ABCDEFGHIJKLMNOP.rap";
// As long as the names of real packages.
const std::string mainPackage = "UP0001-ABCD12345_00-MAINPACKAGEMNOPQ.pkg", extraPackage = "UP0001-ABCD12345_00-NEXTPACKAGEMNOPQ.pkg";
void set_up_ps3(Ps3& ps3) {
    set_up(ps3);
    ps3.files.files[data + "/reminded.txt"] = {"1", 1, true};
    with_speeds(ps3);
    ps3.files.files["/dev_hdd0/packages/Lantern Bay.pkg"] = {"old", 3, true};
    ps3.site.games = {{1, "Amber Road", "ps3", {{11, "Amber Road.iso", 18 * MB}}},
                      {2, "Brick Harbor", "ps3", {{21, "Brick Harbor.pkg", 640 * MB}}},
                      {3, "Cloud Courier", "ps3", {{31, "Cloud Courier.iso", 41 * MB}}},
                      {4, "Garden Heist", "ps3", {{41, mainPackage, 78 * MB}, {42, extraPackage, 26 * MB, "2026", "dlc"}}},
                      {5, "Iron Tide", "ps3", {{51, "Iron Tide.iso", 74 * GB / 10}}},
                      {6, "Lantern Bay", "ps3", {{61, "Lantern Bay.pkg", 29 * GB / 10}, {62, licence, 16}}},
                      {7, "Velvet Kart", "ps3", {{71, "Velvet Kart.pkg", 41 * GB / 10}, {72, "Winter Cup.pkg", 12 * GB / 10, "2026", "dlc"},
                                                 {73, licence, 16}, {74, "Manual.pdf", 5 * MB, "2026", "manual"}}}};
    ps3.downloads.chunk = MB;
    for (const Game& game : ps3.site.games)
        for (const GameFile& file : game.files)
            if (file.size < 100 * MB && game.id != 2)
                ps3.downloads.served[rb::file_address(origin, game.id, file.id, file.name)] = {std::string(file.size, 'x')};
    ps3.start().open_platform("PlayStation 3");
}

void game_pages(Preview& preview) {
    Ps3 ps3;
    set_up_ps3(ps3);
    go_to_game(ps3, "Iron Tide");
    preview.draw("game-to-download", ps3.press(Key::Ok));
    ps3.press({Key::Back, Key::Down, Key::Left, Key::Left, Key::Left});
    if (ps3.view().inMenu) ps3.press(Key::Right);
    preview.draw("game-without-its-licence", ps3.press(Key::Ok));
    CHECK(ps3.view().title == "Lantern Bay");
    preview.draw("game-download-again", ps3.press(Key::Down));
    ps3.press({Key::Back, Key::Right, Key::Ok});
    CHECK(ps3.view().title == "Velvet Kart");
    preview.draw("game-packages", ps3.go_to("Winter Cup.pkg").press(Key::Select));

    ps3.site.platforms = R"([{"id":5,"slug":"psx","name":"PlayStation","rom_count":1}])";
    ps3.site.games = {{1, "Quiet Engine", "psx", {{10, "Quiet Engine.chd", 480 * MB}}}};
    ps3.start().open_platform("PlayStation").press(Key::Ok);
    preview.draw("game-chd", ps3);
}

void downloads(Preview& preview) {
    Ps3 ps3;
    set_up_ps3(ps3);
    ps3.select_games(5).press(Key::Downloads).go_to("Download").press(Key::Ok);
    CHECK(ps3.view().rows.size() == 5);
    const auto running = [&](const std::string& name) { return has(ps3.downloads.fetches.back().url, name); };
    const auto second = [&] {
        ++ps3.clock;
        ps3.downloads.idle();
        ps3.app->tick();
    };
    std::set<std::string> drawn;
    const auto once = [&](const std::string& name) {
        if (drawn.insert(name).second) preview.draw(name, ps3);
    };
    ps3.go_to("Cloud Courier");
    ps3.downloads.beforeSink = [&](size_t sent) {
        if (sent / MB % 8 == 0) second();
        if (running("Cloud") && sent == 16 * MB) {
            ps3.app->key(Key::Ok);
            ps3.app->key(Key::Down);
        }
        if (running(mainPackage) && sent == 32 * MB) {
            once("downloads-all-states");
            ps3.app->key(Key::Downloads);
            ps3.app->key(Key::Left);  // from the fifth game to the fourth
            ps3.app->key(Key::Ok);
            CHECK(ps3.view().title == "Garden Heist");
            while (ps3.app->work(Worker::Covers)) {}
            once("game-downloading");
            ps3.app->key(Key::Downloads);
        }
        if (running(extraPackage) && sent == 8 * MB) {
            once("downloads-second-file");
            for (int i = 0; i < 11; ++i) second();
            once("downloads-waiting-for-the-server");
        }
    };
    int reads = 0;
    ps3.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "read" || !has(path, mainPackage)) return;
        ++reads;
        if (reads % 100 == 0) second();
        if (reads != 560) return;
        once("downloads-checking");
        ps3.app->key(Key::Downloads);  // back to the game's page, where it was opened
        CHECK(ps3.view().title == "Garden Heist");
        once("game-checking");
        ps3.app->key(Key::Downloads);
    };
    ps3.downloads.onFetch = [&] {
        if (running("Iron")) ps3.downloads.next = {FetchEnd::Offline};
    };
    ps3.onWait = [&] {
        once("downloads-waiting-for-the-network");
        ps3.app->stop();
    };
    ps3.app->work(Worker::Downloads);
    CHECK(drawn.size() == 7);
}

void zips(Preview& preview) {
    Ps3 ps3;
    set_up(ps3);
    ps3.files.files[data + "/reminded.txt"] = {"1", 1, true};
    with_speeds(ps3);
    ps3.site.platforms = R"([{"id":4,"slug":"gb","name":"Game Boy","rom_count":4}])";
    const std::string game = bytes(32 * MB, 1), several = zip_of({{"One.gb", "one", 0}, {"Two.gb", "two", 0}}),
                      one = zip_of({{"One.gb", game, 0}}), small = zip_of({{"One.gb", bytes(131072, 2), 0}});
    ps3.site.games = {{1, "Amber Road", "gb", {{11, "Amber Road.zip", small.size()}}},
                      {2, "Hollow Peak", "gb", {{21, "Hollow Peak.zip", several.size()}}},
                      {3, "Iron Tide", "gb", {{31, "Iron Tide.zip", one.size()}}},
                      {4, "Lantern Bay", "gb", {{41, "Lantern Bay.7z", 90000}}}};
    ps3.serve_as(ps3.site.games[0], small);
    ps3.serve_as(ps3.site.games[1], several);
    ps3.serve_as(ps3.site.games[2], one);
    ps3.downloads.chunk = MB;
    ps3.start().open_platform("Game Boy").press({Key::Right, Key::Right, Key::Right, Key::Ok});
    preview.draw("game-7z", ps3);
    ps3.press({Key::Back, Key::Left, Key::Ok});
    preview.draw("game-zipped", ps3);
    ps3.press({Key::Back, Key::Left, Key::Left}).select_games(3).press({Key::Downloads, Key::Ok});
    CHECK(ps3.view().kind == Kind::Downloads && ps3.view().rows.size() == 3);
    // Between its page and Downloads.
    ps3.press({Key::Left, Key::Up, Key::Right, Key::Back}).open_platform("Game Boy").press({Key::Right, Key::Right, Key::Ok});
    CHECK(ps3.view().title == "Iron Tide");
    ps3.press(Key::Downloads).go_to("Iron Tide");
    bool drawn = false;
    int reads = 0;
    ps3.files.before = [&](std::string_view call, const std::string& path) {
        if (drawn || call != "read" || !has(path, "Iron Tide") || ++reads % 32 != 0) return;
        ++ps3.clock;
        ps3.app->tick();
        const Row now = row(ps3.view(), "Iron Tide");
        if (now.step.text != "Unpacking" || now.step.percent < 45) return;
        drawn = true;
        preview.draw("downloads-unpacking", ps3);
        ps3.app->key(Key::Downloads);
        CHECK(ps3.view().title == "Iron Tide");
        while (ps3.app->work(Worker::Covers)) {}
        preview.draw("game-unpacking", ps3);
        ps3.app->key(Key::Downloads);
    };
    ps3.download();
    CHECK(drawn);
    ps3.files.before = nullptr;
    preview.draw("downloads-unpacked", ps3.go_to("Hollow Peak"));
}

// Each step with the longest names, first on a PS3 that has never finished a download.
void long_steps(Preview& preview) {
    for (const bool measured : {false, true}) {
        Ps3 ps3;
        set_up(ps3);
        ps3.files.files[data + "/reminded.txt"] = {"1", 1, true};
        if (measured) with_speeds(ps3);
        ps3.site.platforms = R"([{"id":4,"slug":"gb","name":"Game Boy","rom_count":2}])";
        const std::string zip = zip_of({{"One.gb", bytes(32 * MB, 1), 0}}), file = "The Extraordinarily Long Voyage of the Little Paper Boat - Complete Harbour Edition";
        ps3.site.games = {{1, longName, "gb", {{11, file + " (Europe) (En,Fr,De,Es,It).zip", zip.size()}, {12, file + ".gb", MB}}},
                          {2, "Winter Signal", "gb", {{21, "Winter Signal.gb", 900 * MB}}}};
        ps3.serve_as(ps3.site.games[0], zip);
        ps3.downloads.served[rb::file_address(origin, 1, 12, file + ".gb")] = {bytes(MB, 2)};
        ps3.downloads.chunk = MB;
        ps3.start().open_platform("Game Boy").select_games(2).press({Key::Downloads, Key::Ok});
        const std::string end = measured ? "" : "-first-time";
        std::set<std::string> drawn;
        const auto look = [&] {
            ++ps3.clock;
            ps3.app->tick();
            const Row now = ps3.view().rows.at(0);
            if (now.step.percent < 30 || now.step.percent > 95 || !drawn.insert(now.step.text).second) return;
            preview.draw("long-" + rb::lower(now.step.text.substr(0, now.step.text.find(','))) + end, ps3);
        };
        int calls = 0;
        ps3.downloads.beforeSink = [&](size_t) { look(); };
        ps3.files.before = [&](std::string_view call, const std::string& path) {
            if (call == "read" && has(path, file) && ++calls % 32 == 0) look();
        };
        ps3.app->work(Worker::Downloads);
        CHECK(drawn.contains("Checking") && drawn.contains("Unpacking") && drawn.contains("Downloading, file 1 of 2"));
    }
}

// The card in each state of a game, and the game's page that it opens.
void options_card(Preview& preview) {
    Ps3 ps3;
    set_up_ps3(ps3);
    ps3.site.games[3].name = longName;
    const std::string extra = rb::file_address(origin, 4, 42, extraPackage);
    ps3.downloads.refuses[extra] = FetchEnd::Missing;
    ps3.start().open_platform("PlayStation 3").select_games(5).press(Key::Downloads).go_to("Download").press(Key::Ok);
    CHECK(ps3.view().rows.size() == 5);
    preview.draw("options-waiting", ps3.go_to(longName).press(Key::Search));
    ps3.press({Key::Back, Key::Select, Key::Ok, Key::Search});  // all paused, and only this one goes on
    ps3.downloads.beforeSink = [&](size_t sent) {
        if (sent % (8 * MB) != 0) return;
        ++ps3.clock;
        ps3.app->tick();
        if (sent != 40 * MB) return;
        preview.draw("options-running", ps3);
        ps3.app->key(Key::Ok);
    };
    ps3.download();
    preview.draw("options-paused", ps3.press({Key::Search, Key::Down, Key::Down}));
    preview.draw("options-remove", ps3.press(Key::Ok));
    ps3.downloads.beforeSink = nullptr;
    ps3.press({Key::Ok, Key::Search, Key::Ok}).download();
    preview.draw("options-needs-attention", ps3.press(Key::Search));
    ps3.press(Key::Down).app->key(Key::Ok);
    preview.draw("options-page-loading", ps3);
    preview.draw("options-page", ps3.settle());
    const std::vector<Game> games = std::exchange(ps3.site.games, {});
    preview.draw("options-page-gone", ps3.press({Key::Back, Key::Search, Key::Down, Key::Ok}));
    ps3.site.games = games;
    ps3.downloads.refuses.clear();
    ps3.press({Key::Back, Key::Search, Key::Ok}).download();
    preview.draw("options-finished", ps3.press(Key::Search));
    CHECK(ps3.view().title == longName && ps3.view().rows.size() == 2);
}

// Making room for Iron Tide.
void put_file(Ps3& ps3, const std::string& path, const std::string& content) { ps3.files.files[path] = {content, content.size(), true}; }
void making_room(Preview& preview) {
    const std::string isos = "/dev_hdd0/PS3ISO/";
    // MB stands for GB here: free is what is over the 1 GB that always stays free.
    const auto set_up_room = [&](Ps3& ps3, uint64_t free) {
        set_up(ps3);
        ps3.files.files[data + "/reminded.txt"] = {"1", 1, true};
        ps3.site.platforms = R"([{"id":1,"slug":"ps3","name":"PlayStation 3","rom_count":4},{"id":11,"slug":"nds","name":"Nintendo DS","rom_count":1},
            {"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":1}])";
        ps3.site.games = {{1, "Iron Tide", "ps3", {{11, "Iron Tide.iso", 74 * MB / 10}}},
                          {2, "Stone Valley", "ps3", {{21, "Stone Valley.iso", 41 * MB / 10}}},
                          {3, "Lost Lake", "ps3", {{31, "Lost Lake.pkg", 9 * MB / 10}}},
                          {4, "Cloud Courier", "nds", {{41, "Cloud Courier.nds", 64 * 1024}}},
                          {5, "Other", "psp", {{51, "Other.iso", 3 * MB}}}};
        ps3.start();
        ps3.files.space = GB + free;
    };
    const auto put_all = [&](Ps3& ps3) {
        put_file(ps3, "/dev_hdd0/packages/Brick Harbor.pkg", a_package({.size = 2 * MB}));
        put_file(ps3, "/dev_hdd0/packages/Lost Lake.pkg", a_package({.id = "UP9999-BLUS00002_00-MADEUPGAME000002", .size = 9 * MB / 10}));
        put_file(ps3, isos + "Stone Valley.iso", a_disc(41 * MB / 10));
        put_file(ps3, "/dev_hdd0/PSPISO/River Kings.iso", a_disc(13 * MB / 10));
        put_file(ps3, "/dev_hdd0/salsads/Cloud Courier.nds", std::string(64 * 1024, 'n'));
        put_file(ps3, "/dev_hdd0/game/BLUS00001/PARAM.SFO", a_sfo("BLUS00001"));
        put_file(ps3, "/dev_hdd0/game/BLUS00001/USRDIR/EBOOT.BIN", "program");
    };
    const auto open = [](Ps3& ps3) -> Ps3& { return ps3.open_platform("PlayStation 3").press({Key::Ok, Key::Ok}); };
    const std::string server = "https://";
    {
        Ps3 ps3;
        set_up_room(ps3, 32 * MB / 10);
        put_all(ps3);
        ps3.open_platform("PlayStation 3").press(Key::Ok).app->key(Key::Ok);
        ps3.app->work(Worker::Jobs);  // the look at the game's own place
        CHECK(ps3.view().kind == Kind::Room && ps3.view().waiting);
        preview.draw("room-looking", ps3);
        preview.draw("room-nothing-ticked", ps3.settle());
        preview.draw("room-not-enough", ps3.go_to("Stone Valley").press({Key::Ok, Key::Select}));
        ps3.go_to("Brick Harbor").press(Key::Ok).go_to("Stone Valley");
        CHECK(ps3.view().space && ps3.view().space->enough);
        preview.draw("room-enough", ps3);
        preview.draw("room-question", ps3.go_to("River Kings").press({Key::Ok, Key::Select}));
        preview.draw("room-menu-marks-downloads", ps3.press(Key::Back));
        preview.draw("room-agreed", ps3.press(Key::Select).go_to("Delete and download").press(Key::Ok));
    }
    {
        Ps3 ps3;  // a server that is away, long names and many files
        set_up_room(ps3, 32 * MB / 10);
        put_all(ps3);
        ps3.site.games[0].name = longName;
        ps3.start();
        for (int i = 0; i < 9; ++i)
            put_file(ps3, "/dev_hdd0/PSPISO/" + std::string(i % 2 ? longName : "Paper Boat") + " " + std::to_string(i) + " (Europe) (En,Fr,De,Es,It).iso", a_disc(MB + static_cast<size_t>(i) * 90000));
        ps3.open_platform("PlayStation 3").press(Key::Ok);
        for (int i = 0; i < 6 && ps3.view().title != longName; ++i) ps3.press({Key::Back, Key::Right, Key::Ok});
        CHECK(ps3.view().title == longName);
        ps3.site.nets[server] = rb::Net::Offline;
        ps3.files.before = [&](std::string_view call, const std::string& path) {
            if (call == "list" && has(path, "PSXISO")) ps3.files.failAt = ps3.files.calls + 1;
        };
        put_file(ps3, "/dev_hdd0/PSXISO/a.iso", a_disc());
        ps3.press(Key::Ok);
        ps3.files.before = nullptr;
        preview.draw("room-server-away-long-names", ps3.press({Key::Down, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down}));
        for (int i = 0; i < 14; ++i) ps3.press({Key::Ok, Key::Up});
        preview.draw("room-question-unknown", ps3.press(Key::Select));
        preview.draw("room-question-names", ps3.press({Key::Up, Key::Previous, Key::Previous}));
    }
    {
        Ps3 ps3;
        set_up_room(ps3, 32 * MB / 10);
        std::erase_if(ps3.files.files, [](const auto& file) { return has(file.first, "/dev_hdd0/ROMS/"); });
        open(ps3);
        CHECK(ps3.view().kind == Kind::Room && ps3.view().rows.empty() && !ps3.view().waiting);
        preview.draw("room-empty", ps3);
    }
    {
        Ps3 ps3;  // twelve that would be gone for good, some with long names
        set_up_room(ps3, 32 * MB / 10);
        for (int i = 10; i < 22; ++i)
            put_file(ps3, "/dev_hdd0/PSPISO/" + std::string(i % 3 ? "Paper Boat" : longName) + " (Europe) (Rev " + std::to_string(i) + ").iso", a_disc(MB));
        open(ps3);
        for (int i = 10; i < 22; ++i) ps3.go_to("(Rev " + std::to_string(i) + ")").press(Key::Ok);
        preview.draw("room-names-that-end-differently", ps3);
        ps3.press(Key::Select);
        CHECK(ps3.view().title == "Delete 12 files?");
        preview.draw("room-question-many", ps3);
        preview.draw("room-question-many-yes", ps3.press(Key::Down));
    }
    {
        Ps3 ps3;  // a zip that isn't here yet
        set_up_room(ps3, 25 * MB / 10);
        put_all(ps3);
        ps3.site.platforms = R"([{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":1}])";
        ps3.site.games = {{1, "Amber Road", "snes", {{11, "Amber Road.zip", 26 * MB / 10}}}};
        ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Ok});
        CHECK(ps3.view().kind == Kind::Room);
        for (const char* name : {"Stone Valley", "Brick Harbor", "River Kings"}) ps3.go_to(name).press(Key::Ok);
        CHECK(ps3.view().space && ps3.view().space->state == "Probably enough space");
        preview.draw("room-probably-enough", ps3);
        preview.draw("room-question-estimated", ps3.press(Key::Select));
    }
    Ps3 ps3;  // several games
    set_up_room(ps3, 6 * MB);
    put_file(ps3, "/dev_hdd0/PSPISO/River Kings.iso", a_disc(13 * MB / 10));
    preview.draw("room-summary", ps3.open_platform("PlayStation 3").select_games(3).press(Key::Downloads));
}

void many_downloads(Preview& preview) {
    Ps3 ps3;
    set_up(ps3);
    const auto uncovered = std::ranges::find(ps3.site.games, "Copper Jungle", &Game::name);
    ps3.site.replies["/covers/" + std::to_string(uncovered->id) + ".png"] = {404, ""};
    ps3.open_platform("Super Nintendo").select_games(22).press({Key::Downloads, Key::Ok});
    CHECK(ps3.view().kind == Kind::Downloads);
    times(ps3, Key::Down, 13);
    preview.draw("downloads-scrolled", ps3);
    preview.draw("downloads-menu", ps3.press(Key::Back));

    // Finished ones below the others, first with all the hints that there can be.
    for (Game& game : ps3.site.games) game.files[0].size = 90000;
    ps3.files.files.erase(queueFile);
    ps3.serve();
    const Game& missing = ps3.site.games.at(3);
    ps3.downloads.refuses[rb::file_address(origin, missing.id, missing.files[0].id, missing.files[0].name)] = FetchEnd::Missing;
    ps3.start().open_platform("Super Nintendo").select_games(16).press({Key::Downloads, Key::Ok}).go_to(missing.name);
    ps3.downloads.chunk = 9000;
    ps3.downloads.beforeSink = [&](size_t sent) {
        ++ps3.clock;
        ps3.app->tick();
        if (ps3.downloads.fetches.size() < 6 || sent < 45000) return;
        preview.draw("downloads-finished-below", ps3);
        ps3.press(Key::Select);
        preview.draw("downloads-finished-below-paused", ps3);
    };
    ps3.app->work(Worker::Downloads);
    preview.draw("downloads-cleared", ps3.press(Key::ChangeView));
}

void on_this_ps3(Preview& preview) {
    Ps3 ps3;
    set_up(ps3);
    ps3.open_platform("Super Nintendo").press({Key::Select, Key::Right, Key::Right, Key::Select, Key::Down, Key::Select});
    preview.draw("library-selected", ps3);
    ps3.press({Key::Up, Key::Ok});
    preview.draw("game", ps3);
    ps3.press({Key::Back, Key::Downloads});
    preview.draw("summary", ps3);
    ps3.press(Key::Ok);
    preview.draw("downloads", ps3);
}

void long_name(Preview& preview) {
    Ps3 ps3;
    set_up(ps3);
    go_to_game(ps3.open_platform("Super Nintendo"), longName);
    preview.draw("library-long-name", ps3);
    preview.draw("game-long-name", ps3.press(Key::Ok));
    ps3.press({Key::Ok, Key::Ok});
    preview.draw("downloads-long-name", ps3);
}

void waiting_and_failing(Preview& preview) {
    Ps3 ps3;
    set_up(ps3);
    ps3.open_platform("Super Nintendo");
    for (int i = 0; i < 6; ++i) ps3.app->key(Key::Next);
    preview.draw("library-loading", ps3);
    ps3.site.nets["https://"] = rb::Net::Offline;
    preview.draw("library-failed", ps3.settle());
    ps3.site.nets["https://"] = rb::Net::BadCertificate;
    preview.draw("library-certificate", ps3.press(Key::Ok));

    // At an address without a name the advice is longer.
    rb::save_account(ps3.files, {"https://192.0.2.7:443", oldToken, "device-7", std::string(32, 'a'), 40});
    ps3.site.nets.clear();
    ps3.start().open_platform("Super Nintendo");
    ps3.site.nets["https://"] = rb::Net::BadCertificate;
    times(ps3, Key::Next, 6);
    preview.draw("library-certificate-address", ps3);
}

}  // namespace

int main(int count, char** arguments) {
    if (count != 2 || SDL_SetMemoryFunctions(sdl_malloc, sdl_calloc, sdl_realloc, sdl_free) != 0 || SDL_Init(0) != 0) return 2;
    try {
        Preview preview(arguments[1]);
        little_memory(preview);
        home(preview);
        pairing(preview);
        library(preview);
        library_as_a_list(preview);
        sorting(preview);
        on_this_ps3(preview);
        long_name(preview);
        waiting_and_failing(preview);
        many_downloads(preview);
        game_pages(preview);
        downloads(preview);
        options_card(preview);
        making_room(preview);
        zips(preview);
        long_steps(preview);
    } catch (const std::exception& error) {
        std::printf("threw: %s\n", error.what());
        return 1;
    }
    return check::failed ? 1 : 0;
}
