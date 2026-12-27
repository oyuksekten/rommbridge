// A console with many games, for the tests of "Sort and filter".
#pragma once
#include "app_tools_psp.hpp"

using Strings = std::vector<std::string>;

inline const std::string page = "Sort and filter", byIds = "&rom_ids=", orders = "with_rom_id_index=true", noMatch = "No game matches the filters.";

// Games of the PSP with numbers from 0 on in their names: each third one is a puzzle, each second from Europe, each fifth for 1-2 players and
// each tenth a favourite.
struct Shelf : Psp {
    explicit Shelf(int games = 60) {
        site.games.clear();
        for (int i = 0; i < games; ++i) {
            add(name_of(i), 1000);
            Game& game = site.games.back();
            game.genres = i % 3 == 0 ? Strings{"Puzzle", "Role-playing (RPG)"} : Strings{"Action"};
            game.regions = {i % 2 == 0 ? "Europe" : "Türkiye"};
            game.players = i % 5 == 0 ? "1-2" : "1";
            game.favourite = i % 10 == 0;
        }
        add("Other", 1000, "snes", ".sfc");
        site.games.back().genres = {"Racing"};
        site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":60},
            {"id":2,"slug":"snes","name":"Super Nintendo","rom_count":1}])";
    }
    // "A000", ten with each letter.
    static std::string name_of(int i) {
        const std::string number = std::to_string(1000 + i);
        return static_cast<char>('A' + i / 10 % 26) + number.substr(1);
    }
    void put_on_stick(std::initializer_list<int> games) {
        for (const int i : games) put("ms0:/ISO/" + name_of(i) + ".iso", an_iso("", 40'000));
    }
    void do_not_save() {
        put(data + "/save-lists.txt", "don't save\n");
        packCover = [](const std::string& file, bool&) { return file; };
    }
    Shelf& begin() {
        start();
        open_library();
        return *this;
    }
    // The page has to be open. value: for a row that opens a list of them.
    Shelf& set(const std::string& row, const std::string& value = "") {
        CHECK(view().title == page);
        go_to(row).press(Key::Ok);
        if (value.empty()) return *this;
        CHECK(view().title == row);
        for (int i = 0; i < 50 && row_at_cursor() != value; ++i) press(Key::Down);
        for (int i = 0; i < 50 && row_at_cursor() != value; ++i) press(Key::Up);
        CHECK(row_at_cursor() == value);
        press(Key::Ok);
        return *this;
    }
    Shelf& filter() {
        press(Key::Sort);
        CHECK(view().title == page);
        return *this;
    }
    Shelf& show() {
        press(Key::Back);
        CHECK(view().kind == Kind::Library);
        return *this;
    }
    // Until this is true, one piece of work after the other.
    template <typename Done>
    void work_until(const Done& done) {
        for (int i = 0; i < 1000 && !done(); ++i)
            if (!app->work(Worker::Jobs) && !app->work(Worker::Covers)) break;
        CHECK(done());
    }
    // Of the whole list, from the top.
    Strings names() {
        if (view().kind != Kind::Library) return {"no list"};
        while (view().first + view().cursor > 0) press(Key::Previous);
        Strings all;
        const int total = view().total;
        for (int i = 0; i < total; ++i) {
            const View now = view();
            all.push_back(now.cells.at(static_cast<size_t>(now.cursor)).name);
            press(Key::Down);
        }
        return all;
    }
    std::string last(const std::string& part) {
        for (auto one = site.asked.rbegin(); one != site.asked.rend(); ++one)
            if (has(one->url, part)) return one->url;
        return "";
    }
    std::map<std::string, std::string> lists() const {
        std::map<std::string, std::string> all;
        for (const auto& [path, file] : files.files)
            if (path.starts_with(data + "/lists/")) all[path] = file.data;
        return all;
    }
    std::string ok() const { return label(view(), Key::Ok); }
};

template <typename Which>
Strings some(int games, const Which& which) {
    Strings names;
    for (int i = 0; i < games; ++i)
        if (which(i)) names.push_back(Shelf::name_of(i));
    return names;
}
