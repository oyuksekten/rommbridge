// "Sort and filter" while the memory stick is out: nothing that is found out then counts.
#include "shelf.hpp"

namespace {

const std::string away = "The memory stick can't be read now.";

struct Pulled : Shelf {
    explicit Pulled(const std::string& slug) : Shelf(0) {
        const bool psp = slug == "psp";
        site.games.clear();
        for (int i = 0; i < 100; ++i) add(name_of(i), 1000, slug, psp ? ".iso" : ".smc");
        do_not_save();
        if (psp) put_on_stick({2});
        else put("ms0:/ROMs/snes/A002.smc", "old");
        start();
        open_library(psp ? "PSP" : "Super Nintendo");
    }
    void pull() { files.losePowerAt = files.calls + 1; }
    void put_back() {
        files.before = nullptr;
        files.restart();
    }
};

}  // namespace

TEST(out_during_the_walk) {
    enum When { Before, Between, InALook };
    for (const char* slug : {"psp", "snes"})
        for (const When when : {Before, Between, InALook}) {
            Pulled psp(slug);
            psp.filter().set("On this PSP");
            if (when == Before) psp.pull();
            psp.app->key(Key::Back);
            if (when != Before) psp.work_until([&] { return has(psp.view().bar, "Looked at 25"); });
            if (when == Between) psp.pull();
            if (when == InALook)
                psp.files.before = [&](std::string_view name, const std::string& path) {
                    if ((name == "exists" || name == "list") && (path.starts_with("ms0:/ISO") || path.starts_with("ms0:/ROMs"))) psp.pull();
                };
            psp.settle();
            const View out = psp.view();
            CHECK(out.total == (when == Before ? 0 : 1) && !out.waiting);
            if (when == Before) CHECK(out.message == away && psp.ok() == "Try again");
            else CHECK(out.bar == "Only 25 of 100 games are known" && out.detail == "On this PSP: 1 so far");
            // It waits, and neither asks the server nor looks all the time.
            const size_t asked = psp.site.asked.size();
            psp.pass(60);
            CHECK(psp.site.asked.size() <= asked + 1 && psp.view().total == out.total);
            psp.put_back();
            psp.pass(12);
            CHECK(psp.view().detail == "On this PSP: 1 game" && psp.view().bar.empty() && psp.names() == Strings{"A002"});
            psp.filter().set("On this PSP").show();
            CHECK(psp.view().detail == "Not on this PSP: 99 games");
        }
}

// Also when the walk was over: the look that comes with the games on the screen.
TEST(out_after_the_walk) {
    for (const char* slug : {"psp", "snes"}) {
        Pulled psp(slug);
        psp.filter().set("On this PSP").set("On this PSP").show();
        CHECK(psp.view().detail == "Not on this PSP: 99 games");
        psp.pull();
        for (int i = 0; i < 8; ++i) psp.press(Key::Next);
        CHECK(psp.view().total == 99);
        psp.put_back();
        psp.pass(30);
        CHECK(psp.view().detail == "Not on this PSP: 99 games" && psp.view().bar.empty());
    }
}

// Without the stick every file seems to exist, so what is in the rows by then stays as it was.
TEST(paging_while_it_is_out_marks_nothing) {
    for (const char* slug : {"psp", "snes"}) {
        Pulled psp(slug);
        psp.filter().set("On this PSP").set("On this PSP").show();
        const auto marked = [&] { return std::ranges::any_of(psp.view().cells, &Cell::onThisPs3); };
        CHECK(!marked());
        psp.pull();
        for (int i = 0; i < 8; ++i) {
            psp.press(Key::Next);
            CHECK(!marked());
        }
        psp.put_back();
        psp.pass(30);
        CHECK(!marked() && psp.view().detail == "Not on this PSP: 99 games");
    }
}

// Something else can be on it then.
TEST(another_stick_comes_back) {
    Pulled psp("psp");
    psp.filter().set("On this PSP");
    psp.app->key(Key::Back);
    psp.work_until([&] { return has(psp.view().bar, "Looked at 25"); });
    psp.pull();
    psp.settle();
    psp.files.files.erase("ms0:/ISO/A002.iso");
    psp.put_on_stick({5, 70});
    psp.put_back();
    psp.pass(12);
    CHECK((psp.names() == Strings{"A005", "H070"}));
}

TEST(try_again_looks_at_once) {
    Pulled psp("psp");
    psp.filter().set("On this PSP");
    psp.pull();
    psp.press(Key::Back);
    CHECK(psp.view().message == away);
    psp.put_back();
    psp.press(Key::Ok);
    CHECK(psp.names() == Strings{"A002"});
}

TEST_MAIN
