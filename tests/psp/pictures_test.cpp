// Covers and icons: how they are decoded, and what comes to the screen when.
#include "../short_memory.hpp"
#include "pages.hpp"
#include "shell.hpp"

namespace {

Pictures some_cover() { return {{124, 186, std::vector<Pixel>(124 * 186, solid(0x808080))}, {}}; }
// Its left half is clear.
std::string with_alpha(uint32_t width, uint32_t height) {
    std::string row(1, '\0'), rows;
    for (uint32_t x = 0; x < width; ++x) row += x < width / 2 ? std::string("\0\0\0\0", 4) : std::string("\0\0\xff\xff", 4);
    for (uint32_t y = 0; y < height; ++y) rows += row;
    return png(width, height, rows, rgba);
}

}  // namespace

TEST(covers_are_as_large_as_they_are_drawn) {
    const Pictures cover = decode_cover(png(600, 900));
    CHECK(cover.large.width == 124 && cover.large.height == 186 && cover.small.width == 100 && cover.small.height == 150);
    CHECK(cover.large.pixels.front() == solid(0xFF0000) && cover.large.pixels.back() == solid(0x0000FF));
    CHECK(decode_cover(png(1000, 1500)).large.height == 186);
    CHECK(decode_cover(png(200, 100)).large.width == 124 && decode_cover(png(200, 100)).large.height == 62);
}

TEST(pictures_that_can_not_be_decoded) {
    CHECK(!decode_cover(png(1001, 100)).large && !decode_cover(png(100, 1501)).large);  // too large
    CHECK(!decode_cover(png(600, 900), 3'000'000).large && decode_cover(png(600, 900), 3'400'000).large);  // too much memory
    CHECK(!decode_cover("").large && !decode_cover("RIFF....WEBP").large && !decode_cover(png(60, 90).substr(0, 70)).large);
}

TEST(icons_keep_what_is_clear) {
    const std::string pixels = [] {
        std::string rows;
        for (int y = 0; y < 64; ++y) {
            rows += '\0';
            for (int x = 0; x < 64; ++x) rows += x < 32 ? std::string("\xff\0\0\xff", 4) : std::string("\0\0\0\0", 4);
        }
        return rows;
    }();
    const Picture icon = decode_icon(png(64, 64, pixels, rgba));
    CHECK(icon.width == 32 && icon.pixels.front() == solid(0xFF0000) && icon.pixels.back() >> 24 == 0);
}

TEST(few_pictures_are_kept) {
    Recent covers(coversKept);
    for (const char* name : {"a", "b", "a", "c"}) covers.find(name) ? void() : covers.put(name, some_cover());
    CHECK(covers.size() == 2 && covers.find("a") && covers.find("c") && !covers.find("b"));
    CHECK(coversKept == 2 && iconsKept == 8);
}

TEST(a_picture_that_is_not_there_yet_is_asked_for_again) {
    std::string file;
    Decoder decoder([&](const Wanted&) { return file; });
    decoder.want({{"a", false}});
    CHECK(decoder.work() && decoder.take().empty() && !decoder.work());
    file = "no picture";
    decoder.want({{"a", false}});
    CHECK(decoder.work());
    decoder.want({{"a", false}});
    CHECK(!decoder.work());  // it is finished
    const auto done = decoder.take();
    CHECK(done.size() == 1 && done.front().wanted.name == "a" && !done.front().pictures.large && !done.front().later);
}

TEST(covers_with_alpha) {
    bool ranOut = false;
    const Pictures cover = decode_cover(with_alpha(600, 900), decodingBytes, &ranOut);
    CHECK(cover.large.height == 186 && cover.large.pixels.back() == solid(0x0000FF) && !ranOut);
    CHECK(!decode_cover(with_alpha(1000, 1500), decodingBytes, &ranOut).large && !ranOut);  // it would need 12 MB
}

TEST(too_little_memory_is_not_a_bad_picture) {
    const std::string file = png(600, 900);
    bool ranOut = false;
    CHECK(!decode_cover("no picture", decodingBytes, &ranOut).large && !ranOut);
    CHECK(!decode_cover(file, 3'000'000, &ranOut).large && !ranOut);  // more than a picture may ever take
    // Its largest block takes 1.6 MB, and the rest of the app needs some meanwhile.
    for (const size_t bytes : {size_t{0}, size_t{1'000'000}, spareMemory, spareMemory + 1'500'000}) {
        int asked = 0;
        ranOut = false;
        CHECK(!decode_cover(file, decodingBytes, &ranOut, [&] { return ++asked, bytes; }).large && ranOut && asked > 0);
        ranOut = false;
        CHECK(!decode_icon(file, iconBox, &ranOut, [&] { return bytes; }) && ranOut);
    }
    ranOut = false;
    CHECK(decode_cover(file, decodingBytes, &ranOut, [] { return spareMemory + 1'800'000; }).large && !ranOut);
}

