// Every page of the PSP's app and its states, made by the real App, for layout_test.cpp and preview.cpp. All names are made up.
#pragma once
#include "../../core/source/disc_ids.hpp"
#include "../../core/source/favourites.hpp"
#include "../../core/source/play_with.hpp"
#include "../../core/source/played.hpp"
#include "../pngs.hpp"
#include "app_tools_psp.hpp"
#include "ending.hpp"
#include "layout.hpp"
#include "notices.hpp"
#include "pictures.hpp"
#include "update_server.hpp"
#include "rb/name.hpp"

#include <cmath>
#include <fstream>
#include <iterator>
#include <map>

struct Shot {
    std::string name;
    View view;
    layout::Around around;
    std::map<std::string, std::string> files;  // of covers and icons, by their names
};

// A sun over hills, in one of a few palettes, in the shape of most covers. Some are square.
inline std::string a_cover(int game) {
    constexpr uint32_t palettes[][3] = {{0xB83F2A, 0xF2A53F, 0x2C1022}, {0x2C4160, 0x8DB4E8, 0x0F1A28}, {0x2F7D4C, 0x9BD27A, 0x10281E},
                                        {0x3A2A80, 0x8D6AE8, 0x0F0A28}, {0xA62A50, 0xFF9D7D, 0x2A0A1C}};
    const auto& [sky, sun, hills] = palettes[static_cast<size_t>(game) % std::size(palettes)];
    const int w = 200, h = game % 7 == 3 ? 200 : 300;
    std::string rows;
    for (int y = 0; y < h; ++y) {
        rows += '\0';
        for (int x = 0; x < w; ++x) {
            const double hill = h * (0.62 + 0.13 * std::sin((x + game * 37) / (18.0 + game % 5 * 6)));
            const uint32_t color = y > hill ? hills : std::hypot(x - 60 - game * 29 % 90, y - h * 0.4) < 40 ? sun : sky;
            for (const int shift : {16, 8, 0}) rows += static_cast<char>(color >> shift & 255);
        }
    }
    return png(static_cast<uint32_t>(w), static_cast<uint32_t>(h), rows);
}
// A game's own ICON0.PNG: a moon over the sea.
inline std::string an_icon0(int kind) {
    constexpr uint32_t skies[] = {0x18324F, 0x51305E, 0x7A3B2E};
    constexpr int w = 144, h = 80;
    std::string rows;
    for (int y = 0; y < h; ++y) {
        rows += '\0';
        for (int x = 0; x < w; ++x) {
            const bool sea = y > 54 + 2 * std::sin(x / 6.0);
            const uint32_t color = sea ? 0x0C1B2A : std::hypot(x - 40 - kind * 30, y - 30) < 16 ? 0xF4E8C0 : skies[static_cast<size_t>(kind) % std::size(skies)];
            for (const int shift : {16, 8, 0}) rows += static_cast<char>(color >> shift & 255);
        }
    }
    return png(w, h, rows);
}
// A game pad that no console ever had.
inline std::string an_icon(size_t kind) {
    constexpr uint32_t bodies[] = {0xD8D8DC, 0x6A5ACD, 0x9A2F3A, 0x3E7A5A, 0x101114};
    constexpr int side = 128;
    std::string rows;
    for (int y = 0; y < side; ++y) {
        rows += '\0';
        for (int x = 0; x < side; ++x) {
            const auto disc = [&](double cx, double cy, double radius) { return std::hypot(x - cx, y - cy) < radius; };
            const bool inside = (x > 30 && x < 98 && y > 36 && y < 84) || disc(31, 64, 28) || disc(97, 64, 28);
            const bool cross = (std::abs(x - 33) < 4 && std::abs(y - 60) < 12) || (std::abs(y - 60) < 4 && std::abs(x - 33) < 12);
            const uint32_t color = cross ? 0x5A5F68 : disc(90, 66, 5) ? 0xE0B040 : disc(102, 56, 5) ? 0x50B0E0 : bodies[kind % std::size(bodies)];
            for (const int shift : {16, 8, 0}) rows += static_cast<char>(color >> shift & 255);
            rows += static_cast<char>(inside ? 255 : 0);
        }
    }
    return png(side, side, rows, rgba);
}

inline std::string file_text(const char* path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), {}};
}

struct Sample : Psp {
    explicit Sample(bool paired = true, bool more = false) : Psp(paired) {
        downloads.chunk = 100'000;
        packCover = [](const std::string& file, bool& later) { return pack_cover(file, later); };
        unpackCover = [](const std::string& file, bool& later) { return cover_to_show(file, later); };
        files.space = 640 * MB;
        site.icon = [](const std::string& url) -> rb::Reply {
            if (has(url, "lynx")) return {404, ""};
            return {200, an_ico(an_icon(std::hash<std::string>{}(url)))};
        };
        site.picture = [](const std::string& url) {
            static std::map<int, std::string> covers;  // packing one takes long
            std::string& cover = covers[std::atoi(url.c_str() + url.rfind('/') + 1)];
            if (cover.empty()) cover = a_cover(std::atoi(url.c_str() + url.rfind('/') + 1));
            return cover;
        };
        site.replies["/covers/16.png"] = {404, ""};
        std::string all;
        int id = 20;
        const auto platform = [&](const char* slug, const char* name, int games) {
            const int number = std::string(slug) == "psp" ? 10 : std::string(slug) == "snes" ? 2 : id++;
            all += std::string(all.empty() ? "" : ",") + R"({"id":)" + std::to_string(number) + R"(,"slug":")" + slug + R"(","name":")" + name +
                   R"(","rom_count":)" + std::to_string(games) + "}";
        };
        platform("psp", "PlayStation Portable", 403);
        platform("genesis", "Mega Drive", 1020);
        platform("gamegear", "Game Gear", 428);
        platform("wonderswan", "WonderSwan", 228);
        platform("gba", "Game Boy Advance", 1017);
        platform("snes", "Super Nintendo", 1350);
        platform("nes", "Nintendo Entertainment System", 808);
        platform("lynx", "Atari Lynx", 270);
        if (more) {
            platform("ps2", "PlayStation 2", 61);
            platform("gb", "Game Boy", 88);
            platform("sms", "Sega Master System/Mark III", 53);
        }
        site.platforms = "[" + all + "]";

        site.games.clear();
        const std::pair<const char*, uint64_t> named[] = {{"Copper Bakery", 740 * MB},   {"Copper Detective", 831 * MB}, {"Crystal Harbour", 1229 * MB},
                                                          {"Dawn Riders", 612 * MB},     {"Deep Signal", 388 * MB},
                                                          {"Desert Post: The Very Long Road Home and Back", 1536 * MB}, {"Drift Garden", 380 * MB},
                                                          {"Échos d'été", 420 * MB},     {"Güneş Işığı: Çığ Yolu", 512 * MB}};
        for (const auto& [name, size] : named) add(name, size);
        for (const char* first : {"Fallen", "Glass", "Little", "Quiet", "Silver"})
            for (const char* second : {"Airfield", "Bakery", "Canyon", "Foundry", "Highway"}) add(std::string(first) + " " + second, 700 * MB);
        add("Copper Kid", 1 * MB, "snes", ".zip");
        add("Copper Kid 2", 2 * MB, "snes", ".zip");
        put("ms0:/ISO/CAT_PSP/Drift Garden.iso", an_iso("", 40'000));
        put("ms0:/ISO/CAT_PSP/Copper Bakery.iso", an_iso("", 7'400'000));
        files.write_atomic(foldersFile, "folders 1\ndrive\tms0:\ndiscs\tms0:/ISO/CAT_PSP\nps1\tms0:/PSP/GAME/CAT_PSX\nend\n");
    }
    // Keeps them in the order of their names, as the server gives them.
    Game& add(const std::string& name, uint64_t size, const std::string& slug = "psp", const std::string& ending = ".iso") {
        Psp::add(name, size, slug, ending);
        std::ranges::sort(site.games, {}, &Game::name);
        return *std::ranges::find(site.games, name, &Game::name);
    }
    // A game that really is downloaded, so it is small.
    Sample& small(const std::string& name, uint64_t size, const std::string& slug = "psp") {
        const Game& game = add(name, size, slug, slug == "psp" ? ".iso" : ".sfc");
        downloads.served[rb::file_address(origin, game.id, game.files[0].id, game.files[0].name)] = {bytes(size, game.id)};
        return *this;
    }
    Sample& open() {
        start();
        open_platform("PSP");
        return *this;
    }
    Sample& home() {
        for (int i = 0; i < 5 && view().kind != Kind::Home; ++i) press(Key::Back);
        return *this;
    }
    Shot shot(const std::string& name, layout::Around around = {.battery = 80}) const {
        Shot shot{name, view(), std::move(around), {}};
        const View& page = shot.view.under.empty() ? shot.view : shot.view.under.front();
        for (const Cell& cell : page.cells) shot.files[cell.cover] = app->cover(cell.cover);
        for (const Tile& tile : page.tiles) shot.files[tile.icon] = app->icon(tile.icon);
        for (const Tile& tile : page.tiles)
            if (!tile.cover.empty()) shot.files[tile.cover] = app->cover(tile.cover);
        return shot;
    }
};

// Several sizes of the games that Room lists, and the games to download.
inline void fill_room(Sample& psp, bool zips = false) {
    const std::pair<const char*, size_t> here[] = {{"Desert Post: The Very Long Road Home and Back", 15}, {"Harbour Lights", 14}, {"Paper Kingdom", 11},
                                                   {"Moon Courier", 10}, {"Silent Orchard", 9}, {"Tin Soldiers", 8}, {"Old Post", 3}};
    for (const auto& [name, size] : here) {
        psp.put(std::string("ms0:/ISO/CAT_PSP/") + name + ".iso", an_iso("", size * MB));
        if (std::string(name) != "Paper Kingdom" && std::string(name) != "Old Post") psp.add(name, size * MB);
    }
    psp.add("Old Post", 3 * MB, "psp", ".7z");
    if (zips) psp.add("Star Garden", 12 * MB, "snes", ".zip");
    else psp.add("Star Garden", 24 * MB);
    psp.files.space = rb::spareBytes + 2 * MB;
}

