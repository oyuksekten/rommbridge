#pragma once
#include "preview.hpp"

#include <algorithm>
#include <cstdio>
#include <initializer_list>

namespace rb::preview {

enum class Font { Tiny, Small, Regular, Body, Brand, Title };
struct Status {
    const char* device;
    const char* version;
    const char* lastButton;
    unsigned seconds;
    bool sdlTest = false, confirmClose = false, offline = false, connectOnly = false;
    bool remembered = false;
    const char* storage = nullptr;
};

inline const char* method_name(Method method) { return method == Method::Stream ? "Stream" : "Save first"; }

// PS3 layout.hpp at 1.5x for a 1920 x 1080 TV. The renderer only needs solid rectangles, the logo and type.
template<class Canvas>
class TvControls {
public:
    explicit TvControls(Canvas& canvas) : c(canvas) {}
    Canvas& c;
    static constexpr uint32_t ground = 0x11151B, side = 0x171C24, panel = 0x1B212A, raised = 0x232B36;
    static constexpr uint32_t white = 0xE8ECF1, quiet = 0xAEB7C2, mint = 0x7FE3D4, line = 0x3A4553;
    static constexpr auto tiny = Font::Tiny, small = Font::Small, normal = Font::Regular, bold = Font::Body;
    static constexpr int left = 456, right = 1830, width = right - left;
    char buffer[160]{};

