// Pictures of the app's screens, see preview.sh. The real App and Shell draw them. All games and covers are made up.
#include "app_tools.hpp"
#include "ps/gfx.hpp"
#include "shell.hpp"

#include <zlib.h>

#include <array>
#include <cmath>
#include <cstdio>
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
// rows: each starts with a 0, then three bytes for each pixel.
std::string png(int width, int height, const std::string& rows) {
    uLongf size = compressBound(rows.size());
    std::string packed(size, '\0');
    compress(reinterpret_cast<Bytef*>(packed.data()), &size, reinterpret_cast<const Bytef*>(rows.data()), rows.size());
    packed.resize(size);
    return "\x89PNG\r\n\x1a\n" +
           chunk("IHDR", number(static_cast<size_t>(width)) + number(static_cast<size_t>(height)) + std::string("\x08\x02\0\0\0", 5)) +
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

class Preview {
public:
    explicit Preview(std::string folder) : folder_(std::move(folder)) {
        canvas_ = SDL_CreateRGBSurfaceWithFormat(0, 1280, 720, 32, SDL_PIXELFORMAT_ARGB8888);
        renderer_ = SDL_CreateSoftwareRenderer(canvas_);
        ps::gfx::initialize(renderer_, 1);
        ps::gfx::set_menu_label("START");
        CHECK(ps::gfx::fonts_start("shared/fonts/IBMPlexSans-Regular.ttf", "shared/fonts/IBMPlexSans-SemiBold.ttf"));
    }
    void draw(const std::string& name, const Ps3& ps3, const std::string& notice = "") {
        CoverDecoder decoder([&](const std::string& cover) { return ps3.app->cover(cover); });
        Shell shell(decoder, false);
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
        std::FILE* file = std::fopen(path.c_str(), "wb");
        CHECK(file && std::fwrite(content.data(), 1, content.size(), file) == content.size());
        if (file) std::fclose(file);
        std::printf("%s\n", path.c_str());
    }

private:
    const std::string folder_;
    SDL_Surface* canvas_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
};

void set_up(Ps3& ps3) {
    ps3.site.games = made_up_games();
    ps3.site.picture = [](const std::string& url) { return cover(std::atoi(url.c_str() + url.rfind('/') + 1)); };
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

void library(Preview& preview) {
    Ps3 ps3;
    set_up(ps3);
    preview.draw("platforms", ps3);
    ps3.go_to("Super Nintendo").app->key(Key::Ok);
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
    if (count != 2 || SDL_Init(0) != 0) return 2;
    try {
        Preview preview(arguments[1]);
        library(preview);
        on_this_ps3(preview);
        long_name(preview);
        waiting_and_failing(preview);
    } catch (const std::exception& error) {
        std::printf("threw: %s\n", error.what());
        return 1;
    }
    return check::failed ? 1 : 0;
}
