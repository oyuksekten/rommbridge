#include "check.hpp"
#include "covers.hpp"
#include "pngs.hpp"

#include <algorithm>
#include <atomic>
#include <thread>

// From the address sanitizer. The compiler image has no header for it.
extern "C" int __sanitizer_install_malloc_and_free_hooks(void (*)(const volatile void*, size_t), void (*)(const volatile void*));

namespace {

std::atomic<size_t> largest = 0;
void note_malloc(const volatile void*, size_t size) { largest = std::max(largest.load(), size); }
void note_free(const volatile void*) {}

}  // namespace

TEST(shrinks_into_its_box) {
    const Picture tall = decode_cover(png(266, 399), 134, 150);
    CHECK(tall.width == 100 && tall.height == 150 && tall.pixels.size() == 15000);
    CHECK(tall.pixels.front() == 0xffff0000 && tall.pixels.back() == 0xff0000ff);
    const Picture wide = decode_cover(png(400, 100), 134, 150);
    CHECK(wide.width == 134 && wide.height == 33);
    CHECK(decode_cover(png(1000, 1500), 134, 150));
    CHECK(decode_cover(png(1, 1), 134, 150).height == 134);
    CHECK(decode_cover(png(1000, 1), 134, 150).height == 1);
}

TEST(icons_keep_transparency) {
    const std::string clearGreen("\0\xff\0\0", 4), solidRed("\xff\0\0\xff", 4), clearRow = '\0' + clearGreen + clearGreen;
    std::string halves;
    for (int y = 0; y < 4; ++y) halves += clearRow + solidRed + solidRed;
    const std::string file = png(4, 4, halves, rgba);
    // Colours count by their alpha, so nothing of the clear green shows at the edge.
    CHECK(decode_icon(file, 1, 1).pixels == std::vector<uint32_t>{0x7fff0000});
    const Picture whole = decode_icon(file, 4, 4);
    CHECK(whole.width == 4 && whole.height == 4 && whole.pixels.size() == 16);
    CHECK(whole.pixels.front() >> 24 == 0 && whole.pixels.back() == 0xffff0000);

    const Picture clear = decode_icon(png(2, 2, clearRow + clearRow, rgba), 2, 2);
    CHECK(clear.pixels.size() == 4 && std::ranges::all_of(clear.pixels, [](uint32_t pixel) { return pixel >> 24 == 0; }));
}

TEST(icons_without_transparency_are_like_covers) {
    CHECK(decode_icon(png(266, 399), 134, 150).pixels == decode_cover(png(266, 399), 134, 150).pixels);
    // All of the largest picture into one pixel: the sums have to be large enough.
    std::string white;
    for (int y = 0; y < coverHeight; ++y) white += '\0' + std::string(coverWidth * 4, '\xff');
    CHECK(decode_icon(png(coverWidth, coverHeight, white, rgba), 1, 1).pixels == std::vector<uint32_t>{0xffffffff});
}

TEST(cut_off_or_changed_files_are_harmless) {
    const std::string whole = png(60, 90);
    for (size_t size = 0; size < whole.size(); ++size) decode_cover(whole.substr(0, size), 134, 150);
    CHECK(!decode_cover(whole.substr(0, whole.size() / 2), 134, 150));
    for (size_t at = 0; at < whole.size(); ++at) {
        std::string changed = whole;
        changed[at] = static_cast<char>(changed[at] ^ 0x5a);
        decode_cover(changed, 134, 150);
    }
}

