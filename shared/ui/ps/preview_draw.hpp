#pragma once
#include "preview.hpp"

#include <cstdio>

namespace rb::preview {

// Top-left coordinates in a 1920 x 1080 frame. Colours are 0xRRGGBB.
enum class Font { Small, Body, Title };
struct Status {
    const char* device;
    const char* version;
    const char* lastButton;
    unsigned seconds;
};

inline const char* method_name(Method method) { return method == Method::Stream ? "Stream" : "Save first"; }

template<class Canvas>
void draw(Canvas& c, const Screens& s, Status status) {
    constexpr uint32_t ground = 0x11151B, side = 0x171C24, panel = 0x1F2630, line = 0x2A3340;
    constexpr uint32_t white = 0xE8ECF1, quiet = 0xAEB7C2, mint = 0x7FE3D4, active = 0x16302E;
    constexpr auto small = Font::Small, body = Font::Body, title = Font::Title;
    constexpr const char* pages[] = {"Home", "Library", "Downloads", "Installed", "Settings"};
    const int page = static_cast<int>(s.page());
    char text[128];
    const auto box = [&](int x, int y, int w, int h, bool focused) {
        if (focused) c.fill(x - 3, y - 3, w + 6, h + 6, mint);
        const uint32_t bg = focused ? active : panel;
        c.fill(x, y, w, h, bg);
        return bg;
    };
    c.clear(ground);
    c.fill(0, 0, 428, 1080, side);
    c.text(78, 80, body, white, side, "RomMBridge");
    c.text(78, 138, small, mint, side, "OFFLINE PREVIEW");
    for (int i = 0; i <= static_cast<int>(Page::Settings); ++i) {
        const int y = 243 + 99 * i;
        const bool here = page == i;
        const auto bg = here ? active : side;
        if (here) {
            c.fill(0, y, 428, 86, bg);
            if (s.in_menu()) c.fill(0, y, 8, 86, mint);
        }
        c.text(78, y + 20, body, here ? mint : quiet, bg, pages[i]);
        if (i == static_cast<int>(Page::Downloads) && s.count()) {
            std::snprintf(text, sizeof text, "%d", s.count());
            c.text(363, y + 20, body, mint, bg, text);
        }
    }
    c.text(78, 908, small, white, side, status.device);
    std::snprintf(text, sizeof text, "Build %s", status.version);
    c.text(78, 955, small, quiet, side, text);

    const char* heading = s.details() ? samples[s.row()].title : pages[page];
    c.text(512, 80, title, white, ground, heading);
    c.fill(512, 179, 1312, 2, line);
    const char* action = s.in_menu() ? "Up / Down   Choose page" : "Up / Down   Choose row";
    const char* cross = s.in_menu() ? "Cross   Open" : "Cross   Select";
    const char* back = s.in_menu() && s.page() == Page::Home ? "Circle   Close" : "Circle   Back";
    switch (s.page()) {
        case Page::Home:
            c.text(512, 232, body, mint, ground, "Standalone app running");
            c.text(512, 304, body, white, ground, "Browse sample games and try the download queue.");
            c.text(512, 362, small, quiet, ground, "Nothing is downloaded or installed. Closing the app clears your choices.");
            c.fill(512, 476, 640, 184, panel);
            c.fill(1184, 476, 640, 184, panel);
            c.text(553, 507, small, quiet, panel, "Last button");
            c.text(553, 562, title, white, panel, status.lastButton);
            c.text(1225, 507, small, quiet, panel, "Time open");
            std::snprintf(text, sizeof text, "%u min %02u s", status.seconds / 60, status.seconds % 60);
            c.text(1225, 562, title, white, panel, text);
            cross = "Cross   Browse";
            break;
        case Page::Library:
            if (s.details()) {
                const auto choice = s.for_game(s.row());
                const auto game = samples[choice.game];
                std::snprintf(text, sizeof text, "%s   /   %u GB   /   Sample game", game.platform, game.gib);
                c.text(512, 236, body, quiet, ground, text);
                c.text(512, 352, small, quiet, ground, "Download method");
                c.text(512, 400, body, white, ground, method_name(choice.method));
                if (choice.method == Method::SaveFirst)
                    c.text(512, 465, small, quiet, ground, choice.keep ? "Keep the package" : "Delete the package after installation");
                const bool added = s.queued(s.row());
                const auto bg = box(512, 598, 552, 96, !added);
                c.text(550, 622, body, added ? quiet : mint, bg, added ? "Already in Downloads" : "Add to Downloads");
                action = "Options   Downloads";
                cross = added ? "" : "Cross   Add";
                break;
            }
            [[fallthrough]];
        case Page::Downloads: {
            const bool library = s.page() == Page::Library;
            if (!s.rows()) {
                c.text(512, 237, body, white, ground, "The preview queue is empty.");
                c.text(512, 309, small, quiet, ground, "Choose a sample game in Library to add it here.");
                cross = "";
                break;
            }
            c.text(512, 211, small, quiet, ground, library ? "Sample games" : "Preview only. No downloads will start.");
            for (int i = 0; i < s.rows(); ++i) {
                const int y = 277 + i * 102;
                const auto bg = box(512, y, 1312, 86, !s.in_menu() && i == s.row());
                const int index = library ? i : s.choice(i).game;
                const auto game = samples[index];
                c.text(549, y + 20, body, white, bg, game.title);
                std::snprintf(text, sizeof text, "%s   /   %u GB", game.platform, game.gib);
                c.text(1120, y + 26, small, quiet, bg, text);
                const char* label = library ? (s.queued(index) ? "In Downloads" : "") : method_name(s.choice(i).method);
                c.text(1480, y + 26, small, mint, bg, label);
            }
            if (!s.in_menu()) cross = library ? "Cross   Details" : "Cross   Remove";
            break;
        }
        case Page::Installed:
            c.text(512, 237, body, white, ground, "Installed games are unavailable in this preview.");
            c.text(512, 309, small, quiet, ground, "The app does not read or change games on this console.");
            cross = "";
            break;
        case Page::Settings:
            c.text(512, 211, small, quiet, ground, "These choices apply to new entries in the preview queue.");
            for (int i = 0; i < s.rows(); ++i) {
                const int y = 277 + i * 102;
                const auto bg = box(512, y, 1312, 86, !s.in_menu() && i == s.row());
                c.text(549, y + 20, body, white, bg, i ? "Keep the package after installation" : "Download method");
                c.text(1480, y + 20, body, mint, bg, i ? (s.keep() ? "Yes" : "No") : method_name(s.method()));
            }
            if (!s.in_menu()) cross = "Cross   Change";
            break;
    }
    c.fill(512, 913, 1312, 2, line);
    c.text(512, 955, small, quiet, ground, action);
    c.text(1050, 955, small, white, ground, cross);
    c.text(1590, 955, small, white, ground, back);
}

}  // namespace rb::preview
