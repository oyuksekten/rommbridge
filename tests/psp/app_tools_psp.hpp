// A PSP with the app, and games on its memory stick. All names are made up.
#pragma once
#include "../app_tools.hpp"
#include "games.hpp"
#include "rb/console.hpp"

inline const std::string foldersFile = data + "/folders.txt";
inline constexpr uint64_t MB = 1 << 20;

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

    Psp& open_library(const std::string& name = "PlayStation Portable") {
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
