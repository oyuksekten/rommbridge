// Covers on the memory stick, in the whole app: while browsing, "Download all covers", and what the PSP may do meanwhile.
#include "app_tools_psp.hpp"

namespace {

const std::string covers = data + "/covers/", site = "/cover/small.png";

// 30 PSP games, 2 for the PS1 and a few for another console. One has no cover, and one has a cover that can't be opened.
struct Library : Psp {
    rb::CoverCounts counted;

    Library() {
        site.coverTime = "1";
        site.games.clear();
        for (int i = 10; i < 40; ++i) add("Game " + std::to_string(i), 1000);
        for (int i = 1; i < 3; ++i) add("Old " + std::to_string(i), 1000, "psx", ".bin");
        add("Other", 1000, "snes", ".sfc");
        site.games[20].cover = false;
        site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":30},
            {"id":5,"slug":"psx","name":"PlayStation","rom_count":2},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":1},
            {"id":8,"slug":"arcade","name":"Arcade","rom_count":70}])";
        site.picture = [](const std::string& url) { return has(url, "/31/") ? std::string("not a picture") : "picture " + url; };
        packCover = [](const std::string& file, bool&) { return has(file, "not a") ? "" : "packed " + file; };
        this->covers = &counted;
    }
    int asked() { return site.count(::site); }
    // Of the game at the cursor.
    std::string shown() const {
        const View now = view();
        return app->cover(now.cells.at(static_cast<size_t>(now.cursor)).cover);
    }
    size_t parts() const {
        return static_cast<size_t>(std::ranges::count_if(files.files, [](const auto& file) { return file.first.starts_with(::covers); }));
    }
    Row the(const std::string& start) const { return row(view(), start); }
    Library& open_covers() {
        to_tab("Settings").go_to("Covers").press(Key::Ok);
        CHECK(view().title == "Covers" && view().rows.size() == 3);
        return *this;
    }
    // Agrees to the question, and does nothing of it yet.
    Library& start_all() {
        open_covers().go_to("Download all").press(Key::Ok);
        CHECK(view().asks);
        app->key(Key::Right);
        app->key(Key::Ok);
        return *this;
    }
    // Lets the workers go on until `count` covers were asked for since.
    void load(int count) {
        const int before = asked();
        for (int i = 0; i < 1000 && asked() < before + count; ++i) app->work(Worker::Jobs) || app->work(Worker::Covers);
        CHECK(asked() == before + count);
        app->tick();
    }
    Library& restart() {
        Psp::start();
        return *this;
    }
};

}  // namespace


TEST(look) {
    Library psp;
    psp.restart().open_library();
    std::printf("first %d parts %zu\n", psp.asked(), psp.parts());
    psp.to_game("Game 30");
    std::printf("at 30: %d of 31: %d\n", psp.asked(), psp.site.count("/31/cover"));
    for (auto& r : psp.site.asked) if (has(r.url, "/cover/")) std::printf("%s\n", r.url.c_str());
    psp.open_covers().go_to("Download all").press(Key::Ok);
    std::printf("%s", all_text(psp.view()).c_str());
    psp.press({Key::Right, Key::Ok});
    std::printf("%s asked %d parts %zu", all_text(psp.view()).c_str(), psp.asked(), psp.parts());
    CHECK(false);
}
TEST_MAIN
