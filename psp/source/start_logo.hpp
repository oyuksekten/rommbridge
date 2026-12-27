// The logo while the app starts, its fade into the first page, and from when on the buttons count. The console's calls come from
// main, so that the PC tests cover it. For the main thread.
#pragma once
#include "canvas.hpp"
#include "rb/fade.hpp"
#include "rb/logo_player.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <functional>
#include <optional>
#include <utility>

class StartLogo {
public:
    struct Console {
        std::function<void()> show;      // the picture; returns when it is on the screen. The logo's thread calls it too
        LogoPlayer::Spawn spawn;         // starts the logo's thread
        std::function<void()> join;      // waits for its end
        std::function<bool()> quits;     // the player leaves the app
        std::function<void()> end;       // ends the program at once
        int64_t longestQuit = 0;         // microseconds, for the start to come to its end after that
        std::function<int64_t()> microseconds;
        std::function<void(int milliseconds)> sleep;
        std::function<void(const char* what, long long value)> log;
    };
    explicit StartLogo(Console console, Fade::Allocate allocate = {})
        : console_(std::move(console)), allocate_(std::move(allocate)) {}

    // picture: screenLine * screenHeight pixels. Until ready or stop they belong to the logo's thread. Without memory or a thread
    // there is no logo.
    void start(Pixel* picture) {
        picture_ = picture;
        std::fill_n(picture, pixels, ground);
        try {
            const int unit = startup::mark_unit(screenHeight), side = unit * 28;
            player_.emplace(LogoPlayer::Screen{
                .pixels = picture + (screenHeight - side) / 2 * screenLine + (screenWidth - side) / 2,
                .rowPixels = screenLine,
                .unit = unit,
                .still = true,
                .show =
                    [this] {
                        console_.show();
                        return true;
                    },
                .quitAsked =
                    [this] {
                        if (!quitSince_ && console_.quits()) quitSince_ = console_.microseconds();
                        return quitSince_;
                    },
                // A step of the start hangs, in the stick or the network.
                .giveUp = [this] { console_.end(); },
                .quitLimit = console_.longestQuit,
                // The clock goes on while the PSP sleeps, so this can come too early. It only says so.
                .hangs = [this] { console_.log("the logo's thread took longer than ms:", endLimit / 1000); },
                .endLimit = endLimit,
                .microseconds = console_.microseconds,
                .sleep = console_.sleep});
            if (player_->start(console_.spawn)) return;
        } catch (const std::exception&) {
        }
        player_.reset();
    }
    // False without a logo: then words have to say that the app starts. The picture is the caller's in that case.
    bool plays() {
        if (player_ && player_->failed()) stop();
        return player_.has_value();
    }
    // The app is ready. Returns when the logo has played out; at once when there is none or the player leaves.
    void ready() {
        if (!player_) return;
        player_->ready();
        console_.join();
        console_.log("logo, pictures:", player_->frames());
        console_.log("logo, longest time between two in ms:", player_->longest_gap() / 1000);
        console_.log("logo, longest drawing in us:", player_->longest_drawing());
        console_.log("logo, app ready after ms:", player_->ready_after() / 1000);
        if (player_->frames() > 0 && !console_.quits()) (fade_ = allocate_ ? Fade(allocate_) : Fade())->keep(picture_, pixels);
        player_.reset();
    }
    void stop() {
        if (!player_) return;
        player_->stop();
        console_.join();
        player_.reset();
    }

    // For each page that is in the picture. The first one fades in, and is on the screen then. False when it has to be shown.
    bool fade_in() {
        int frames = 0;
        if (fade_) {
            const int64_t began = console_.microseconds();
            int64_t longest = 0;
            Different different;
            frames = fade_->run(
                picture_, console_.microseconds,
                [this] {
                    if (console_.quits()) return false;
                    console_.show();
                    return true;
                },
                [&](const Pixel* logo, const Pixel* page, uint32_t weight, Pixel* out, size_t) {
                    const int64_t start = console_.microseconds();
                    different.mix(logo, page, weight, out);
                    longest = std::max(longest, console_.microseconds() - start);
                });
            console_.log("logo, pictures of the fade:", frames);
            console_.log("logo, longest mixing in us:", longest);
            console_.log("logo, the fade took ms:", (console_.microseconds() - began) / 1000);
            fade_.reset();
        }
        pageShown_ = true;
        return frames > 0;
    }
    bool fades() const { return fade_.has_value(); }  // the next page will
    // The memory is short: the first page comes without the fade.
    void no_fade() { fade_.reset(); }
    // Once for each look at the buttons. False until they were read with the whole first page on the screen: what is held then was
    // pressed before anybody saw it.
    bool buttons_count() { return std::exchange(looked_, pageShown_); }

private:
    static constexpr size_t pixels = size_t{screenLine} * screenHeight;
    static constexpr Pixel ground = solid(0x11151B);  // the mark's, and that of the pages
    static constexpr int64_t endLimit = 5'000'000;

    // Mixes only what differs between the logo and the page. All of the picture would take a PSP too long.
    class Different {
    public:
        void mix(const Pixel* logo, const Pixel* page, uint32_t weight, Pixel* out) {
            if (!std::exchange(known_, true)) find(logo, page);
            for (size_t y = 0; y < rows_.size(); ++y) {
                const size_t from = y * screenLine + rows_[y].from;
                mix_pictures(logo + from, page + from, weight, out + from, size_t{rows_[y].to} - rows_[y].from);
            }
        }

    private:
        struct Row {
            uint16_t from = 0, to = 0;
        };
        void find(const Pixel* logo, const Pixel* page) {
            for (Row& row : rows_) {
                size_t from = 0, to = screenWidth;
                while (from < to && logo[from] == page[from]) ++from;
                while (to > from && logo[to - 1] == page[to - 1]) --to;
                row = {static_cast<uint16_t>(from), static_cast<uint16_t>(to)};
                logo += screenLine;
                page += screenLine;
            }
        }
        std::array<Row, screenHeight> rows_;
        bool known_ = false;
    };

    const Console console_;
    const Fade::Allocate allocate_;  // empty: the usual one
    Pixel* picture_ = nullptr;
    std::optional<int64_t> quitSince_;
    std::optional<LogoPlayer> player_;
    std::optional<Fade> fade_;
    bool pageShown_ = false, looked_ = false;
};
