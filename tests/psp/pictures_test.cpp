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
    bool later = true;
    const Pictures cover = unpack_cover(pack_cover(png(600, 900), later));
    CHECK(!later && cover.large.width == 124 && cover.large.height == 186 && cover.small.width == 100 && cover.small.height == 150);
    CHECK(cover.large.pixels.front() == solid(0xFF0000) && cover.large.pixels.back() == solid(0x0000FF));
    CHECK(cover.small.pixels.front() == solid(0xFF0000) && cover.small.pixels.back() == solid(0x0000FF));
    CHECK(decode_cover(png(1000, 1500)).height == 186);
    CHECK(decode_cover(png(200, 100)).width == 124 && decode_cover(png(200, 100)).height == 62);
    const Pictures wide = unpack_cover(pack_cover(png(200, 100), later));
    CHECK(wide.small == wide.large && wide.large.height == 62);
}

// What is saved can be read by every later app, so the bytes themselves count.
TEST(packed_covers) {
    const Picture picture{2, 1, {solid(0xFF8000), solid(0x0000FF)}};
    CHECK(packed(picture) == std::string("C1\2\1\x1f\x04\x00\xf8", 8));
    CHECK(unpack_cover(packed(picture)).large == Picture{2, 1, {solid(0xFF8200), solid(0x0000FF)}});
    Picture largest{124, 186, {}};
    for (uint32_t i = 0; i < 124 * 186; ++i) largest.pixels.push_back(solid(i * 0x010307));
    const std::string file = packed(largest);
    CHECK(file.size() == 46'132);
    const Pictures back = unpack_cover(file);
    for (size_t i = 0; i < largest.pixels.size(); ++i)
        for (const int shift : {0, 8, 16})
            CHECK(std::abs(static_cast<int>(back.large.pixels[i] >> shift & 255) - static_cast<int>(largest.pixels[i] >> shift & 255)) <= 4);
    CHECK(packed(back.large) == file);  // nothing more is lost
    CHECK(!unpack_cover(file.substr(1)).large && !unpack_cover(file.substr(0, 1000)).large && !unpack_cover(file + "x").large);
    CHECK(!unpack_cover("").large && !unpack_cover(std::string("C1\0\0", 4)).large && !unpack_cover(png(20, 30)).large);
}

TEST(the_small_cover_is_even) {
    Picture stripes{124, 186, {}};
    for (int i = 0; i < 124 * 186; ++i) stripes.pixels.push_back(solid(i % 2 ? 0xFFFFFF : 0));
    for (const Pixel pixel : unpack_cover(packed(stripes)).small.pixels) CHECK((pixel & 255) > 40 && (pixel & 255) < 215);
}

TEST(pictures_that_can_not_be_decoded) {
    CHECK(!decode_cover(png(1001, 100)) && !decode_cover(png(100, 1501)));  // too large
    CHECK(!decode_cover(png(600, 900), 3'000'000) && decode_cover(png(600, 900), 3'400'000));  // too much memory
    CHECK(!decode_cover("") && !decode_cover("RIFF....WEBP") && !decode_cover(png(60, 90).substr(0, 70)));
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
    Decoder decoder([&](const std::string&) { return file; });
    decoder.want({"a"});
    CHECK(decoder.work() && decoder.take().empty() && !decoder.work());
    file = "no picture";
    decoder.want({"a"});
    CHECK(decoder.work());
    decoder.want({"a"});
    CHECK(!decoder.work());  // it is finished
    const auto done = decoder.take();
    CHECK(done.size() == 1 && done.front().name == "a" && !done.front().picture && !done.front().later);
}

TEST(covers_with_alpha) {
    bool ranOut = false;
    const Picture cover = decode_cover(with_alpha(600, 900), decodingBytes, &ranOut);
    CHECK(cover.height == 186 && cover.pixels.back() == solid(0x0000FF) && !ranOut);
    CHECK(!decode_cover(with_alpha(1000, 1500), decodingBytes, &ranOut) && !ranOut);  // it would need 12 MB
}

TEST(too_little_memory_is_not_a_bad_picture) {
    const std::string file = png(600, 900);
    bool ranOut = false;
    CHECK(!decode_cover("no picture", decodingBytes, &ranOut) && !ranOut);
    CHECK(!decode_cover(file, 3'000'000, &ranOut) && !ranOut);  // more than a picture may ever take
    // Its largest block takes 1.6 MB, and the rest of the app needs some meanwhile.
    for (const size_t bytes : {size_t{0}, size_t{1'000'000}, spareMemory, spareMemory + 1'500'000}) {
        int asked = 0;
        ranOut = false;
        CHECK(!decode_cover(file, decodingBytes, &ranOut, [&] { return ++asked, bytes; }) && ranOut && asked > 0);
        ranOut = false;
        CHECK(!decode_icon(file, iconBox, &ranOut, [&] { return bytes; }) && ranOut);
    }
    ranOut = false;
    CHECK(decode_cover(file, decodingBytes, &ranOut, [] { return spareMemory + 1'800'000; }) && !ranOut);
}

// Neither forgotten nor tried in every frame.
TEST(an_icon_that_had_too_little_memory_comes_later) {
    Sample psp;
    psp.start();
    const Shot shot = psp.shot("home");
    std::vector<Pixel> pixels(screenLine * screenHeight);
    int files = 0;
    size_t memory = 1'000;
    Decoder decoder(
        [&](const std::string& name) {
            ++files;
            return shot.files.at(name);
        },
        [&] { return memory; });
    Shell shell(pixels.data(), decoder, [](const std::string&) { return std::string(); });
    CHECK(shell.start(file_text("shared/fonts/IBMPlexSans-Regular.ttf"), file_text("shared/fonts/IBMPlexSans-SemiBold.ttf")));
    int64_t ms = 0;
    const auto run = [&](int64_t to) {
        for (; ms < to; ms += 20) {
            shell.draw(shot.view, shot.around, ms);
            while (decoder.work()) {}
        }
    };
    run(400);
    const int first = files;
    const std::vector<Pixel> before = pixels;
    CHECK(first > 0);
    run(5000);
    CHECK(files == first);
    run(60'000);
    CHECK(files > first && files < first * 10 && pixels == before);
    memory = 10'000'000;
    run(80'000);
    CHECK(pixels != before);
}

TEST(why_a_cover_has_no_picture) {
    rb::CoverCounts counts;
    std::string counts_line;
    size_t memory = 100'000'000;
    const auto line = [&](const std::string& file) {
        bool later = false;
        CHECK(pack_cover(file, later, [&] { return memory; }, &counts).empty() != has(counts_line = counts.take(), "1 opened"));
        return counts_line;
    };
    const std::string start = "covers: 0 fetched, 0 failed, 0 offline; ";
    CHECK(line(png(240, 360)) == start + "1 opened, 0 not a PNG, 0 too large, 0 damaged or no memory; 0 saved, 0 not saved, 0 read in 0 ms");
    CHECK(line("RIFF....WEBP") == start + "0 opened, 1 not a PNG, 0 too large, 0 damaged or no memory; 0 saved, 0 not saved, 0 read in 0 ms");
    CHECK(line(png(1001, 100)) == start + "0 opened, 0 not a PNG, 1 too large, 0 damaged or no memory; 0 saved, 0 not saved, 0 read in 0 ms");
    CHECK(line(png(60, 90).substr(0, 70)) == start + "0 opened, 0 not a PNG, 0 too large, 1 damaged or no memory; 0 saved, 0 not saved, 0 read in 0 ms");
    memory = 1'000'000;
    CHECK(line(png(240, 360)) == start + "0 opened, 0 not a PNG, 0 too large, 1 damaged or no memory; 0 saved, 0 not saved, 0 read in 0 ms");
}

// Memory from new runs out as well.
TEST(short_memory_in_the_decoder) {
    const std::string file = png(60, 90);
    int later = 0;
    for (int works = 0; works < 100; ++works) {
        Decoder decoder([&](const std::string&) {
            const ShortMemory::Enough enough;
            return file;
        });
        decoder.want({"an icon with a long name, so that it takes memory"});
        {
            const ShortMemory shortMemory(works);
            decoder.work();
        }
        const std::list<Decoded> done = decoder.take();
        CHECK(done.size() <= 1 && (done.empty() || done.front().later || done.front().picture));
        later += !done.empty() && done.front().later;
        if (!ShortMemory::failed()) break;
        decoder.want({"b"});  // and it goes on
        CHECK(decoder.work() && decoder.take().front().picture);
    }
    CHECK(later > 0);
}

TEST(short_memory_while_packing) {
    const std::string file = png(60, 90);
    for (int works = 0;; ++works) {
        bool later = false;
        std::string result;
        {
            const ShortMemory shortMemory(works);
            result = pack_cover(file, later);
        }
        CHECK(result.empty() == later);
        if (!later) break;
        CHECK(works < 100);
    }
}

// The main thread asks and takes, the Covers thread decodes.
TEST(decoder_from_two_threads) {
    Decoder decoder([&](const std::string& name) { return name == "gone" ? "" : png(32, 32); });
    std::atomic<bool> stop = false;
    std::thread covers([&] {
        while (!stop)
            if (!decoder.work()) std::this_thread::yield();
    });
    int taken = 0;
    for (int i = 0; taken < 150 && i < 10'000'000; ++i) {
        const std::string name = std::to_string(taken / 3);
        decoder.want({name, "gone", name + "b"});
        for (const Decoded& one : decoder.take()) {
            CHECK(one.name != "gone" && !one.later && one.picture);
            ++taken;
        }
        std::this_thread::yield();
    }
    stop = true;
    covers.join();
    CHECK(taken >= 150);
}

// App ends what it has begun, but nobody looks at a picture any more, and each takes a part of a second.
TEST(no_picture_is_decoded_after_the_end_was_asked_for) {
    Sample psp;
    psp.start();
    psp.app->key(Key::Ok);
    while (psp.app->work(Worker::Jobs)) {}
    int decoded = 0;
    Decoder decoder([&](const std::string&) { return ++decoded, std::string(); });
    decoder.want({"a", "b"});
    CHECK(covers_round(*psp.app, decoder, true) && decoded == 0);
    psp.app->stop();
    while (covers_round(*psp.app, decoder, true)) {}
    CHECK(decoded == 0 && covers_round(*psp.app, decoder, false) && decoded == 1);
}

TEST_MAIN