// Neither forgotten nor tried in every frame.
TEST(a_cover_that_had_too_little_memory_comes_later) {
    Sample psp;
    psp.open();
    psp.to_game("Copper Detective").press(Key::Ok);
    const Shot shot = psp.shot("game");
    const std::string& name = shot.view.cells.at(0).cover;
    std::vector<Pixel> pixels(screenLine * screenHeight);
    int files = 0;
    size_t memory = 1'000'000;
    Decoder decoder(
        [&](const Wanted& wanted) {
            ++files;
            CHECK(wanted.name == name);
            return shot.files.at(wanted.name);
        },
        [&] { return memory; });
    Shell shell(pixels.data(), decoder);
    CHECK(shell.start(file_text("shared/fonts/IBMPlexSans-Regular.ttf"), file_text("shared/fonts/IBMPlexSans-SemiBold.ttf")));
    int64_t ms = 0;
    const auto run = [&](int64_t to) {
        for (; ms < to; ms += 20) {
            shell.draw(shot.view, shot.around, ms);
            decoder.work();
        }
    };
    const auto picture = [&] { return pixels[100 * screenLine + 60]; };
    run(400);
    const Pixel name_only = picture();
    CHECK(files == 1);
    run(5000);
    CHECK(files == 1);
    run(60'000);
    CHECK(files > 2 && files < 10 && picture() == name_only);
    const int before = files;
    memory = 10'000'000;
    run(80'000);
    CHECK(files == before + 1 && picture() != name_only);
}

TEST(why_a_cover_has_no_picture) {
    rb::CoverCounts counts;
    std::string file;
    size_t memory = 100'000'000;
    Decoder decoder([&](const Wanted&) { return file; }, [&] { return memory; }, &counts);
    const auto line = [&](std::string now, bool icon = false) {
        file = std::move(now);
        decoder.want({{"a", icon}});
        decoder.work();
        decoder.take();
        return counts.take();
    };
    const std::string start = "covers: 0 fetched, 0 failed, 0 offline; ";
    CHECK(line(png(240, 360)) == start + "1 opened, 0 not a PNG, 0 too large, 0 damaged or no memory");
    CHECK(line("RIFF....WEBP") == start + "0 opened, 1 not a PNG, 0 too large, 0 damaged or no memory");
    CHECK(line(png(1001, 100)) == start + "0 opened, 0 not a PNG, 1 too large, 0 damaged or no memory");
    CHECK(line(png(60, 90).substr(0, 70)) == start + "0 opened, 0 not a PNG, 0 too large, 1 damaged or no memory");
    CHECK(line("").empty() && line(png(32, 32), true).empty());  // it is gone, and an icon
    memory = 1'000'000;
    CHECK(line(png(240, 360)) == start + "0 opened, 0 not a PNG, 0 too large, 1 damaged or no memory");
}

// Memory from new runs out as well.
TEST(short_memory_in_the_decoder) {
    const std::string file = png(60, 90);
    int later = 0;
    for (int works = 0; works < 100; ++works) {
        Decoder decoder([&](const Wanted&) {
            const ShortMemory::Enough enough;
            return file;
        });
        decoder.want({{"a cover with a long name, so that it takes memory", false}});
        {
            const ShortMemory shortMemory(works);
            decoder.work();
        }
        const std::list<Decoded> done = decoder.take();
        CHECK(done.size() <= 1 && (done.empty() || done.front().later || done.front().pictures.large));
        later += !done.empty() && done.front().later;
        if (!ShortMemory::failed()) break;
        decoder.want({{"b", false}});  // and it goes on
        CHECK(decoder.work() && decoder.take().front().pictures.large);
    }
    CHECK(later > 0);
}

// The main thread asks and takes, the Covers thread decodes.
TEST(decoder_from_two_threads) {
    const std::string cover = png(60, 90);
    Decoder decoder([&](const Wanted& wanted) { return wanted.name == "gone" ? "" : wanted.icon ? png(32, 32) : cover; });
    std::atomic<bool> stop = false;
    std::thread covers([&] {
        while (!stop)
            if (!decoder.work()) std::this_thread::yield();
    });
    int taken = 0;
    for (int i = 0; taken < 150 && i < 10'000'000; ++i) {
        const std::string name = std::to_string(taken / 3);
        decoder.want({{name, false}, {"gone", false}, {name, true}});
        for (const Decoded& one : decoder.take()) {
            CHECK(one.wanted.name != "gone" && !one.later && one.pictures.small && static_cast<bool>(one.pictures.large) != one.wanted.icon);
            ++taken;
        }
        std::this_thread::yield();
    }
    stop = true;
    covers.join();
    CHECK(taken >= 150);
}

// App fetches what is around the cursor for a long time. The cover at the cursor doesn't wait for that.
TEST(the_chosen_cover_does_not_wait_for_the_others) {
    Sample psp;
    psp.start();
    psp.app->key(Key::Ok);
    while (psp.app->work(Worker::Jobs)) {}
    Decoder decoder([&](const Wanted& wanted) { return psp.app->cover(wanted.name); });
    int rounds = 0;
    for (; rounds < 100; ++rounds) {
        const View view = psp.view();
        const Cell& cell = view.cells.at(static_cast<size_t>(view.cursor));
        if (cell.coverReady) decoder.want({{cell.cover, false}});
        CHECK(covers_round(*psp.app, decoder, false));
        const std::list<Decoded> done = decoder.take();
        if (done.empty()) continue;
        CHECK(done.front().wanted.name == cell.cover && done.front().pictures.large);
        break;
    }
    CHECK(rounds < 5 && psp.app->work(Worker::Covers));  // the others still come
    while (covers_round(*psp.app, decoder, false)) {}
}

// App ends what it has begun, but nobody looks at a picture any more, and each takes a part of a second.
TEST(no_picture_is_decoded_after_the_end_was_asked_for) {
    Sample psp;
    psp.start();
    psp.app->key(Key::Ok);
    while (psp.app->work(Worker::Jobs)) {}
    int decoded = 0;
    Decoder decoder([&](const Wanted&) { return ++decoded, std::string(); });
    decoder.want({{"a", false}, {"b", false}});
    CHECK(covers_round(*psp.app, decoder, true) && decoded == 0);
    psp.app->stop();
    while (covers_round(*psp.app, decoder, true)) {}
    CHECK(decoded == 0 && covers_round(*psp.app, decoder, false) && decoded == 1);
}

TEST_MAIN