    template<class... Args>
    const char* format(const char* pattern, Args... args) {
        std::snprintf(buffer, sizeof buffer, pattern, args...);
        return buffer;
    }
    void text(int x, int y, const char* value, Font font = normal, uint32_t fg = white, uint32_t bg = ground) {
        c.text(x, y, font, fg, bg, value);
    }
    void end(int x, int y, const char* value, Font font = small, uint32_t fg = quiet, uint32_t bg = ground) {
        text(x - c.measure(font, value), y, value, font, fg, bg);
    }
    void center(int x, int y, const char* value, Font font, uint32_t fg, uint32_t bg) {
        text(x - c.measure(font, value) / 2, y, value, font, fg, bg);
    }
    void round(int x, int y, int w, int h, int radius, uint32_t color) {
        const int r = std::min({radius, w / 2, h / 2});
        if (w <= 0 || h <= 0) return;
        if (h > 2 * r) c.fill(x, y + r, w, h - 2 * r, color);
        int inset = r;
        for (int i = 0; i < r; ++i) {
            while (inset && (r - inset + 1) * (r - inset + 1) + (r - i - 1) * (r - i - 1) <= r * r) --inset;
            c.fill(x + inset, y + i, w - 2 * inset, 1, color);
            c.fill(x + inset, y + h - 1 - i, w - 2 * inset, 1, color);
        }
    }
    uint32_t focus(int x, int y, int w, int h, bool on, uint32_t idle = panel) {
        if (on) round(x - 5, y - 5, w + 10, h + 10, 15, mint);
        round(x, y, w, h, 10, on ? raised : idle);
        return on ? raised : idle;
    }
    void tick(int x, int y, bool checked, uint32_t bg) {
        round(x, y, 40, 40, 8, checked ? mint : quiet);
        if (!checked) round(x + 4, y + 4, 32, 32, 5, bg);
        else {
            for (int i = 0; i < 9; ++i) c.fill(x + 7 + i, y + 17 + i, 5, 5, ground);
            for (int i = 0; i < 16; ++i) c.fill(x + 15 + i, y + 25 - i, 5, 5, ground);
        }
    }
    // The sun, hills and colours used in tests/preview.cpp, drawn at each requested size.
    void cover(int x, int y, int w, int h, int id) {
        constexpr uint32_t colors[][3] = {
            {0xB83F2A,0xF2A53F,0x2C1022}, {0x7FA3C8,0xDFE8F0,0x24405F}, {0xEF974B,0xF4D45F,0x5C2030},
            {0x2F7D4C,0x9BD27A,0x10281E}, {0xA62A50,0xFF7D7D,0x2A0A1C}, {0x3A2A80,0x8D6AE8,0x0F0A28},
            {0x1F5E8C,0x6CC5D8,0x0A1A2C}};
        const auto& palette = colors[id % 7];
        c.fill(x, y, w, h, palette[0]);
        const int r = w * (34 + id % 3 * 8) / 200;
        round(x + w * (29 + id * 29 % 44) / 100 - r, y + h * 2 / 5 - r, r * 2, r * 2, r, palette[1]);
        for (int i = 0; i < w; ++i) {
            const int phase = (i * (130 + 15 * (id % 5)) / w + id * 37) % 200;
            const int t = phase % 100 - 50;
            const int hill = h * (62000 + (phase < 100 ? 5 : -5) * (2500 - t * t)) / 100000;
            c.fill(x + i, y + hill, 1, h - hill, palette[2]);
        }
    }
    void pad(int x, int y, int i) {
        const uint32_t body = i ? 0xD8D8DC : 0x101114;
        round(x, y, 54, 54, 27, body);
        round(x + 72, y, 54, 54, 27, body);
        c.fill(x + 27, y, 72, 45, body);
        c.fill(x + 25, y + 11, 8, 24, 0x5A5F68);
        c.fill(x + 17, y + 19, 24, 8, 0x5A5F68);
        round(x + 86, y + 22, 10, 10, 5, 0xE0B040);
        round(x + 100, y + 12, 10, 10, 5, 0x50B0E0);
    }
    void search_box(const char* title, const char* draft, int option) {
        constexpr int x = 552, y = 195, w = 1176, h = 562;
        round(x - 12, y - 12, w + 24, h + 24, 25, ground);
        round(x - 3, y - 3, w + 6, h + 6, 21, line);
        round(x, y, w, h, 18, panel);
        text(x + 48, y + 31, title, Font::Brand, white, panel);
        text(x + 48, y + 102, format("%s_", draft), bold, mint, panel);
        for (int i = 0; i < 27; ++i) {
            const int a = x + 48 + 121 * (i % 9), b = y + 192 + 107 * (i / 9);
            const auto bg = focus(a, b, 108, 86, i == option, ground);
            const char key[] = {char('A' + i), 0};
            center(a + 54, b + 20, i == 26 ? "Space" : key, i == 26 ? small : bold, white, bg);
        }
    }
    void search_hints() {
        hint("O", "Cancel"); hint("OPTIONS", "Search"); hint("S", "Delete"); hint("X", "Type");
    }
    // The footer reads right to left so a longer hint never moves Circle.
    int edge = right;
    void hint(const char* key, const char* label) {
        edge -= c.measure(small, label);
        text(edge, 989, label, small);
        edge -= 12;
        if (key[1]) {
            const int w = c.measure(tiny, key) + 26;
            edge -= w;
            round(edge, 988, w, 44, 9, line);
            round(edge + 2, 990, w - 4, 40, 7, ground);
            center(edge + w / 2, 994, key, tiny, quiet, ground);
        } else {
            edge -= 44;
            const int x = edge, y = 988;
            round(x, y, 44, 44, 22, white);
            switch (*key) {
                case 'X':
                    for (int i = 0; i < 20; ++i) {
                        c.fill(x + 10 + i, y + 10 + i, 5, 5, ground);
                        c.fill(x + 29 - i, y + 10 + i, 5, 5, ground);
                    }
                    break;
                case 'O':
                    round(x + 9, y + 9, 26, 26, 13, ground);
                    round(x + 13, y + 13, 18, 18, 9, white);
                    break;
                case 'S':
                    c.fill(x + 10, y + 10, 24, 24, ground);
                    c.fill(x + 14, y + 14, 16, 16, white);
                    break;
                case 'T':
                    for (int i = 0; i < 22; ++i) {
                        c.fill(x + 20 - i * 3 / 5, y + 9 + i, 4, 2, ground);
                        c.fill(x + 20 + i * 3 / 5, y + 9 + i, 4, 2, ground);
                    }
                    c.fill(x + 8, y + 29, 28, 4, ground);
                    break;
            }
        }
        edge -= 34;
    }
};

template<class Canvas>
class ScreenPainter : private TvControls<Canvas> {
    using Base = TvControls<Canvas>;
    using Base::c, Base::format, Base::text, Base::end, Base::center, Base::round, Base::focus, Base::tick;
    using Base::cover, Base::pad, Base::edge, Base::hint;
    using Base::ground, Base::side, Base::panel, Base::raised, Base::white, Base::quiet, Base::mint, Base::line;
    using Base::tiny, Base::small, Base::normal, Base::bold, Base::left, Base::right, Base::width;
    const Screens& s;
    Status status;