TEST(claimed_sizes_are_checked_before_any_memory_is_taken) {
    const std::string tiny = rows(10, 10);
    const std::string claims[] = {png(60000, 60000, tiny), png(8000, 8000, tiny), png(1001, 10), png(10, 1501), png(0, 10, tiny),
                                  png(10, 0, tiny), png(0xffffffff, 0xffffffff, tiny)};
    __sanitizer_install_malloc_and_free_hooks(note_malloc, note_free);
    for (const std::string& claim : claims) {
        largest = 0;
        CHECK(!decode_cover(claim, 134, 150));
        CHECK(!decode_icon(claim, 48, 48));
        CHECK(largest < 100'000);
    }
}

TEST(a_small_file_that_unpacks_to_a_huge_one) {
    const std::string bomb = png(10, 10, std::string(200'000'000, '\0'));
    CHECK(bomb.size() < coverBytes);
    largest = 0;
    decode_cover(bomb, 134, 150);
    decode_icon(bomb, 48, 48);
    CHECK(largest <= 16u << 20);
}

TEST(only_png) {
    CHECK(!decode_cover("", 134, 150));
    CHECK(!decode_icon("", 48, 48));
    CHECK(!decode_icon(png(10, 10) + std::string(coverBytes, 'x'), 48, 48));
    CHECK(!decode_cover(std::string("RIFF\x10\0\0\0WEBPVP8 ", 16) + std::string(100, 'x'), 134, 150));
    CHECK(!decode_cover("\xff\xd8\xff\xe0" + std::string(100, 'x'), 134, 150));
    CHECK(!decode_cover(png(10, 10) + std::string(coverBytes, 'x'), 134, 150));
}

TEST(decoder_does_what_is_on_the_screen) {
    std::vector<std::string> read;
    CoverDecoder decoder([&](const Cover& cover) {
        read.push_back(cover.name);
        return cover.name == "webp" ? "RIFF" : png(20, 30);
    });
    CHECK(decoder.ready() && !decoder.work());
    decoder.want({{"a", 134, 150}, {"webp", 134, 150}, {"c", 134, 150}});
    CHECK(decoder.work() && decoder.work());
    decoder.want({{"d", 300, 400}});  // the player has gone on
    CHECK(decoder.work() && !decoder.work());
    CHECK(read == (std::vector<std::string>{"a", "webp", "d"}));
    const auto done = decoder.take();
    CHECK(done.size() == 3 && done[0].first.name == "a" && done[0].second.height == 150);
    CHECK(!done[1].second && done[2].second.width == 266);
    CHECK(decoder.take().empty());
}

TEST(decoder_never_does_one_twice) {
    int times = 0;
    CoverDecoder* used = nullptr;
    CoverDecoder decoder([&](const Cover&) {
        ++times;
        used->want({{"a", 134, 150}});  // the screen is drawn again meanwhile
        return png(20, 30);
    });
    used = &decoder;
    decoder.want({{"a", 134, 150}});
    CHECK(decoder.work() && !decoder.work());
    decoder.want({{"a", 134, 150}});  // still not taken
    CHECK(!decoder.work() && times == 1 && decoder.take().size() == 1);
}

// App has the file for as long as its page is shown. When the player comes back to the page it is there again.
TEST(a_file_that_is_gone_can_be_asked_for_again) {
    std::string file;
    CoverDecoder decoder([&](const Cover&) { return file; });
    decoder.want({{"a", 134, 150}});
    CHECK(decoder.work() && decoder.take().empty());
    file = png(20, 30);
    decoder.want({{"a", 134, 150}});
    CHECK(decoder.work() && decoder.take().size() == 1);
}

TEST(decoder_with_two_threads) {
    CoverDecoder decoder([](const Cover&) { return png(20, 30); });
    std::atomic<bool> stop = false;
    std::thread thread([&] {
        while (!stop) decoder.work();
    });
    size_t got = 0;
    for (int i = 0; got < 50; ++i) {
        decoder.want({{std::to_string(i), 134, 150}});
        got += decoder.take().size();
    }
    stop = true;
    thread.join();
}

TEST(decoder_keeps_the_transparency_of_icons) {
    const std::string clear("\0\xff\0\0", 4), file = png(2, 2, '\0' + clear + clear + '\0' + clear + clear, rgba);
    std::vector<Cover> read;
    CoverDecoder decoder([&](const Cover& cover) {
        read.push_back(cover);
        return file;
    });
    const Cover icon = {"a", 2, 2, true}, cover = {"a", 2, 2};
    decoder.want({icon, cover});
    CHECK(decoder.work() && decoder.work() && read == (std::vector{icon, cover}));
    const auto done = decoder.take();
    CHECK(done.size() == 2 && done[0].first == icon && done[0].second.pixels.at(0) >> 24 == 0);
    CHECK(done[1].first == cover && done[1].second.pixels.at(0) >> 24 == 0xff);
}

TEST(the_16_last_used_icons_stay) {
    RecentCovers<int> kept(iconsKept);
    for (int i = 0; i < 20; ++i) kept.put({std::to_string(i), 1, 1, true}, i);
    CHECK(kept.size() == 16 && !kept.find({"3", 1, 1, true}) && kept.find({"4", 1, 1, true}) && !kept.find({"4", 1, 1}));
}

TEST(the_24_last_used_stay) {
    RecentCovers<int> kept(coversKept);
    for (int i = 0; i < 24; ++i) kept.put({std::to_string(i), 1, 1}, i);
    CHECK(kept.find({"0", 1, 1}) && !kept.find({"0", 2, 2}));
    kept.put({"new", 1, 1}, 99);
    CHECK(kept.size() == 24 && kept.find({"0", 1, 1}) && !kept.find({"1", 1, 1}) && *kept.find({"new", 1, 1}) == 99);
    kept.put({"new", 1, 1}, 7);
    CHECK(kept.size() == 24 && *kept.find({"new", 1, 1}) == 7);
}

TEST(a_small_cover_from_the_large_one) {
    const Picture large = decode_cover(png(200, 270), 154, 208);
    const Picture small = smaller(large, 36, 48);
    CHECK(small.width == 35 && small.height == 48 && small.pixels.size() == 35 * 48);
    CHECK(small.pixels.at(0) == large.pixels.at(0));
    CHECK(!smaller(Picture{}, 36, 48));
    // The colours are averaged, and stay in their places.
    const Picture two = {4, 2, {0xFF000000, 0xFF0000FE, 0xFF100000, 0xFF100000, 0xFF000000, 0xFF0000FE, 0xFF100000, 0xFF100000}};
    CHECK((smaller(two, 2, 1).pixels == std::vector<uint32_t>{0xFF00007F, 0xFF100000}));
}

TEST(small_covers) {
    const struct {
        int width, height, smallWidth, smallHeight;
    } cases[] = {{266, 399, 170, 256}, {399, 266, 256, 170}, {1000, 1500, 170, 256}, {256, 256, 256, 256}, {257, 257, 256, 256},
                 {60, 90, 60, 90},     {90, 61, 90, 61},     {1, 1, 1, 1},           {1000, 1, 256, 1},    {1, 1500, 1, 256}};
    for (const auto& one : cases) {
        const std::string file = png(static_cast<uint32_t>(one.width), static_cast<uint32_t>(one.height)), small = small_cover(file);
        // Read with the size that it has, so nothing is scaled here.
        const Picture read = decode_cover(small, one.smallWidth, one.smallHeight);
        CHECK(read.width == one.smallWidth && read.height == one.smallHeight);
        const int box = std::max(one.smallWidth, one.smallHeight);
        CHECK(read.pixels == decode_cover(file, box, box).pixels);
        CHECK(small.substr(16, 8) == number(static_cast<uint32_t>(one.smallWidth)) + number(static_cast<uint32_t>(one.smallHeight)));
        CHECK(small.size() < coverBytes);
    }
    for (const std::string& bad : {std::string(), std::string("RIFF"), png(1001, 10), png(300, 450).substr(0, 300)})
        CHECK(small_cover(bad).empty());
}

TEST(small_covers_beside_the_decoder) {
    CoverDecoder decoder([](const Cover&) { return png(20, 30); });
    std::atomic<bool> stop = false;
    std::thread thread([&] {
        while (!stop) {
            decoder.want({{"a", 134, 150}});
            decoder.work();
            decoder.take();
        }
    });
    const std::string expected = small_cover(png(300, 450));
    for (int i = 0; i < 20; ++i) CHECK(!expected.empty() && decoder.small_cover(png(300, 450)) == expected);
    stop = true;
    thread.join();
}

TEST(tint_of_a_cover) {
    const auto picture = [](std::vector<uint32_t> pixels) {
        Picture result{static_cast<int>(pixels.size()), 1, {}};
        for (int i = 0; i < 5; ++i)  // each one five times: it doesn't look at all of them
            for (const uint32_t pixel : pixels) result.pixels.push_back(pixel);
        result.height = 5;
        return result;
    };
    CHECK(tint_of(picture({0xFF800000, 0xFF800000, 0xFF800000})) == 0xFF0000);
    CHECK(tint_of(Picture{}) == 0 && tint_of(picture({0xFF000000, 0xFF030303})) == 0);
    CHECK(tint_of(picture({0xFF808080, 0xFF808080})) == 0xFFFFFF);
    // One strong blue among three greys is still blue.
    const uint32_t blue = tint_of(picture({0xFF808080, 0xFF808080, 0xFF2040C0, 0xFF808080}));
    CHECK((blue & 255) == 255 && (blue >> 16) < 160);
}

TEST_MAIN
