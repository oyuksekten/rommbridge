// A PSP with the app, and games on its memory stick. All names are made up.
#pragma once
#include "../app_tools.hpp"
#include "games.hpp"
#include "rb/console.hpp"

inline const std::string foldersFile = data + "/folders.txt";
inline constexpr uint64_t MB = 1 << 20;

// A row of Settings > "Lists and covers", or of one of the two pages that it opens.
struct SavedRow {
    std::string page, text;
    bool operator==(const SavedRow&) const = default;
};
inline const SavedRow gameLists{"Lists and covers", "Game lists"}, gameCovers{"Lists and covers", "Covers"}, byBoth{"Lists and covers", "Download both"};
inline const SavedRow allLists{"Game lists", "Download all"}, saveLists{"Game lists", "Save while browsing"}, deleteLists{"Game lists", "Delete saved game lists"};
inline const SavedRow allCovers{"Covers", "Download all"}, saveCovers{"Covers", "Save while browsing"}, deleteCovers{"Covers", "Delete saved covers"};

struct Psp : Ps3 {
    explicit Psp(bool paired = true) : Ps3(paired) {
        downloads.chunk = 5000;
        site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":9},
            {"id":5,"slug":"psx","name":"PlayStation","rom_count":1},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":2}])";
        site.games.clear();
        for (const char* name : {"Alpha", "Beta", "Gamma"}) add(name, 1000);
    }
    // A PSP game of the server, with its name as its file's.
    void add(const std::string& name, uint64_t size, const std::string& slug = "psp", const std::string& ending = ".iso") {
        const int id = 11 + static_cast<int>(site.games.size());
        site.games.push_back({id, name, slug, {{id * 10, name + ending, size}}, true, name + ending});
        serve();
    }
    void put(const std::string& path, const std::string& content) { files.files[path] = {content, content.size(), true}; }
    // Discs on the stick, each of this size, and so little free space that a download has `room` bytes.
    void fill_stick(std::initializer_list<const char*> names, uint64_t room, size_t size = 400'000) {
        for (const char* name : names) put(std::string("ms0:/ISO/") + name + ".iso", an_iso("", size));
        files.space = rb::spareBytes + room;
    }
    bool holds(const std::string& path) const { return files.files.contains(path); }

    Psp& open_library(const std::string& name = "PSP") {
        open_platform(name);
        CHECK(view().kind == Kind::Library && view().title == name);
        return *this;
    }
    // From an open library, by the game's name.
    Psp& to_game(const std::string& name) {
        for (int i = 0; i < 50 && view().first + view().cursor > 0; ++i) press(Key::Up);
        for (int i = 0; i < 50; ++i) {
            const View now = view();
            if (now.cells.at(static_cast<size_t>(now.cursor)).name == name) return *this;
            press(Key::Down);
        }
        CHECK(!"no such game");
        return *this;
    }
    Psp& select(std::initializer_list<const char*> names) {
        for (const char* name : names) to_game(name).press(Key::Select);
        return *this;
    }
    // Home, the library, the game's page and its button.
    Psp& download_one(const std::string& name) {
        open_library().to_game(name).press({Key::Ok, Key::Ok});
        return *this;
    }
    Psp& to_tab(const std::string& title) {
        if (view().kind == Kind::Library || view().kind == Kind::Game) press(Key::Downloads);  // L and R page there
        for (int i = 0; i < 4 && view().title != title; ++i) press(Key::NextTab);
        CHECK(view().title == title);
        return *this;
    }
    // Home's tile for My games. Continue can be before it.
    Tile my_games_tile() const {
        const View now = view();
        CHECK(now.kind == Kind::Home);
        const auto tile = std::ranges::find(now.tiles, "My games", &Tile::name);
        CHECK(tile != now.tiles.end());
        return *tile;
    }
    std::string row_at_cursor() const {
        const View now = view();
        return now.cursor < 0 ? "" : now.rows.at(static_cast<size_t>(now.cursor)).text;
    }
    // Only keys, and no worker does anything.
    void keys_to(const std::string& text) const {
        for (int i = 0; i < 20; ++i) app->key(Key::Up);
        for (int i = 0; i < 20 && row_at_cursor() != text; ++i) {
            app->key(Key::Down);
            for (int j = 0; j < 3 && row_at_cursor() != text; ++j) app->key(Key::Right);
        }
        CHECK(row_at_cursor() == text);
    }
    bool about_saved() const {
        const std::string title = view().title;
        return !view().asks && (title == gameLists.page || title == allLists.page || title == allCovers.page);
    }
    // From one of the three pages, also with keys only.
    void keys_to(const SavedRow& to) const {
        CHECK(about_saved());
        if (view().title != to.page && view().title != gameLists.page) app->key(Key::Back);
        if (view().title != to.page) {
            keys_to(to.page);
            app->key(Key::Ok);
        }
        CHECK(view().title == to.page && view().rows.size() == 3);
        keys_to(to.text);
    }
    Psp& at(const SavedRow& to) {
        if (!about_saved()) to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
        keys_to(to);
        return *this;
    }
    // What this row shows. The player is where they were, but a message that was only told once is gone.
    Row saved_row(const SavedRow& of) const {
        const SavedRow before{view().title, row_at_cursor()};
        if (before.page == of.page) return row(view(), of.text);
        keys_to(of);
        const Row found = row(view(), of.text);
        keys_to(before);
        return found;
    }
    std::vector<std::string> row_texts() const {
        std::vector<std::string> texts;
        for (const Row& row : view().rows) texts.push_back(row.text);
        return texts;
    }
    // Whether the queue may delete this one when it needs the space.
    bool ticked(const std::string& path) const {
        const auto queue = files.files.find(queueFile);
        return queue != files.files.end() && has(queue->second.data, path);
    }
};