    void sidebar() {
        c.fill(0, 0, 408, 960, side);
        c.logo(64, 39);
        text(147, 49, "RomMBridge", Font::Brand, white, side);
        for (int i = 0; i < 4; ++i) {
            const int y = 126 + i * 63;
            const bool here = s.menu_row() == i;
            if (here && s.in_menu()) round(0, y, 396, 63, 12, mint);
            const auto bg = here ? raised : side;
            if (here) {
                const int gap = s.in_menu() ? 4 : 0;
                round(0, y + gap, 396 - gap, 63 - gap * 2, 9, bg);
                c.fill(0, y + gap, 20, 63 - gap * 2, bg);
            }
            if (s.in_menu() && !here && pages[i] == s.page()) c.fill(0, y + 10, 7, 43, mint);
            text(72, y + 10, menuNames[i], normal, white, bg);
            if (i == 1 && s.count()) {
                round(310, y + 11, 62, 41, 20, mint);
                center(341, y + 12, format("%d", s.count()), small, ground, mint);
            }
        }
        text(72, 891, "Sample library", small, mint, side);
        c.fill(0, 960, 1920, 2, 0x2A3340);
    }
    void home() {
        text(left, 47, "Your consoles", Font::Title);
        end(right, 66, format("%d sample games", s.consoles() * perConsole));
        for (int i = 0; i < s.consoles(); ++i) {
            const int x = left + i * 350;
            const bool on = !s.in_menu() && i == s.row();
            const uint32_t bg = on ? 0x51627A : 0x3A4555;
            if (on) round(x - 6, 132, 338, 264, 17, mint);
            round(x, 138, 326, 252, 11, bg);
            pad(x + 100, 196, i);
            center(x + 163, 296, platforms[i], normal, white, bg);
            center(x + 163, 338, format("%d games", perConsole), small, on ? white : quiet, bg);
        }
    }
    void library() {
        const char* heading = s.search_all() ? "All consoles" : platforms[s.console()];
        text(left, 47, heading, Font::Title);
        if (*s.query()) end(right, 65, format("%s   /   %d found", s.query(), s.rows()));
        else end(right, 65, format("%d games", s.rows()));
        if (!s.rows()) {
            text(left, 158, "No games found. Press Triangle to search again.");
            return;
        }
        const int shown = s.list() ? 8 : 10, first = s.row() / shown * shown;
        for (int i = 0; i < shown && first + i < s.rows(); ++i) {
            const int id = s.game(first + i);
            const bool on = first + i == s.row();
            const char* state = s.installed(id) ? "In demo" : s.queued(id) >= 0 ? "In Downloads" : "";
            if (s.list()) {
                const int y = 138 + i * 93;
                const auto bg = focus(left, y, 1263, 84, on);
                cover(left + 11, y + 6, 54, 72, id);
                text(left + 87, y + 19, samples[id].title, bold, white, bg);
                end(1464, y + 22, state, small, mint, bg);
                end(1629, y + 22, format("%u GB", s.for_game(id).size()), small, quiet, bg);
                if (s.selected(id)) tick(1656, y + 22, true, bg);
            } else {
                const int x = left + (i % 5) * 258, y = 138 + (i / 5) * 339;
                if (on) round(x - 6, y - 6, 243, 324, 7, mint);
                cover(x, y, 231, 312, id);
                if (*state) {
                    c.fill(x, y + 266, 231, 46, ground);
                    center(x + 115, y + 269, state, small, mint, ground);
                }
                if (s.selected(id)) tick(x + 178, y + 13, true, panel);
            }
        }
        const auto& game = samples[s.current()];
        for (int i = 0; i < 26; ++i) {
            const char ch = char(s.reverse() ? 'Z' - i : 'A' + i);
            bool present = false;
            for (int j = 0; j < s.rows(); ++j) present |= samples[s.game(j)].title[0] == ch;
            const char letter[] = {ch, 0};
            center(1810, 133 + 30 * i, letter, tiny, game.title[0] == ch ? mint : present ? white : 0x637080, ground);
        }
        text(left, 892, game.title, bold);
        end(1720, 895, format("%s   /   %u GB", platforms[s.current() / perConsole], s.for_game(s.current()).size()));
    }
    void details() {
        const auto entry = s.detail_choice();
        const int id = s.details();
        const bool fixed = s.installed(id) || s.queued(id) >= 0;
        text(left, 47, samples[id].title, Font::Title);
        cover(left, 138, 495, 669, id);
        const char* label = s.installed(id) ? "Finished in preview" : fixed ? "In Downloads" :
                            format("Add to Downloads, %u GB", entry.size());
        const int w = c.measure(bold, label) + 76;
        if (!fixed && !s.field()) round(993, 138, w + 24, 100, 20, white);
        round(999, 144, w + 12, 88, 17, ground);
        const auto bg = fixed ? raised : mint;
        round(1005, 150, w, 76, 12, bg);
        text(1043, 164, label, bold, fixed ? white : 0x0E2522, bg);
        const char* names[] = {"Console", "Method", "Demo time"};
        for (int i = 0; i < 3; ++i) {
            text(1005, 258 + 57 * i, names[i], normal, quiet);
            const char* value = i == 0 ? platforms[id / perConsole] : i == 1 ? method_name(entry.method) :
                                format("%u min %02u s", entry.duration() / 60, entry.duration() % 60);
            text(1230, 258 + 57 * i, value);
        }
        if (entry.method == Method::SaveFirst)
            text(1230, 425, entry.keep ? "Keep the package" : "Delete after installation", small, quiet);
        const char* files[] = {"Game", "Update", "Add-on"};
        for (int i = 0; i < 3; ++i) {
            const int y = 506 + 75 * i;
            const auto row = focus(988, y, 856, 63, !fixed && i && s.field() == i, ground);
            tick(1005, y + 12, !i || (i == 1 ? entry.update : entry.extra), row);
            text(1064, y + 8, files[i], bold, white, row);
            end(right, y + 11, format("%u GB", i ? 1 : samples[id].gib), small, quiet, row);
        }
        text(1005, 786, "Sample files only. No changes to your console.", small, quiet);
    }
    void downloads() {
        text(left, 47, "Downloads", Font::Title);
        end(right, 65, "Simulated progress");
        if (!s.count()) {
            text(left, 160, "No downloads yet.");
            text(left, 220, "Open a sample game or select several with Square.", small, quiet);
            return;
        }
        const int first = s.row() / 4 * 4;
        int y = 142;
        const int running = s.running();
        for (int i = first; i < std::min(s.count(), first + 4); ++i) {
            const auto& q = s.choice(i);
            const bool active = i == running;
            const int height = active ? 284 : 138;
            const auto bg = focus(450, y, 1384, height, i == s.row() && !s.in_menu(), ground);
            cover(474, y + 15, 80, 108, q.game);
            text(588, y + 12, samples[q.game].title, bold, white, bg);
            const unsigned percent = 100 * q.elapsed / q.duration();
            const char* state = q.done() ? "Finished in preview" : q.paused ? "Paused" : "Waiting";
            if (active) {
                const unsigned leftTime = q.duration() - q.elapsed;
                end(1806, y + 16, format("%u min %02u s left", leftTime / 60, leftTime % 60), small, white, bg);
                text(588, y + 64, "Whole game", small, white, bg);
                end(1806, y + 64, format("%u%%", percent), small, white, bg);
                const unsigned gameSeconds = samples[q.game].gib * 4;
                const bool base = q.elapsed < gameSeconds;
                const bool update = !base && q.update && q.elapsed < gameSeconds + 4;
                const unsigned part = base ? q.elapsed : (q.elapsed - gameSeconds) % 4;
                const unsigned total = base ? gameSeconds : 4;
                round(588, y + 111, 1218, 17, 8, line);
                round(588, y + 111, 1218 * q.elapsed / q.duration(), 17, 8, mint);
                text(588, y + 141, base ? "Game" : update ? "Update" : "Add-on", small, quiet, bg);
                end(1806, y + 141, format("%u of %u MB, 256 MB/s", part * 256, total * 256), small, quiet, bg);
                round(588, y + 189, 1218, 9, 4, line);
                round(588, y + 189, 1218 * part / total, 9, 4, 0x8FC1FF);
                text(588, y + 218, method_name(q.method), small, quiet, bg);
            } else {
                end(1806, y + 16, method_name(q.method), small, quiet, bg);
                text(588, y + 64, format("%s, %u GB, %u%%", state, q.size(), percent), small, q.done() ? mint : quiet, bg);
            }
            y += height + 20;
        }
        if (s.count() > 4) end(right, 895, format("%d of %d", s.row() + 1, s.count()));
    }
    void installed() {
        text(left, 47, "Installed", Font::Title);
        end(right, 65, "Simulated games only");
        if (!s.rows()) {
            text(left, 150, "No sample games have finished yet.");
            text(left, 212, "This preview never reads the games on your console.", small, quiet);
        }
        const int first = s.row() / 8 * 8;
        for (int i = first; i < std::min(s.rows(), first + 8); ++i) {
            const int y = 138 + 93 * (i - first), id = s.installed_game(i);
            const auto bg = focus(left, y, width, 84, i == s.row() && !s.in_menu());
            cover(left + 11, y + 6, 54, 72, id);
            text(left + 87, y + 19, samples[id].title, bold, white, bg);
            end(right - 24, y + 22, platforms[id / perConsole], small, quiet, bg);
        }
    }
    void settings() {
        text(left, 47, status.connectOnly ? "Connect to RomM" : "Settings", Font::Title);
        const auto row = [&](int y, const char* name, const char* value, int index = -1) {
            const auto bg = focus(437, y, 1412, 58, !s.in_menu() && s.row() == index, ground);
            text(left, y + 6, name, bold, white, bg);
            end(right, y + 10, value, small, quiet, bg);
        };
        const auto& result = s.check();
        const auto* host = s.server().host;
        const auto n = std::strlen(host);
        const char* label = !n ? "Enter address" : n > 40 ? format("...%s", host + n - 37) : host;
        row(140, "RomM server", status.offline ? "Offline" : label, 0);
        const char* note = "";
        uint32_t color = 0xFFC078;
        switch (result.state) {
            case CheckState::Idle: note = status.offline ? "Server access is disabled in this test." :
                "Check the server version over HTTPS. No account is needed."; color = quiet; break;
            case CheckState::Queued:
            case CheckState::Checking: note = "Checking the server over HTTPS..."; color = mint; break;
            case CheckState::Ready:
                note = s.can_pair() ? format("RomM %s is compatible. Press Triangle to pair.", result.version)
                                    : format("Connected to RomM %s. Version check passed.", result.version);
                color = mint; break;
            case CheckState::TooOld: note = "This server needs RomM 5.5.2 or newer."; break;
            case CheckState::Redirect: note = "The server redirected the request. Enter the final HTTPS address."; break;
            case CheckState::HttpError: note = format("The server returned HTTP %d. Check the address and port.", result.status); break;
            case CheckState::BadReply: note = "Could not read a RomM version from this server."; break;
            case CheckState::TooLarge: note = "The server reply was too large."; break;
            case CheckState::Unavailable: note = "Could not start the connection check."; break;
            case CheckState::Failed: note = "HTTPS failed. Check the address, network and server certificate."; break;
        }
        if (result.state == CheckState::Ready && c.measure(small, note) > width)
            note = s.can_pair() ? "RomM is compatible. Press Triangle to pair." : "RomM version check passed.";
        text(left, 213, note, small, color);
        if (status.connectOnly) {
            const bool ready = s.can_pair();
            round(left, 308, width, 250, 18, panel);
            text(left + 40, 343, ready ? "Pair your device" : "Check your server", Font::Brand, white, panel);
            text(left + 40, 421, ready ? "Press Triangle to show the QR code. Scan it with your phone."
                : n ? "Press Cross to review the address, then confirm it to connect."
                    : "Press Cross and enter your full RomM address, including https://.", small, quiet, panel);
            text(left + 40, 474, ready ? "Choose Approve in RomM. Your library will open automatically."
                : "Once connected, you can pair with your phone.", small, quiet, panel);
            text(left, 645, "On this console", bold);
            if (status.storage) text(left, 712, status.storage, small, quiet);
            text(left, 770, "To revoke access, disconnect from Home before closing the app.", small, quiet);
            return;
        }
        row(302, "Download method", method_name(s.method()), 1);
        if (s.rows() == 3) row(370, "Keep the package after installation", s.keep() ? "Yes" : "No", 2);
        text(left, 460, "These choices and the server address are cleared when you close the preview.", small, quiet);
        c.fill(left, 555, width, 2, line);
        row(585, "Build", format("%s   /   %s", status.device, status.version));
        row(653, "Last button", status.lastButton);
        row(721, "Time open", format("%u min %02u s", status.seconds / 60, status.seconds % 60));
    }
    void server_box() {
        const auto& edit = s.editor();
        constexpr int x = 494, y = 88, w = 1292, h = 792;
        round(x - 4, y - 4, w + 8, h + 8, 25, line);
        round(x, y, w, h, 21, panel);
        text(x + 48, y + 34, "RomM server", Font::Brand, white, panel);
        text(x + 48, y + 104, "Enter a host and optional port, such as romm.example.org:8443", small, quiet, panel);
        round(x + 44, y + 175, 1204, 161, 12, ground);
        text(x + 68, y + 190, "https://", normal, quiet);
        const auto* host = edit.draft.host;
        const auto length = std::strlen(host);
        for (size_t i = 0; i < 3 && i * 32 <= length; ++i) {
            const bool lastLine = length < (i + 1) * 32 || i == 2;
            text(x + 187, y + 190 + static_cast<int>(i) * 43, format("%.32s%s", host + i * 32, lastLine ? "_" : ""),
                 normal, mint);
        }
        for (int i = 0; i < 40; ++i) {
            const int a = x + 48 + (i % 10) * 121, b = y + 372 + (i / 10) * 84;
            const auto bg = focus(a, b, 107, 67, edit.key == i, ground);
            const char value[] = {ServerEditor::keys[i], 0};
            center(a + 53, b + 11, i == 39 ? "Clear" : value, i == 39 ? small : bold, white, bg);
        }
        const char* note = edit.invalid ? "Check the host and port (1-65535). Leave out any path." :
            edit.full ? "The address can contain up to 96 characters." : "Options checks the version only. No sign-in or download.";
        text(x + 48, y + 716, note, small, edit.invalid || edit.full ? 0xFFC078 : quiet, panel);
    }
    void overlay() {
        if (s.card() == Card::Server) return server_box();
        if (s.card() == Card::Search)
            return this->search_box(s.page() == Page::Home || s.search_all() ? "Search all" : "Search", s.draft(), s.option());
        const int x = 690, w = 900, y = 235, h = s.card() == Card::Actions ? 480 : 392;
        round(x - 12, y - 12, w + 24, h + 24, 25, ground);
        round(x - 3, y - 3, w + 6, h + 6, 21, line);
        round(x, y, w, h, 18, panel);
        const auto& q = s.choice(s.row());
        const bool remove = s.card() == Card::Remove;
        text(x + 45, y + 34, samples[q.game].title, Font::Brand, white, panel);
        text(x + 45, y + 107, remove ? "Remove this entry from the preview queue?" : "Download options", small, quiet, panel);
        const char* action = q.done() ? "Close" : q.paused ? "Resume" : "Pause";
        for (int i = 0; i < (remove ? 2 : 3); ++i) {
            const auto bg = focus(x + 35, y + 181 + i * 90, w - 70, 73, i == s.option());
            const char* label = !i ? (remove ? "Cancel" : action) :
                                i == 1 && !remove ? "Open the game page" : "Remove from the list";
            text(x + 61, y + 194 + i * 90, label, bold, white, bg);
        }
    }
    void footer() {
        if (status.confirmClose) {
            hint("O", "Cancel"); hint("S", "Close");
        } else if (s.card() == Card::Server) {
            hint("O", "Cancel"); hint("OPTIONS", "Check"); hint("S", "Delete"); hint("X", "Type");
        } else if (s.card() == Card::Search) {
            this->search_hints();
        } else if (s.card() != Card::None) {
            hint("O", "Back"); hint("X", "Choose");
        } else if (status.connectOnly) {
            hint("O", "Close...");
            if (s.can_pair()) hint("T", "Pair");
            if (!s.checking()) hint("OPTIONS", "Test storage");
            if (status.remembered) hint("S", "Forget address");
            else if (s.can_pair()) hint("S", "Save address");
            hint("X", "Server address");
        } else if (s.in_menu()) {
            hint("O", status.sdlTest && s.page() == Page::Home && !s.menu_row() ? "Close..." :
                      s.page() == Page::Home ? "Back" : "Home");
            hint("X", "Open");
        } else if (s.details() >= 0) {
            hint("O", "Back");
            if (s.queued(s.details()) < 0 && !s.installed(s.details())) hint("X", s.field() ? "Choose" : "Add");
        } else if (s.page() == Page::Library) {
            hint("O", "Home");
            if (s.rows()) {
                if (!s.selected_count()) {
                    hint("L2 R2", "Letter");
                    if (s.rows() > (s.list() ? 8 : 10)) hint("L1 R1", "Page");
                }
                hint("R3", s.reverse() ? "A-Z" : "Z-A");
                hint(status.sdlTest ? "L3" : "TOUCH", s.list() ? "Covers" : "List");
            }
            hint("T", "Search");
            if (s.selected_count()) hint("OPTIONS", "Add");
            if (s.rows()) {
                if (s.queued(s.current()) < 0 && !s.installed(s.current())) hint("S", "Select");
                hint("X", "Open");
            }
        } else {
            hint("O", "Menu");
            switch (s.page()) {
                case Page::Home: hint("T", "Search all"); hint("X", "Open"); break;
                case Page::Installed: if (s.rows()) hint("X", "Open"); break;
                case Page::Settings:
                    if (s.row()) hint("X", "Change");
                    else if (!s.checking() && !status.offline) {
                        hint("X", "Edit server");
                        if (s.can_pair()) hint("T", "Pair with RomM");
                    }
                    break;
                case Page::Downloads:
                    if (s.count()) {
                        hint("S", s.running() < 0 ? "Resume all" : "Pause all");
                        hint("T", "Options");
                        if (!s.choice(s.row()).done()) hint("X", s.choice(s.row()).paused ? "Resume" : "Pause");
                    }
                    break;
                default: break;
            }
        }
        const char* info = s.selected_count() && s.page() == Page::Library ?
            format("%d selected, %u GB", s.selected_count(), s.selected_size()) : status.connectOnly ? "HTTPS" : "Sample data";
        if (72 + c.measure(small, info) < edge) text(72, 989, info, small, quiet);
    }

public:
    ScreenPainter(Canvas& canvas, const Screens& screens, Status state) : Base(canvas), s(screens), status(state) {}
    void paint() {
        c.dimmed = status.confirmClose || s.card() != Card::None;
        c.clear(ground);
        if (status.connectOnly) {
            c.fill(0, 0, 408, 960, side);
            c.logo(64, 39);
            text(147, 49, "RomMBridge", Font::Brand, white, side);
            const bool ready = s.can_pair();
            const auto step = [&](int y, const char* number, const char* name, bool active) {
                const auto bg = active ? raised : side;
                if (active) round(34, y, 340, 78, 12, bg);
                text(60, y + 20, number, small, active ? mint : quiet, bg);
                text(123, y + 17, name, normal, active ? white : quiet, bg);
            };
            step(166, "01", "Server", !ready);
            step(260, "02", "Pair device", ready);
            step(354, "03", "Library", false);
            text(72, 892, status.version, small, quiet, side);
        } else sidebar();
        if (s.details() >= 0) details();
        else switch (s.page()) {
            case Page::Home: home(); break;
            case Page::Library: library(); break;
            case Page::Downloads: downloads(); break;
            case Page::Installed: installed(); break;
            case Page::Settings: settings(); break;
        }
        c.dimmed = false;
        if (s.card() != Card::None) overlay();
        footer();
    }
};

template<class Canvas>
void draw(Canvas& canvas, const Screens& screens, Status status) {
    ScreenPainter<Canvas>(canvas, screens, status).paint();
}

}  // namespace rb::preview