inline std::vector<Shot> all_shots() {
    std::vector<Shot> shots;
    const auto keep = [&](const Sample& psp, const char* name, layout::Around around = {.battery = 80}) { shots.push_back(psp.shot(name, std::move(around))); };
    using layout::Wifi;

    // ---- The first start
    {
        Sample psp(false);
        psp.files.files.erase(foldersFile);
        psp.start();
        keep(psp, "address");
        psp.pair_with("not an address at all");
        keep(psp, "address-wrong", {.wifi = Wifi::Joining});
        psp.pair_with("romm.example.com");
        keep(psp, "pairing");
        psp.pass(700);
        keep(psp, "pairing-expired", {.wifi = Wifi::Off});
        psp.press(Key::Ok);
        psp.site.polls = {"approved"};
        psp.app->tick();
        for (int i = 0; i < 6; ++i) {
            ++psp.clock;
            psp.app->tick();
            psp.app->work(Worker::Jobs);
            if (psp.view().title == "Where games go") break;
        }
        keep(psp, "first-folders-looking");
        psp.settle();
        keep(psp, "first-folders");
    }
    {
        Sample psp(false);
        psp.site.nets["https://"] = rb::Net::Offline;
        psp.start().pair_with("romm.example.com");
        keep(psp, "http-question");
    }

    // ---- Finding games
    {
        Sample psp(true, true);
        psp.start();
        keep(psp, "home");
        psp.to_tab("Settings").go_to("Show all consoles").press({Key::Ok, Key::Back});
        psp.go_to_tile("PlayStation 2");
        keep(psp, "home-not-usable", {.wifi = Wifi::Off});
    }
    {
        Sample psp;
        psp.site.hold = false;
        psp.app.reset();
        psp.start();
        psp.site.nets[origin] = rb::Net::Offline;
        psp.app->key(Key::Right);
        psp.app->key(Key::Ok);
        psp.settle();
        keep(psp, "library-problem");
        psp.start();
        keep(psp, "home-offline", {.wifi = Wifi::Off});
        psp.site.nets.clear();
        psp.start();
        psp.site.nets[origin] = rb::Net::Offline;
        psp.press({Key::Search}).type("Copper");
        keep(psp, "home-search-failed");
    }
    {
        Sample psp;
        psp.start();
        psp.app->key(Key::Right);
        psp.app->key(Key::Ok);
        keep(psp, "library-opening");
        psp.settle();
        keep(psp, "library-start");
        psp.small("Dusk Riders", 1'000'000).open().to_game("Dusk Riders").press({Key::Ok, Key::Ok});
        bool seen = false;
        psp.downloads.onChunk = [&](size_t sent) {
            if (sent != 400'000 || std::exchange(seen, true)) return;
            ++psp.clock;
            psp.app->tick();
            psp.press({Key::Back, Key::Back});
            for (const char* name : {"Copper Detective", "Deep Signal"}) psp.to_game(name).press(Key::Select);
            psp.to_game("Copper Detective");
            keep(psp, "library-cover");
            psp.press(Key::ChangeView);
            keep(psp, "library-list");
            psp.to_game("Dusk Riders");
            keep(psp, "library-list-end");
            psp.press(Key::ChangeView);
            keep(psp, "library-cover-end");
            psp.press(Key::Sort);
            keep(psp, "sort-and-filter");
            psp.press(Key::Ok);
            keep(psp, "sort-by");
            psp.press({Key::Back, Key::Back});
        };
        psp.download();
        CHECK(seen);
    }

    // ---- My games
    {
        Sample psp;
        psp.startsGames = true;
        const auto files = psp.files.files;
        std::erase_if(psp.files.files, [](const auto& file) { return !file.first.starts_with(data) && (has(file.first, "/ISO/") || has(file.first, "/GAME/") || has(file.first, "/ROMs/")); });
        psp.start().open_platform("My games");
        keep(psp, "my-games-none");
        psp.app->stop();
        psp.settle();
        for (const auto& [path, file] : files) psp.files.files.try_emplace(path, file);
        psp.put("ms0:/ROMs/snes/Copper Kid.zip", std::string(MB, 'k'));
        psp.put("ms0:/ISO/CAT_PSP/Desert Post: The Very Long Road Home and Back.iso", an_iso("", 1 * MB));
        for (const char* name : {"Glass Canyon", "Quiet Highway", "Silver Bakery", "Little Foundry", "Fallen Airfield"}) psp.put(std::string("ms0:/ISO/CAT_PSP/") + name + ".iso", an_iso("", 40'000));
        psp.app->stop();
        psp.settle();
        psp.start().open_platform("Super Nintendo").press(Key::Back).open_platform("PSP");
        while (psp.view().first + psp.view().cursor + 1 < psp.view().total) psp.press(Key::Next);
        psp.home();
        for (int i = 0; i < 5; ++i) psp.press(Key::Up).press(Key::Left);
        keep(psp, "my-games-tile");
        psp.press(Key::Ok);
        psp.to_game("Quiet Highway");
        keep(psp, "my-games-cover");
        psp.press(Key::ChangeView);
        keep(psp, "my-games-list", {.wifi = Wifi::Off});
        psp.press(Key::Ok);
        keep(psp, "my-games-game", {.wifi = Wifi::Off});
        psp.press({Key::Back, Key::Sort});
        keep(psp, "my-games-sort-and-filter");
        psp.press(Key::Ok);
        keep(psp, "my-games-sort-by");
        psp.press({Key::Back, Key::Down, Key::Ok});
        keep(psp, "my-games-consoles");
        psp.press({Key::Down, Key::Down, Key::Ok, Key::Back});
        keep(psp, "my-games-filtered");
        psp.press(Key::ChangeView).press(Key::Search).type("canyon");
        keep(psp, "my-games-nothing-found");
        psp.press(Key::Sort).go_to("Clear filters").press({Key::Ok, Key::Back});
        keep(psp, "my-games-search");
        psp.press(Key::Back);
        psp.to_game("Glass Canyon").press(Key::Ok);
        psp.files.files.erase("ms0:/ISO/CAT_PSP/Glass Canyon.iso");
        psp.press(Key::Ok);
        keep(psp, "my-games-gone");
        psp.press(Key::Back);
        psp.files.before = [&](std::string_view call, const std::string& path) {
            if (call == "list" && has(path, "ISO")) psp.files.noDrives.insert("ms0:");
        };
        psp.app->hold("sleep");
        psp.app->hold("");
        psp.settle();
        psp.files.before = nullptr;
        keep(psp, "my-games-no-stick");
        psp.home();
        keep(psp, "my-games-tile-no-stick");
        psp.files.noDrives.clear();
        psp.pass(12);
        psp.app->stop();
        psp.settle();
        std::erase_if(psp.files.files, [](const auto& file) { return has(file.first, "/lists/"); });
        psp.site.nets[origin] = rb::Net::Offline;
        psp.start();
        keep(psp, "home-no-consoles", {.wifi = Wifi::Off});
        psp.make();
        psp.app->key(Key::Ok);
        keep(psp, "my-games-loading");
    }
    // Continue
    {
        Sample psp(true, true);
        psp.startsGames = true;
        psp.extraMemoryOff = [] { return false; };
        const std::string longOne = "Desert Post: The Very Long Road Home and Back";
        psp.put("ms0:/ISO/CAT_PSP/" + longOne + ".iso", an_iso("", 1 * MB));
        psp.put("ms0:/ISO/lighthouse.iso", a_named_disc("Lighthouse Keeper", "", an_icon0(0)));
        psp.put("ms0:/ISO/umi.iso", a_named_disc("\u6d77\u306e\u7269\u8a9e"));
        psp.start().open_platform("PSP");
        while (psp.view().first + psp.view().cursor + 1 < psp.view().total) psp.press(Key::Next);
        const auto close = [&] {
            psp.app->stop();
            while (psp.app->work(Worker::Jobs)) {}
        };
        const auto play = [&](const std::string& name) {
            psp.home();
            psp.open_platform("My games");
            psp.to_game(name).press({Key::Ok, Key::Ok});
            CHECK(psp.app->take_start());
            close();
            psp.start();
            for (int i = 0; i < 3; ++i) psp.view();
        };
        play("umi");
        keep(psp, "continue-no-cover");
        play(longOne);
        keep(psp, "continue-long-name");
        play("Lighthouse Keeper");
        keep(psp, "continue-own-picture");
        play("Copper Bakery");
        keep(psp, "continue");
        psp.press(Key::Right);
        keep(psp, "continue-not-chosen");
        psp.press(Key::Left);
        psp.app->key(Key::Ok);
        keep(psp, "continue-looking");
        psp.settle();
        keep(psp, "continue-starting");
        close();
        psp.start();
        play("Lighthouse Keeper");
        play(longOne);
        psp.files.files.erase("ms0:/ISO/CAT_PSP/" + longOne + ".iso");
        psp.press(Key::Ok);
        keep(psp, "continue-gone");
        close();
        std::erase_if(psp.files.files, [](const auto& file) { return has(file.first, "/lists/"); });
        psp.site.nets[origin] = rb::Net::Offline;
        psp.start();
        for (int i = 0; i < 3; ++i) psp.view();
        keep(psp, "continue-no-consoles", {.wifi = Wifi::Off});
        psp.files.files.erase("ms0:/ISO/lighthouse.iso");
        psp.press(Key::Ok);
        keep(psp, "continue-no-consoles-gone", {.wifi = Wifi::Off});
    }
    // Those that aren't in RomM
    {
        Sample psp;
        psp.startsGames = true;
        psp.put("ms0:/ROMs/snes/Copper Kid.zip", std::string(MB, 'k'));
        psp.put("ms0:/ROMs/snes/Paper Lanterns (Europe) (En,Fr,De).sfc", std::string(MB, 'k'));
        psp.put("ms0:/ISO/lighthouse.iso", a_named_disc("Lighthouse Keeper", "", an_icon0(0)));
        psp.put("ms0:/ISO/CAT_PSP/long.cso", a_cso(a_named_disc("The Extraordinarily Long Voyage of the Little Paper Boat to the North", "", an_icon0(1))));
        psp.put("ms0:/ISO/f\u0131rt\u0131na.iso", a_named_disc("G\u00fcne\u015fli \u0130skele: K\u0131\u015f"));
        psp.put("ms0:/ISO/umi.iso", a_named_disc("\u6d77\u306e\u7269\u8a9e", "", an_icon0(2)));
        psp.put("ms0:/ISO/damaged (E) [!].iso", "nothing");
        psp.put("ms0:/PSP/GAME/PaintBox/EBOOT.PBP", an_eboot_with("MG", "Paint Box", an_icon0(1)));
        psp.put("ms0:/PSP/GAME/PaintBox/data.bin", "x");
        psp.start().open_platform("My games");
        keep(psp, "my-games-own-not-known");
        psp.home();
        psp.open_platform("Super Nintendo").press(Key::Back).open_platform("PSP");
        while (psp.view().first + psp.view().cursor + 1 < psp.view().total) psp.press(Key::Next);
        psp.home();
        psp.open_platform("My games");
        psp.to_game("Lighthouse Keeper");
        keep(psp, "my-games-own-cover");
        for (const char* name : {"The Extraordinarily Long Voyage of the Little Paper Boat to the North", "Paper Lanterns", "Paint Box"}) {
            psp.to_game(name).press(Key::Ok);
            keep(psp, "my-games-own-page");
            psp.press(Key::Back);
        }
        keep(psp, "my-games-own-program");
        psp.press(Key::ChangeView);
        keep(psp, "my-games-own-list");
        psp.press(Key::ChangeView).press(Key::Sort).go_to("Not in RomM").press(Key::Ok);
        keep(psp, "my-games-own-filter");
        psp.go_to("Console").press(Key::Ok);
        keep(psp, "my-games-own-consoles");
        psp.go_to("PlayStation Portable").press({Key::Ok, Key::Back});
        keep(psp, "my-games-own-filtered");
        psp.to_game("Lighthouse Keeper").press(Key::Ok);
        psp.files.files.erase("ms0:/ISO/lighthouse.iso");
        psp.press(Key::Ok);
        keep(psp, "my-games-own-gone");
    }
    // Favourites
    {
        const std::string longOne = "Desert Post: The Very Long Road Home and Back";
        Sample psp(true, true);
        psp.startsGames = true;
        psp.extraMemoryOff = [] { return false; };
        psp.put("ms0:/ISO/CAT_PSP/" + longOne + ".iso", an_iso("", 1 * MB));
        psp.put("ms0:/ISO/lighthouse.iso", a_named_disc("Lighthouse Keeper", "", an_icon0(0)));
        const auto mark = [&](const std::string& list, const std::string& name) {
            psp.home().open_platform(list);
            psp.to_game(name).press({Key::Ok, Key::Select});
        };
        psp.start();
        mark("PSP", longOne);
        keep(psp, "favourite-game-long");
        mark("PSP", "Crystal Harbour");
        keep(psp, "favourite-game");
        mark("Super Nintendo", "Copper Kid");
        keep(psp, "favourite-game-retro");
        mark("My games", "Lighthouse Keeper");
        keep(psp, "favourite-game-own");
        psp.home().open_platform("PSP");
        psp.press(Key::Sort).go_to("Favourites").press(Key::Ok);
        keep(psp, "favourite-library-filter");
        psp.press(Key::Back);
        keep(psp, "favourite-library-filtered");
        psp.press(Key::Sort).go_to("Clear filters").press({Key::Ok, Key::Back});
        psp.to_game("Dawn Riders");
        keep(psp, "favourite-library-cover");
        psp.press(Key::ChangeView);
        keep(psp, "favourite-library-list");
        psp.press(Key::ChangeView);
        psp.home();
        for (int i = 0; i < 5; ++i) psp.press(Key::Up).press(Key::Left);
        psp.press(Key::Right);
        keep(psp, "favourites-tile");
        psp.press(Key::Ok);
        keep(psp, "favourites-cover");
        psp.press(Key::ChangeView);
        keep(psp, "favourites-list", {.wifi = Wifi::Off});
        psp.press(Key::ChangeView).press(Key::Sort);
        keep(psp, "favourites-sort-and-filter");
        psp.press(Key::Back);
        psp.home().open_platform("My games");
        psp.press(Key::Sort).go_to("Favourites").press(Key::Ok);
        keep(psp, "favourites-my-games-filter");
        psp.press(Key::Back);
        keep(psp, "favourites-my-games-filtered");
        psp.home().open_platform("Favourites");
        psp.press(Key::Sort);
        psp.press(Key::Back);
        for (const char* name : {"Copper Kid", "Crystal Harbour", "Lighthouse Keeper"}) psp.to_game(name).press({Key::Ok, Key::Select, Key::Back});
        psp.to_game(longOne).press({Key::Ok, Key::Select, Key::Back});
        keep(psp, "favourites-none");
        psp.app->stop();
        psp.settle();
        rb::Favourites full;
        full.take("");
        for (int i = 0; i < static_cast<int>(rb::Favourites::most); ++i) full.add(rb::game_key(rb::server_mark(origin), 90'000 + i), {.id = 90'000 + i, .name = "Game", .platformSlug = "psp", .cover = "", .files = {}});
        CHECK(rb::write_favourites(psp.files, *full.to_write()));
        psp.start();
        mark("PSP", "Copper Bakery");
        keep(psp, "favourites-full");
    }

    // ---- Collections
    {
        Sample psp;
        const auto one = [](int id, const char* name, int games, const char* more = "") {
            return R"({"id":)" + std::to_string(id) + R"(,"name":")" + name + R"(","rom_count":)" + std::to_string(games) + more + "}";
        };
        std::string many;
        for (int i = 10; i < 24; ++i) many += "," + one(i, ("Shelf " + std::to_string(i)).c_str(), i * 3);
        psp.site.collections = "[" + one(1, "For the train", 7) + "," + one(2, "Büyülü ve çok uzun adlı bir koleksiyon, yolda oynamak için", 1004) + "," + one(3, "Favourites", 12) + "," + one(4, "Empty", 0) + many + "]";
        psp.site.smartCollections = "[" + one(1, "Added this year", 31) + "]";
        psp.add("Quiet Tower", 9000 * MB, "ps2", ".iso");
        psp.add("Quiet Tower 2", 9000 * MB, "ps2", ".iso");
        for (const char* name : {"Copper Bakery", "Copper Kid", "Dawn Riders", "Deep Signal", "Little Canyon", "Quiet Tower", "Quiet Tower 2"})
            std::ranges::find(psp.site.games, name, &Game::name)->collections = {"1"};
        psp.start();
        psp.press(Key::Right);
        keep(psp, "collections-tile");
        psp.press(Key::Ok);
        keep(psp, "collections");
        for (int i = 0; i < 30; ++i) psp.press(Key::Down);
        keep(psp, "collections-end");
        psp.go_to("Empty").press(Key::Ok);
        keep(psp, "collection-empty");
        psp.press(Key::Back).go_to("For the train").press(Key::Ok);
        keep(psp, "collection-covers");
        psp.app->key(Key::Sort);
        keep(psp, "collection-selecting");
        psp.settle();
        keep(psp, "collection-selected-covers");
        psp.press(Key::ChangeView);
        keep(psp, "collection-selected-list");
        psp.press(Key::Sort);
        keep(psp, "collection-list");
        psp.files.space = rb::spareBytes + 9000 * MB;
        psp.press(Key::Sort).press(Key::Downloads).press(Key::Ok);
        keep(psp, "collection-summary");
        psp.press(Key::Back);
        psp.files.space = rb::spareBytes + 900 * MB;
        psp.press(Key::Downloads).press(Key::Ok);
        keep(psp, "collection-room");
        psp.press(Key::Back);
        psp.site.nets[origin] = rb::Net::Offline;
        psp.press(Key::Back).go_to("Shelf 12").press(Key::Ok);
        keep(psp, "collection-not-saved", {.wifi = Wifi::Off});
        psp.site.nets.clear();
        psp.home();
        psp.site.replies["/api/collections"] = {403, "{}"};
        psp.open_platform("Collections");
        psp.press(Key::Back);
        psp.to_tab("Settings");
        keep(psp, "collections-pair-again");
    }
    {
        Sample psp;
        psp.site.collections = R"([{"id":1,"name":"For the train","rom_count":2}])";
        psp.start().open_platform("Collections");
        psp.site.collections = "[]";
        psp.press(Key::Back).open_platform("Collections");
        keep(psp, "collections-none");
    }
    {
        Sample psp;
        psp.startsGames = true;
        psp.site.collections = R"([{"id":1,"name":"For the train","rom_count":7}])";
        for (int i = 0; i < 12; ++i) psp.add("Quiet Tower " + std::to_string(i), 9000 * MB, "ps2", ".iso");
        size_t count = 0;
        for (Game& game : psp.site.games) {
            game.collections = {"1"};
            if (++count % 5 == 0) psp.site.monsters.insert(game.id);
        }
        psp.start().open_platform("Collections");
        psp.press(Key::Ok).press(Key::Sort);
        keep(psp, "collection-unread-covers");
        psp.press(Key::ChangeView);
        keep(psp, "collection-unread-list");
        psp.files.space = rb::spareBytes + 90'000 * MB;
        psp.press(Key::Downloads).press(Key::Ok);
        keep(psp, "collection-unread-summary");
        psp.press(Key::Back);
        psp.files.space = rb::spareBytes + 900 * MB;
        psp.press(Key::Downloads).press(Key::Ok);
        keep(psp, "collection-unread-room");
        psp.press(Key::Back);
        psp.site.games[0].collections = {};
        psp.app->network_back();
        psp.settle();
        keep(psp, "collection-changed");
    }
    for (const bool allowed : {true, false}) {
        Sample psp;
        psp.site.collections = R"([{"id":1,"name":"For the train","rom_count":7}])";
        psp.start().open_platform("Collections");
        psp.press(Key::Back);
        // The server says so once the player has opened it.
        if (allowed) psp.site.collections = "[]";
        else psp.site.replies["/api/collections"] = {403, "{}"};
        psp.go_to_tile("Collections");
        psp.app->key(Key::Ok);
        psp.app->key(Key::Ok);
        psp.settle();
        keep(psp, allowed ? "collection-gone" : "collection-not-allowed");
    }

    // ---- Surprise me
    {
        Sample psp;
        psp.startsGames = true;
        psp.extraMemoryOff = [] { return false; };
        for (const char* name : {"Glass Canyon", "Quiet Highway", "Silver Bakery"}) psp.put(std::string("ms0:/ISO/CAT_PSP/") + name + ".iso", an_iso("", 40'000));
        psp.open().home().open_platform("My games");
        while (psp.view().first + psp.view().cursor > 0) psp.press(Key::Up);
        keep(psp, "surprise-cover");
        psp.press(Key::Down);
        keep(psp, "surprise-below");
        psp.press({Key::Up, Key::ChangeView});
        keep(psp, "surprise-list");
    }

    // ---- About
    {
        Sample psp;
        psp.startsGames = true;
        psp.extraMemoryOff = [] { return false; };
        psp.textLines = [](std::string_view text, bool fact, size_t most) {
            static Fonts fonts;
            static const bool good = fonts.start(file_text("shared/fonts/IBMPlexSans-Regular.ttf"), file_text("shared/fonts/IBMPlexSans-SemiBold.ttf"));
            CHECK(good);
            return layout::text_lines(fonts, text, fact, most);
        };
        const auto tell = [&](const char* name, const std::string& text, const std::string& facts) {
            std::ranges::find(psp.site.games, name, &Game::name)->about = R"("summary":")" + text + R"(","metadatum":)" + facts;
        };
        const std::string text = "A quiet **puzzle game** about a small harbour town. Each morning the ferries come in, and you decide who gets which pier. "
                                 "<br>It has [120 levels](https://example.com), a story, and a mode without a clock.\n\n## What is in it\n\n* Four seasons\n* Weather "
                                 "that changes the tides\n* A harbour that you can build yourself\n\nGüneş Işığı &amp; Çığ Yolu are two of its towns. ";
        tell("Crystal Harbour", text + text + text,
             R"({"genres":["Puzzle","Simulation"],"companies":["Lantern Works","Paper Boat Studio"],"player_count":"1-4","first_release_date":1130000000000})");
        tell("Copper Bakery", "Short.", R"({"genres":["Racing"]})");
        tell("Dawn Riders", "ドーン 🎮: letters that the font lacks. " + std::string(120, 'W'),
             R"x({"genres":["Role-playing (RPG)","Hack and slash/Beat 'em up","Turn-based strategy (TBS)","Real Time Strategy (RTS)","Card & Board Game"],"companies":[],"player_count":"1"})x");
        psp.open();
        psp.to_game("Crystal Harbour").press(Key::Ok);
        keep(psp, "about-tile-away");
        psp.go_to("About").press(Key::Ok);
        keep(psp, "about-page");
        psp.press(Key::Next);
        keep(psp, "about-scrolled");
        psp.press({Key::Next, Key::Next, Key::Next, Key::Next, Key::Next});
        keep(psp, "about-end");
        psp.press({Key::Back, Key::Back});
        psp.to_game("Copper Bakery").press(Key::Ok).press(Key::Down).press(Key::Right);
        keep(psp, "about-tile-here");
        psp.press(Key::Ok);
        keep(psp, "about-short");
        psp.press({Key::Back, Key::Back});
        psp.to_game("Dawn Riders").press(Key::Ok).go_to("About").press(Key::Ok);
        keep(psp, "about-letters");
    }
    {
        Sample psp;
        psp.open();
        keep(psp, "library-nothing-selected");
        psp.to_game("Desert Post: The Very Long Road Home and Back");
        keep(psp, "library-long-name");
        psp.press(Key::ChangeView);
        keep(psp, "list-nothing-selected");
        psp.press({Key::Back, Key::Search}).type("Copper");
        psp.press({Key::Down, Key::Down});
        keep(psp, "search-list");
        psp.press(Key::ChangeView);
        keep(psp, "search-covers");
        psp.press(Key::Search).type("nothing like this");
        keep(psp, "search-nothing");
    }

    // ---- One game
    {
        Sample psp;
        Game& files = psp.add("Copper Files", 1 * MB, "psp", ".pbp");
        for (const char* name : {"KEYS.BIN", "DOCUMENT.DAT", "readme.txt", "manual.pdf"})
            files.files.push_back({9000 + static_cast<int>(files.files.size()), name, 200'000});
        psp.add("Copper Broken", 1 * MB, "psp", ".rar");
        psp.open();
        psp.to_game("Copper Detective").press(Key::Ok);
        keep(psp, "game-psp");
        psp.press(Key::Back);
        psp.to_game("Copper Bakery").press(Key::Ok);
        keep(psp, "game-here");
        psp.press(Key::Back);
        psp.to_game("Copper Files").press(Key::Ok);
        keep(psp, "game-files");
        for (int i = 0; i < 8; ++i) psp.press(Key::Down);
        keep(psp, "game-files-end");
        psp.press(Key::Back);
        psp.to_game("Copper Broken").press(Key::Ok);
        keep(psp, "game-refused");
        psp.press({Key::Back, Key::Back});
        psp.open_library("Super Nintendo").to_game("Copper Kid 2").press(Key::Ok);
        keep(psp, "game-retro");
        psp.press(Key::Ok).press(Key::Back);
        keep(psp, "game-queued");
    }
    // Longer than the screen.
    {
        Sample psp;
        psp.startsGames = true;
        Game& discs = psp.add("Copper Boxes", 1 * MB, "psp", ".pbp");
        for (int i = 1; i <= 12; ++i) discs.files.push_back({9100 + i, "Extra " + std::to_string(i) + ".bin", 200'000});
        Game& kid = psp.add("Copper Kid 3", 1 * MB, "snes", ".sfc");
        for (int i = 1; i <= 3; ++i) kid.files.push_back({9200 + i, "Extra " + std::to_string(i) + ".bin", 200'000});
        psp.serve();
        psp.put("ms0:/ROMs/snes/Copper Kid 3.sfc", "game");
        psp.open();
        psp.to_game("Copper Boxes").press(Key::Ok);
        for (int i = 0; i < 14; ++i) psp.press(Key::Down);
        keep(psp, "game-many-end");
        psp.pass(2);
        for (int i = 0; i < 9; ++i) psp.press(Key::Up);
        keep(psp, "game-many-up");
        for (int i = 0; i < 5; ++i) psp.press(Key::Up);
        keep(psp, "game-many-top");
        psp.home();
        psp.open_library("Super Nintendo").to_game("Copper Kid 3").press(Key::Ok);
        keep(psp, "game-many-play");
        for (int i = 0; i < 6; ++i) psp.press(Key::Down);
        keep(psp, "game-many-play-end");
    }

    // ---- Before the queue starts
    {
        Sample psp;
        psp.files.space = 3 * GB;
        for (int i = 10; i < 30; ++i) psp.add("Aa " + std::to_string(i), 8 * MB);
        psp.open();
        for (int i = 10; i < 30; ++i) psp.to_game("Aa " + std::to_string(i)).press(Key::Select);
        for (const char* name : {"Deep Signal", "Copper Bakery"}) psp.to_game(name).press(Key::Select);
        psp.press(Key::Downloads).press(Key::Ok);  // one of them is here already, so it asks what to do with them
        keep(psp, "ready");
    }
    {
        Sample psp;
        psp.files.space = 4 * GB;
        psp.add("Broken Lantern", 1 * MB, "psp", ".rar");
        psp.open();
        for (const char* name : {"Copper Detective", "Deep Signal", "Dawn Riders", "Broken Lantern", "Copper Bakery", "Drift Garden"})
            psp.to_game(name).press(Key::Select);
        psp.press(Key::Downloads);
        keep(psp, "ready-many");
        for (int i = 0; i < 6; ++i) psp.press(Key::Down);
        keep(psp, "ready-many-end");
    }
    {
        Sample psp;
        fill_room(psp);
        psp.open().to_game("Star Garden").press(Key::Ok);
        psp.app->key(Key::Ok);
        psp.app->work(Worker::Jobs);
        keep(psp, "room-checking");
        psp.settle();
        keep(psp, "room-empty");
        psp.press({Key::Ok, Key::Down, Key::Ok});
        keep(psp, "room");
        psp.press({Key::Ok, Key::Down, Key::Ok, Key::Downloads});
        keep(psp, "question");
        psp.press(Key::Back);
        for (const char* name : {"Harbour", "Moon", "Silent", "Tin", "Old Post"}) psp.go_to(name).press(Key::Ok);
        keep(psp, "room-end");
        psp.press(Key::Downloads);
        keep(psp, "question-more");
    }
    {
        Sample psp;
        fill_room(psp, true);
        psp.start();
        psp.open_library("Super Nintendo").to_game("Star Garden").press({Key::Ok, Key::Ok});
        keep(psp, "room-zip");
    }
    {
        Sample psp;
        for (int i = 10; i < 22; ++i)
            psp.put("ms0:/ISO/CAT_PSP/Lantern Road Number " + std::to_string(i) + ".iso", an_iso("", 2 * MB));
        psp.add("Star Garden", 30 * MB);
        psp.files.space = rb::spareBytes + 12 * MB;
        psp.open().to_game("Star Garden").press({Key::Ok, Key::Ok});
        for (int i = 0; i < 12; ++i) psp.press({Key::Ok, Key::Down});
        psp.press(Key::Downloads);
        keep(psp, "question-long");
        psp.press({Key::Down, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down});
        keep(psp, "question-long-middle");
        for (int i = 0; i < 20 && psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).text != "Go back"; ++i) psp.press(Key::Down);
        keep(psp, "question-long-back");
        psp.press(Key::Down);
        keep(psp, "question-long-delete");
        CHECK(psp.view().asks);
    }

    // Of four chosen games one can't be checked, and one is gone.
    {
        Sample psp;
        psp.small("Copper Lamp", 8'310'000).small("Old Lantern", 5'400'000).small("Quiet Signal", 3'880'000).small("Crystal Tower", 12'290'000);
        psp.start();
        psp.open_library();
        for (const char* name : {"Old Lantern", "Copper Lamp", "Quiet Signal", "Crystal Tower"}) psp.to_game(name).press(Key::Select);
        for (const Game& game : psp.site.games)
            if (game.name == "Old Lantern") psp.site.monsters = {game.id};
        std::erase_if(psp.site.games, [](const Game& game) { return game.name == "Copper Lamp"; });
        psp.press(Key::Downloads);
        keep(psp, "summary-left-out");
    }

    // ---- Downloads
    {
        Sample psp;
        psp.start().press(Key::NextTab);
        keep(psp, "downloads-none", {.battery = -1});
        psp.press(Key::Back);
        psp.small("Star Garden", 1'000'000, "snes").small("Copper Lamp", 8'310'000).small("Old Lantern", 5'400'000).small("Quiet Signal", 3'880'000);
        psp.small("Crystal Tower", 12'290'000).small("Moon Courier", 9'800'000).small("Tin Soldiers", 2'000'000);
        for (Game& game : psp.site.games)
            if (game.name == "Old Lantern") psp.downloads.refuses[rb::file_address(origin, game.id, game.files[0].id, game.files[0].name)] = FetchEnd::Changed;
        psp.open_library("Super Nintendo").to_game("Star Garden").press({Key::Ok, Key::Ok});
        psp.home().open_platform("PSP");
        for (const char* name : {"Old Lantern", "Copper Lamp", "Quiet Signal", "Crystal Tower"}) psp.to_game(name).press(Key::Select);
        psp.press({Key::Downloads, Key::Ok});
        psp.home().press(Key::NextTab);
        CHECK(psp.view().title == "Downloads");
        bool running = false, held = false;
        psp.downloads.onChunk = [&](size_t sent) {
            if (sent == 0 || sent % 500'000 != 0 || psp.view().rows.empty()) return;
            ++psp.clock;
            psp.app->tick();
            const View now = psp.view();
            const auto at = std::ranges::find(now.rows, "Copper Lamp", &Row::text);
            if (at == now.rows.end() || at->percent < 45) return;
            if (!std::exchange(running, true)) {
                psp.go_to("Copper Lamp");
                keep(psp, "downloads-running", {.battery = 90, .charger = true});
                psp.press(Key::Ok);
                keep(psp, "options-running");
                psp.go_to("Game page").press(Key::Ok);
                keep(psp, "queue-game-downloading", {.battery = 90, .charger = true});
                psp.press(Key::Back).go_to("Quiet Signal");
                keep(psp, "downloads-waiting", {.battery = 90, .charger = true});
                psp.press(Key::Ok);
                keep(psp, "options-waiting");
                psp.press(Key::Back).go_to("Copper Lamp");
                psp.press(Key::PreviousTab);
                keep(psp, "home-downloading");
                psp.press(Key::NextTab);
            } else if (!std::exchange(held, true)) {
                psp.app->hold("Battery is low. Connect the charger.");
                // The list still has the row more for a moment.
                Shot both = psp.shot("downloads-five-and-a-message", {.battery = 14});
                both.view.rows = now.rows;
                shots.push_back(std::move(both));
            }
        };
        psp.download();
        for (int i = 0; i < 6 && !held; ++i) psp.download();
        CHECK(running && held);
        psp.pass(1);
        psp.go_to("Copper Lamp");
        keep(psp, "downloads-battery-low", {.battery = 14});
        psp.downloads.onChunk = nullptr;
        psp.app->hold("");
        psp.files.noDrives = {"ms0:", "ef0:"};
        psp.files.before = [&psp](std::string_view, const std::string&) { psp.files.failAt = psp.files.calls + 1; };
        psp.download();
        keep(psp, "downloads-stick-out");
        psp.files.noDrives = {"ef0:"};
        psp.files.before = nullptr;
        psp.files.failAt = 0;
        psp.pass(61);
        psp.site.nets[origin] = rb::Net::Offline;
        psp.downloads.next = {FetchEnd::Offline, FetchEnd::Offline, FetchEnd::Offline};
        bool waited = false;
        psp.onWait = [&] {
            if (!has(psp.view().message, "Trying again in ")) return;
            if (!std::exchange(waited, true)) keep(psp, "downloads-no-network", {.wifi = Wifi::Off, .battery = 60, .charger = true});
            psp.site.nets.clear();
        };
        psp.download();
        CHECK(waited);
        psp.onWait = nullptr;
        for (int i = 0; i < 12; ++i) psp.download();
        psp.go_to("Copper Lamp");
        keep(psp, "downloads-finished", {.battery = 100, .charger = true});
        psp.go_to("Old Lantern");
        keep(psp, "downloads-attention", {.battery = 99, .charger = true});
        psp.press(Key::Ok);
        keep(psp, "options-attention");
        psp.go_to("Game page").press(Key::Ok);
        keep(psp, "queue-game-attention");
        Shot longest = psp.shot("queue-game-longest-reason");
        longest.view.rows.at(0).note = "Needs attention: another game on this PSP has a file with the name of one of this disc's tracks";
        shots.push_back(std::move(longest));
        psp.press(Key::Back);
        psp.go_to("Copper Lamp").press(Key::Select);
        keep(psp, "options-ready");
        psp.go_to("Delete from").press(Key::Ok);
        keep(psp, "question-delete-finished");
        psp.press(Key::Ok);
        const auto lamp = std::ranges::find_if(psp.files.files, [](const auto& file) { return file.first.find("Copper Lamp") != std::string::npos; });
        const std::string was = std::exchange(lamp->second.data, "x");
        psp.press(Key::Select).go_to("Delete from").press(Key::Ok);
        keep(psp, "question-delete-finished-changed");
        lamp->second.data = was;
        psp.press(Key::Ok).press(Key::Select);
        psp.press({Key::Back, Key::Ok});
        keep(psp, "queue-game-ready");
        psp.press(Key::Back);
        psp.app->key(Key::Ok);
        keep(psp, "queue-game-asking");
        psp.settle().press(Key::Back);
        psp.home().open_platform("PSP");
        for (const char* name : {"Moon Courier", "Tin Soldiers"}) psp.to_game(name).press(Key::Select);
        psp.press({Key::Downloads, Key::Ok}).go_to("Moon Courier").press(Key::Select);
        keep(psp, "downloads-paused");
        psp.press(Key::Ok);
        keep(psp, "options-paused");
    }

    // ---- A game's page from Downloads, when the server doesn't say all
    for (const bool finished : {true, false}) {
        Sample psp;
        psp.small("Copper Lamp", 8'310'000);
        psp.start();
        psp.open_library().to_game("Copper Lamp").press({Key::Ok, Key::Ok});
        if (!finished) psp.press(Key::Select);
        psp.download();
        const auto show = [&](const std::string& name) {
            psp.press(Key::Ok);
            if (!finished) psp.go_to("Game page").press(Key::Ok);
            CHECK(psp.view().kind == Kind::Game);
            keep(psp, ("queue-game-" + name + (finished ? "" : "-paused")).c_str());
            psp.press(Key::Back);
        };
        const std::vector<Game> all = psp.site.games;
        psp.site.games.clear();
        show("gone");
        psp.site.games = all;
        psp.site.nets[origin] = rb::Net::Offline;
        psp.start().press(Key::NextTab);
        show("offline-saved-list");
        std::erase_if(psp.files.files, [](const auto& file) { return file.first.starts_with(data + "/lists/") || file.first.starts_with(data + "/covers/"); });
        psp.start().press(Key::NextTab);
        show("offline");
        if (finished) {
            rb::save_account(psp.files, {"https://other.example.com:443", oldToken, "device-7", std::string(32, 'a'), 40});
            psp.site.nets.clear();
            psp.start().press(Key::NextTab);
            show("other-server");
        }
    }

    // ---- Play, and the end of the app for it
    {
        Sample psp;
        psp.startsGames = true;
        bool memoryIsOff = false;
        psp.extraMemoryOff = [&] { return memoryIsOff; };
        psp.add("Copper Lamp", 700 * MB);
        Game& discs = psp.add("Copper Discs", 700 * MB);
        discs.files = {{9001, "Copper Discs (Disc 1).iso", 700 * MB}, {9002, "Copper Discs (Disc 2).iso", 650 * MB}};
        discs.fsName = "Copper Discs";
        psp.serve();
        for (const char* disc : {"1", "2"}) psp.put(std::string("ms0:/ISO/CAT_PSP/Copper Discs (Disc ") + disc + ").iso", an_iso("", 40'000));
        psp.put("ms0:/ISO/CAT_PSP/Copper Lamp.iso", an_iso("", 40'000));
        psp.put("ms0:/ROMs/snes/Copper Kid.sfc", "game");
        psp.start();
        psp.open_library().to_game("Copper Lamp").press(Key::Ok);
        keep(psp, "play");
        psp.press(Key::Back);
        psp.to_game("Copper Discs").press(Key::Ok);
        keep(psp, "play-discs");
        psp.press(Key::Down);
        keep(psp, "play-discs-get-again");
        psp.press({Key::Down, Key::Down});
        keep(psp, "play-discs-end");
        psp.press({Key::Previous, Key::Ok});
        keep(psp, "play-which-disc");
        psp.home();
        psp.open_library("Super Nintendo").to_game("Copper Kid").press({Key::Ok, Key::Ok});
        keep(psp, "play-program-missing");
        psp.put("ms0:/PSP/GAME/RETROARCH/cores/snes9x2005_libretro.PBP", "core");
        memoryIsOff = true;
        psp.press(Key::Ok);
        keep(psp, "question-play-memory");
        psp.home();
        psp.put("ms0:/ROMs/snes/Copper Kid 2.zip", "zip");
        psp.open_library("Super Nintendo").to_game("Copper Kid 2").press(Key::Ok);
        keep(psp, "play-zip");
        psp.home();
        psp.open_library().to_game("Deep Signal").press({Key::Ok, Key::Ok});
        for (int i = 0; i < 3 && psp.view().kind != Kind::Library; ++i) psp.press(Key::Back);
        psp.to_game("Copper Lamp").press({Key::Ok, Key::Ok});
        keep(psp, "question-play-downloads");
        // As main shows them, once there is no App.
        View end;
        end.title = rb::appName;
        end.message = "Starting Copper Lamp";
        end.waiting = true;
        shots.push_back({"play-starting", end, {.wifi = {}}, {}});
        end.message = didNotStart;
        end.waiting = false;
        end.warns = true;
        shots.push_back({"play-failed", end, {.wifi = {}}, {}});
        end.message = startHangs;
        shots.push_back({"play-hangs", end, {.wifi = {}}, {}});
        end.message = random_problem();
        shots.push_back({"start-without-ark", end, {.wifi = {}}, {}});
    }

    // ---- What can't be saved, and an emulator for a game that isn't here
    {
        Sample psp;
        psp.startsGames = true;
        std::string& all = psp.site.platforms;
        const size_t at = all.rfind("{\"id\":", all.find("\"slug\":\"gba\"")) + 6;
        all.replace(at, all.find(',', at) - at, "7");
        psp.add("Copper Pocket", 8 * MB, "gba", ".gba");
        const std::string game = "ms0:/ROMs/gba/Copper Pocket.gba", choices = data + "/play-with.txt";
        psp.put(game, "game");
        psp.put("ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP", "program");
        psp.put("ms0:/PSP/GAME/RETROARCH/cores/gpsp_libretro.PBP", "core");
        psp.put("ms0:/PSP/GAME/RETROARCH/info/gpsp_libretro.info", "corename = \"gpSP\"\nsupported_extensions = \"gba\"\n");
        rb::PlayChoices full;
        full.take("");
        for (size_t i = 0; i < rb::PlayChoices::mostGames; ++i) full.choose_for_game({rb::game_key("another", static_cast<int>(i) + 1), "gbadhoc", "GBAdhoc", "gba"});
        psp.put(choices, *full.to_write());
        const auto open = [&] { psp.home().open_library("Game Boy Advance").to_game("Copper Pocket").press(Key::Ok); };
        psp.start();
        open();
        psp.press(Key::Ok).go_to("RetroArch: gpSP").press(Key::Search);
        keep(psp, "play-with-no-room");
        psp.app->stop();
        psp.settle();
        psp.files.files.erase(choices);
        psp.start();
        open();
        psp.files.before = [&](std::string_view call, const std::string& path) {
            if (call == "write_atomic" && (path == choices || path.ends_with("/favourites.dat"))) psp.files.failAt = psp.files.calls + 1;
        };
        psp.press(Key::Select);
        keep(psp, "favourite-not-saved");
        psp.press(Key::Ok).go_to("RetroArch: gpSP").press(Key::Search);
        CHECK(psp.app->take_start());
        psp.home();
        keep(psp, "home-not-saved");
        psp.files.before = nullptr;
        psp.files.failAt = 0;
        psp.app->stop();
        psp.settle();
        psp.files.files.erase(game);
        psp.start();
        open();
        keep(psp, "always-with-not-here");
        psp.go_to("Always with");
        keep(psp, "always-with-not-here-chosen");
    }

    // ---- Play with
    {
        Sample psp;
        psp.startsGames = true;
        std::string& all = psp.site.platforms;
        const size_t at = all.rfind("{\"id\":", all.find("\"slug\":\"gba\"")) + 6;
        all.replace(at, all.find(',', at) - at, "7");  // the only number for it that the server here knows
        psp.add("Copper Pocket", 8 * MB, "gba", ".gba");
        psp.put("ms0:/ROMs/gba/Copper Pocket.gba", "game");
        psp.put("ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP", "program");
        const std::string retroArch = "ms0:/PSP/GAME/CAT_EMULATORS/retroarch";
        const auto core = [&](const std::string& name, const std::string& says, const std::string& endings) {
            psp.put(retroArch + "/cores/" + name + "_libretro.PBP", "core");
            psp.put(retroArch + "/info/" + name + "_libretro.info", "corename = \"" + says + "\"\nsupported_extensions = \"" + endings + "\"\n");
        };
        core("gpsp", "gpSP", "gba");
        core("mgba", "mGBA", "gb|gbc|gba");
        core("snes9x2005", "Snes9x 2005", "sfc|smc");
        core("snes9x2005_plus", "Snes9x 2005 Plus", "sfc|smc");
        core("fceumm", "FCEUmm", "nes");
        core("nestopia", "Nestopia", "nes");
        core("quicknes", "QuickNES", "nes");
        core("handy", "Handy", "lnx");
        psp.start();
        psp.open_library("Game Boy Advance").to_game("Copper Pocket").press(Key::Ok);
        keep(psp, "play-choice-of-programs");
        psp.press(Key::Ok);
        keep(psp, "play-with");
        psp.go_to("RetroArch: gpSP").press(Key::Search);
        CHECK(psp.app->take_start());
        keep(psp, "play-always-for-this-game");
        psp.go_to("Always with");
        keep(psp, "play-always-for-this-game-chosen");
        psp.press(Key::Ok);
        psp.pass(3);
        keep(psp, "play-always-taken-back");
        psp.press(Key::Ok);
        psp.press(Key::Down).press(Key::Select);
        psp.files.files.erase(retroArch + "/cores/gpsp_libretro.PBP");
        psp.press(Key::Ok);
        keep(psp, "play-with-gone");
        psp.press(Key::Back);
        psp.to_tab("Settings").go_to("Play with");
        keep(psp, "settings-play");
        psp.press(Key::Ok);
        psp.go_to("Super Nintendo").press(Key::Ok).go_to("RetroArch: Snes9x 2005 Plus").press(Key::Ok);
        psp.go_to("Game Boy Advance");
        keep(psp, "play-settings");
        psp.press(Key::Ok);
        keep(psp, "play-settings-gone");
        psp.press(Key::Back);
        psp.go_to("Nintendo Entertainment System").press(Key::Ok);
        keep(psp, "play-settings-console");
    }

    // ---- Settings
    {
        Sample psp;
        for (const char* folder : {"CAT_PSP", "CAT_ACTION", "CAT_RACING"}) psp.put(std::string("ms0:/ISO/") + folder + "/own.iso", "x");
        psp.start();
        psp.app = std::make_unique<App>(rb::Outside{psp.shared, [&] { return std::make_unique<SiteHttp>(psp.site, psp.downloads); },
                                                    [&] { return psp.clock.load(); }, [&](int) { ++psp.clock; }, {1, 2, 3}, {}, {},
                                                    [] { return "Home"; }, [] {}, nullptr, psp.packCover, psp.unpackCover});
        psp.settle();
        psp.to_tab("Settings").go_to("When downloads");
        keep(psp, "settings");
        psp.go_to("Folders");
        psp.app->key(Key::Ok);
        keep(psp, "folders-looking");
        psp.settle();
        keep(psp, "folders");
        psp.press(Key::Ok);
        keep(psp, "one-folder");
        psp.press({Key::Back, Key::Back});
        psp.go_to("Disconnect").press(Key::Ok);
        keep(psp, "disconnect");
    }

    // ---- Updates of the app
    {
        Sample psp;
        UpdateServer server(psp);
        psp.downloads.chunk = 5000;
        server.publish("0.2.0", "Games start faster, covers load twice as fast, and a download that was cut off goes on where it was. The lists show how much is left. "
                                "Fixed: the app could stay on \"Checking\" after the PSP had slept, and a cover could be missing.");
        psp.start().pass(1);
        keep(psp, "update-note");
        psp.to_tab("Settings").go_to("App updates");
        keep(psp, "update-settings");
        psp.press(Key::Ok);
        keep(psp, "update-there");
        psp.press(Key::Ok);
        keep(psp, "question-update");
        int shots = 0;
        psp.downloads.onChunk = [&](size_t sent) {
            if (sent < 40'000 || shots++ > 0) return;
            ++psp.clock;
            psp.app->tick();
            keep(psp, "update-loading");
        };
        psp.press({Key::Right, Key::Ok});
        psp.download();
        psp.downloads.onChunk = {};
        keep(psp, "question-start-again");
        psp.press(Key::Ok);
        keep(psp, "update-installed");
    }
    {
        Sample psp;
        UpdateServer server(psp);
        server.publish("0.2.0", "Games start faster.");
        psp.open();
        psp.files.space = 3 << 20;
        psp.to_tab("Settings").go_to("App updates").press({Key::Ok, Key::Ok, Key::Right, Key::Ok});
        psp.download();
        keep(psp, "update-no-room");
        psp.site.replies.clear();
        psp.site.nets["https://updates"] = rb::Net::Offline;
        psp.files.space = 1 << 30;
        psp.start();
        psp.to_tab("Settings").go_to("App updates").press(Key::Ok);
        keep(psp, "update-no-answer");
        psp.site.nets["https://updates"] = rb::Net::BadCertificate;
        psp.app->key(Key::Ok);
        keep(psp, "update-checking");
        psp.settle();
        keep(psp, "update-certificate");
    }
    {
        Sample psp;
        UpdateServer server(psp);
        psp.updates.place.fromSpare = true;
        psp.files.files.erase(ownProgram);
        psp.put(oldFolder + "/EBOOT.PBP", server.before);
        psp.put(oldNote, "made up");
        psp.put(ownProgram + ".update-new", server.after);
        psp.start().download();
        psp.to_tab("Settings").go_to("App updates").press({Key::Ok, Key::Back});
        keep(psp, "update-repaired");
    }
    {
        Sample psp;
        UpdateServer server(psp);
        server.publish("0.2.0", "Games start faster.");
        psp.put(oldFolder + "/EBOOT.PBP", "mine");
        psp.open();
        const auto install = [&] {
            psp.press({Key::Ok, Key::Right, Key::Ok});
            psp.download();
        };
        psp.to_tab("Settings").go_to("App updates").press(Key::Ok);
        install();
        keep(psp, "update-folder-taken");
        psp.files.files.erase(oldFolder + "/EBOOT.PBP");
        server.usb = rb::UsbNow::Unknown;
        psp.press(Key::Ok);
        keep(psp, "update-usb-unknown");
        server.usb = rb::UsbNow::Off;
        psp.downloads.onChunk = [&](size_t) { server.usb = rb::UsbNow::On; };
        install();
        keep(psp, "update-usb");
        psp.downloads.onChunk = {};
        server.usb = rb::UsbNow::Off;
        psp.files.before = [&](std::string_view call, const std::string& path) {
            if (call == "rename" && path == ownProgram + ".update-new") psp.files.failAt = psp.files.calls + 1;
        };
        install();
        keep(psp, "update-unfinished");
        server.usb = rb::UsbNow::On;
        psp.download();
        keep(psp, "update-unfinished-usb");
        psp.files.before = {};
    }

    // ---- From the copy, without the server
    {
        Sample psp;
        psp.open();
        psp.site.nets[origin] = rb::Net::Offline;
        psp.start();
        keep(psp, "home-saved");
        psp.open_platform("PSP");
        keep(psp, "library-saved");
        psp.press(Key::ChangeView);
        keep(psp, "library-saved-list");
        psp.sort_by("Largest");
        keep(psp, "order-not-saved");
    }

    // ---- Sort and filter
    {
        Sample psp;
        for (size_t i = 0; i < psp.site.games.size(); ++i) {
            Game& game = psp.site.games[i];
            game.genres = {i % 3 == 0 ? "Puzzle" : i % 3 == 1 ? "Role-playing (RPG)" : "Hack and slash/Beat 'em up"};
            game.regions = {i % 2 == 0 ? "Europe" : "Japan"};
            game.players = i % 5 == 0 ? "1-4" : "1";
            game.favourite = i % 10 == 0;
        }
        psp.open();
        const auto choose = [&](const char* row, const char* value) { psp.go_to(row).press(Key::Ok).go_to(value).press(Key::Ok); };
        psp.press(Key::Sort);
        choose("Genre", "Puzzle");
        keep(psp, "filter-changed");
        psp.go_to("Genre").press(Key::Ok);
        keep(psp, "filter-genre");
        psp.press(Key::Back);
        choose("Region", "Europe");
        psp.go_to("Clear filters");
        keep(psp, "filter-end");
        psp.press(Key::Back);
        keep(psp, "filtered-cover");
        psp.press(Key::ChangeView);
        keep(psp, "filtered-list");
        psp.press(Key::Sort);
        choose("Genre", "Hack and slash/Beat 'em up");
        choose("Players", "1-4");
        psp.go_to("On this PSP").press({Key::Ok, Key::Ok}).go_to("Fits").press(Key::Ok);
        keep(psp, "filter-much");
        psp.press(Key::Back);
        keep(psp, "filtered-much");
        psp.press(Key::Sort).go_to("Favourites in RomM").press({Key::Ok, Key::Back});
        keep(psp, "filter-none");
        psp.press(Key::Ok).press(Key::Sort).go_to("On this PSP").press(Key::Ok);
        psp.app->key(Key::Back);
        for (int i = 0; i < 20 && !has(psp.view().bar, "Looked at 25"); ++i) psp.app->work(Worker::Jobs);
        CHECK(has(psp.view().bar, "Looked at 25"));
        keep(psp, "filter-looks");
        psp.settle();
        keep(psp, "filter-here");
        psp.press(Key::Sort).go_to("Favourites in RomM").press(Key::Ok);
        psp.site.nets[origin] = rb::Net::Offline;
        psp.press(Key::Back);
        keep(psp, "filter-offline");
    }
    {
        Sample psp;
        psp.open().press(Key::Sort).go_to("On this PSP").press({Key::Ok, Key::Back});  // so that all games are known
        psp.files.noDrives = {"ms0:"};
        psp.site.nets[origin] = rb::Net::Offline;
        psp.press(Key::Sort).go_to("On this PSP").press({Key::Ok, Key::Ok}).go_to("Fits").press({Key::Ok, Key::Back});
        CHECK(psp.view().message == "The free space can't be read now.");
        keep(psp, "filter-no-space");
    }
    {
        Sample psp;
        psp.open();
        psp.files.noDrives = {"ms0:"};
        psp.press(Key::Sort).go_to("On this PSP").press({Key::Ok, Key::Back});
        CHECK(psp.view().message == "The memory stick can't be read now.");
        keep(psp, "filter-no-stick");
    }

    // ---- The consoles that all of it is for
    {
        Sample psp;
        psp.open().to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
        psp.files.space = rb::spareBytes + 400 * MB;
        psp.at(allCovers);
        psp.app->key(Key::Ok);
        keep(psp, "consoles-counting");
        psp.settle();
        keep(psp, "consoles-all");
        psp.press({Key::Down, Key::Ok, Key::Down, Key::Down, Key::Ok});
        keep(psp, "consoles-some");
        psp.press({Key::Next, Key::Next, Key::Next});
        keep(psp, "consoles-last");
        for (int i = 0; i < 30; ++i) psp.press(Key::Up);
        psp.press({Key::Ok, Key::Ok, Key::Downloads});
        keep(psp, "consoles-none");
        psp.press(Key::Ok);
        psp.press(Key::Back);
        psp.files.space = rb::spareBytes + 3 * MB;
        psp.press(Key::Ok);
        keep(psp, "consoles-no-room");
    }
    {
        Sample psp;
        psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":12034},
            {"id":31,"slug":"genesis","name":"Mega Drive/Genesis: Sega's 16-bit console","rom_count":10021},
            {"id":32,"slug":"nes","name":"Nintendo Entertainment System","rom_count":808},
            {"id":33,"slug":"lynx","name":"TurboGrafx-16/PC Engine SuperGrafx CD-ROM","rom_count":1}])";
        psp.open().to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
        psp.files.space = 28'000 * MB;
        psp.at(byBoth).press({Key::Ok, Key::Down, Key::Down});
        keep(psp, "consoles-long-names");
        // The only one that is ticked is gone at the next start.
        for (const Key key : {Key::Up, Key::Up, Key::Ok, Key::Down, Key::Ok, Key::Downloads, Key::Right, Key::Ok}) {
            psp.app->key(key);
            while (psp.app->work(Worker::Jobs)) {}
        }
        psp.site.platforms = R"([{"id":32,"slug":"nes","name":"Nintendo Entertainment System","rom_count":808}])";
        psp.start();
        psp.to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
        keep(psp, "saved-no-console");
    }
    // The bar in the middle, with the time that is left, and at the end.
    {
        Sample psp;
        for (int i = 100; i < 160; ++i) psp.add("Later " + std::to_string(i), 1 * MB);
        psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":)" + std::to_string(psp.site.games.size() - 2) +
                             R"(},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":2}])";
        psp.open().to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
        psp.at(allCovers).press({Key::Ok, Key::Downloads});
        psp.app->key(Key::Right);
        psp.app->key(Key::Ok);
        const auto go = [&](int seconds) {
            for (int i = 0; i < seconds; ++i) {
                while (psp.app->work(Worker::Jobs)) {}
                if (i % 2) psp.app->work(Worker::Covers);
                ++psp.clock;
                psp.app->tick();
            }
        };
        go(70);
        keep(psp, "covers-middle");
        psp.app->key(Key::Back);
        keep(psp, "saved-middle");
        psp.app->key(Key::Back);
        go(1);
        keep(psp, "settings-covers-middle");
        psp.app->key(Key::Back);
        if (psp.view().kind != Kind::Home) psp.app->key(Key::Back);
        go(1);
        keep(psp, "home-covers-middle");
        psp.settle();
        psp.at(gameCovers);
        keep(psp, "saved-done");
        psp.keys_to(allCovers);
        keep(psp, "covers-done");
    }

    // ---- Lists and covers, and its two pages
    const auto agree = [](Sample& psp) {  // and nothing comes yet
        psp.app->key(Key::Right);
        psp.app->key(Key::Ok);
        while (psp.app->work(Worker::Jobs)) {}
        ++psp.clock;
        psp.app->tick();
    };
    for (const bool room : {true, false}) {
        Sample psp;
        psp.open().at(byBoth);
        psp.files.space = rb::spareBytes + (room ? 400 : 20) * MB;
        psp.press({Key::Ok, Key::Downloads});
        keep(psp, room ? "question-both" : "question-both-only-lists-fit");
        if (!room) continue;
        agree(psp);
        keep(psp, "both-going");
        psp.app->key(Key::Ok);
        keep(psp, "question-stop-both");
        psp.app->key(Key::Back);
        psp.keys_to(allLists);
        keep(psp, "lists-going");
        psp.keys_to(allCovers);
        keep(psp, "covers-next");
    }
    {
        Sample psp;
        psp.open().press(Key::ChangeView).press(Key::ChangeView);
        psp.at(gameLists);
        keep(psp, "saved");
        psp.keys_to(allLists);
        keep(psp, "lists");
        psp.at(saveCovers).press(Key::Ok);
        keep(psp, "covers-off");
        psp.files.space = rb::spareBytes + 100 * MB;
        for (const bool lists : {true, false}) {
            const std::string name = lists ? "lists" : "covers";
            psp.at(lists ? allLists : allCovers).press({Key::Ok, Key::Downloads});
            keep(psp, ("question-" + name).c_str());
            agree(psp);
            if (!lists) {
                keep(psp, "covers-going");
                psp.app->hold("Battery is low. Connect the charger.");
                psp.pass(1);
                keep(psp, "covers-battery-low", {.battery = 12});
                psp.app->hold("");
            }
            psp.site.nets[origin] = rb::Net::Offline;
            psp.pass(2);
            if (!lists) keep(psp, "covers-no-server");
            psp.pass(200);
            keep(psp, (name + "-stopped").c_str());
            psp.keys_to(lists ? gameLists : gameCovers);
            keep(psp, lists ? "saved-lists-stopped" : "saved-both-stopped");
            psp.at(lists ? deleteLists : deleteCovers).press(Key::Ok);
            keep(psp, ("question-" + name + "-delete").c_str());
            psp.press(Key::Back);
            psp.site.nets.clear();
        }
        psp.at(deleteCovers).press({Key::Ok, Key::Right, Key::Ok});
        keep(psp, "covers-deleted");
    }
    {
        Sample psp;
        psp.start();
        psp.open_library("Super Nintendo").to_game("Copper Kid 2").press({Key::Ok, Key::Ok});
        psp.files.space = rb::spareBytes - 4 * MB;
        psp.at(allCovers).press({Key::Ok, Key::Downloads});
        keep(psp, "question-covers-no-room");
        psp.press({Key::Right, Key::Ok}).pass(1);
        keep(psp, "covers-after-games");
        psp.press({Key::Back, Key::Back});
        keep(psp, "settings-covers-left");
        psp.press({Key::PreviousTab, Key::Select, Key::NextTab}).pass(3);
        psp.at(gameCovers);
        keep(psp, "saved-no-room");
        psp.keys_to(allCovers);
        keep(psp, "covers-no-room");
        psp.at(allLists).press({Key::Ok, Key::Downloads, Key::Right, Key::Ok}).pass(3);
        keep(psp, "lists-no-room");
    }
    // The longest numbers, while they load and after that.
    {
        Sample psp;
        psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":123456}])";
        psp.open().at(allCovers).press({Key::Ok, Key::Downloads});
        keep(psp, "question-covers-long");
        agree(psp);
        keep(psp, "covers-long");
        psp.keys_to(gameCovers);
        keep(psp, "saved-long");
        psp.site.nets[origin] = rb::Net::Offline;
        psp.pass(200);
        keep(psp, "saved-long-stopped");
    }
    // ---- Deleting games that are here
    {
        Sample psp;
        psp.startsGames = true;
        for (const char* name : {"Harbour Lights", "Moon Courier"}) {
            psp.add(name, 9 * MB);
            psp.put(std::string("ms0:/ISO/CAT_PSP/") + name + ".iso", an_iso("", 9 * MB));
        }
        psp.add("Desert Post: The Very Long Road Home and Back II", 6 * MB);
        psp.put("ms0:/ISO/CAT_PSP/Desert Post: The Very Long Road Home and Back II.iso", an_iso("", 6 * MB));
        psp.open().to_game("Moon Courier").press(Key::Ok).go_to("Delete");
        keep(psp, "delete-button");
        psp.app->key(Key::Ok);
        keep(psp, "delete-looking");
        psp.settle();
        keep(psp, "question-delete-game");
        psp.press(Key::Right);
        keep(psp, "question-delete-game-chosen");
        psp.app->key(Key::Ok);
        keep(psp, "delete-going");
        psp.download();
        keep(psp, "delete-done");
        psp.press(Key::Back);
        psp.to_game("Desert Post: The Very Long Road Home and Back II").press(Key::Ok);
        keep(psp, "play-long-name");
        psp.press(Key::Back);
        psp.to_game("Drift Garden").press(Key::Ok).go_to("Delete").press(Key::Ok);
        keep(psp, "delete-stays");
        psp.press(Key::Back);
        psp.to_game("Desert Post: The Very Long Road Home and Back II").press(Key::Ok).go_to("Delete").press(Key::Ok);
        keep(psp, "question-delete-long-name");
        psp.press(Key::Right);
        psp.put("ms0:/ISO/CAT_PSP/Desert Post: The Very Long Road Home and Back II.iso", "x");
        psp.press(Key::Ok).download();
        keep(psp, "question-delete-changed-since");
    }
    // Copies under other names, and several files.
    {
        Sample psp;
        psp.startsGames = true;
        const std::string id = " [ABCD-12345].iso", folder = "ms0:/ISO/CAT_PSP/";
        Game& tram = psp.add("Silver Tram", 6 * MB);
        tram.files[0].name = tram.fsName = "Silver Tram" + id;
        psp.add("Paper Harbour", 9 * MB);
        psp.put(folder + "Silver Tram" + id, an_iso("ABCD-12345", 6 * MB));
        psp.put(folder + "Silver Tram translated by me.iso", an_iso("ABCD-12345", 6 * MB));
        psp.put(folder + "Paper Harbour.iso", an_iso("", 9 * MB));
        psp.put("ms0:/ISO/Paper Harbour.iso", an_iso("", 9 * MB));
        psp.open().to_game("Silver Tram").press(Key::Ok).go_to("Delete").press(Key::Ok);
        keep(psp, "delete-stays-other-name");
        psp.press(Key::Back);
        psp.to_game("Paper Harbour").press(Key::Ok).go_to("Delete").press(Key::Ok);
        keep(psp, "question-delete-files");
        psp.press({Key::Ok, Key::Back});
        for (const char* name : {"Silver Tram", "Paper Harbour"}) psp.to_game(name).press(Key::Select);
        psp.press(Key::Downloads).go_to("Delete from").press(Key::Ok);
        keep(psp, "question-delete-files-ticked");
        for (int i = 0; i < 20; ++i) psp.press(Key::Up);
        keep(psp, "question-delete-files-ticked-top");
    }
    // Only its disc id says that the file is that of a second game too.
    {
        Sample psp;
        psp.startsGames = true;
        psp.add("Paper Harbour", 9 * MB);
        Game& second = psp.add("Paper Harbour: The Long Way Home", 7 * MB);
        second.files[0].name = second.fsName = "Paper Harbour The Long Way Home [ABCD-55555].iso";
        psp.put("ms0:/ISO/CAT_PSP/Paper Harbour.iso", an_iso("ABCD-55555", 9 * MB));
        psp.open();
        for (const char* name : {"Paper Harbour", "Paper Harbour: The Long Way Home"}) psp.to_game(name).press(Key::Select);
        psp.press(Key::Downloads).go_to("Delete from").press(Key::Ok);
        keep(psp, "question-delete-goes-along");
    }
    for (const int count : {3, 14}) {
        Sample psp;
        const auto name = [](int i) { return "Lantern Road Number " + std::to_string(10 + i); };
        for (int i = 0; i < count; ++i) {
            psp.add(name(i), 2 * MB);
            if (i != 1) psp.put("ms0:/ISO/CAT_PSP/" + name(i) + ".iso", an_iso("", i % 5 == 2 ? 3 * MB : 2 * MB));
        }
        psp.open().to_game(name(0));
        for (int i = 0; i < count; ++i) psp.press({Key::Select, Key::Down});
        const std::string many = count > 3 ? "-many" : "";
        const auto keep_it = [&](const std::string& shot) { keep(psp, (shot + many).c_str()); };
        keep_it("delete-ticked");
        psp.press(Key::Downloads).go_to("Delete from");
        keep_it("delete-or-download");
        psp.press(Key::Ok);
        keep_it("question-delete-ticked");
        for (int i = 0; i < 20; ++i) psp.press(Key::Up);
        keep_it("question-delete-ticked-top");
        psp.press({Key::Next, Key::Next, Key::Next, Key::Next, Key::Right});
        psp.put("ms0:/ISO/CAT_PSP/" + name(0) + ".iso", "x");
        psp.app->key(Key::Ok);
        keep_it("delete-ticked-going");
        psp.download();
        keep_it("question-delete-ticked-end");
        psp.press(Key::Ok);
        keep_it("delete-ticked-done");
    }
    {
        Sample psp;
        psp.startsGames = true;
        psp.put("ms0:/ROMs/snes/Copper Kid.zip", std::string(1 * MB, 'z'));
        psp.start();
        psp.open_platform("Super Nintendo");
        psp.to_game("Copper Kid").press(Key::Ok);
        keep(psp, "delete-zip-page");
        psp.go_to("Delete");
        keep(psp, "delete-zip-button");
    }
    return shots;
}
