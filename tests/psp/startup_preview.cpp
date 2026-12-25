// The PSP's start-up logo in the order of time, see startup_preview.sh. The app's own code draws it: 60 pictures a second until the
// app is ready, and then the fade into a page.  startup_preview <folder>
#include "pages.hpp"
#include "shell.hpp"
#include "start_logo.hpp"

#include <atomic>
#include <chrono>
#include <thread>

namespace {

constexpr int64_t picture = 16667;  // microseconds

void save(const std::string& path, const std::vector<Pixel>& pixels) {
    std::string rows;
    for (size_t y = 0; y < screenHeight; ++y)
        for (size_t x = 0; x < screenWidth; ++x)
            for (const int shift : {0, 8, 16}) rows += static_cast<char>(pixels[y * screenLine + x] >> shift & 255);
    std::ofstream file(path, std::ios::binary);
    file << "P6 480 272 255\n" << rows;
    if (!file.good()) std::exit(1);
}

}  // namespace

int main(int count, char** values) {
    if (count != 2) return 2;
    std::vector<Pixel> screen(screenLine * screenHeight);
    std::vector<std::vector<Pixel>> shown;
    std::atomic<int> pictures = 0;
    std::atomic<int64_t> clock = 0;  // goes on with each picture, so that all runs are the same
    std::thread thread;
    StartLogo logo({.show =
                        [&] {
                            shown.push_back(screen);
                            clock += picture;
                            ++pictures;
                        },
                    .spawn =
                        [&](const std::function<void()>& run) {
                            thread = std::thread(run);
                            return true;
                        },
                    .join = [&] { thread.join(); },
                    .quits = [] { return false; },
                    .end = [] {},
                    .longestQuit = picture,
                    .microseconds = [&] { return clock.load(); },
                    .sleep = [](int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); },
                    .log = [](const char* what, long long value) { std::printf("%s %lld\n", what, value); }});
    logo.start(screen.data());
    while (pictures == 0) std::this_thread::yield();
    logo.ready();
    const size_t logos = shown.size();

    const std::vector<Shot> shots = all_shots();
    const auto shot = std::ranges::find(shots, "library-opening", &Shot::name);
    const auto file = [&](const std::string&) { return std::string(); };
    Decoder decoder(file);
    Shell shell(screen.data(), decoder, file);
    if (shot == shots.end() || !shell.start(file_text("shared/fonts/IBMPlexSans-Regular.ttf"), file_text("shared/fonts/IBMPlexSans-SemiBold.ttf")))
        return 1;
    shell.set_logo(file_text("ps3/assets/logo.png"));
    shell.draw(shot->view, shot->around, 0);
    if (!logo.fade_in()) return 1;

    for (size_t i = 0; i < shown.size(); ++i) {
        const size_t at = i < logos ? i : i - logos;
        const std::string number = std::to_string(at);
        save(std::string(values[1]) + (i < logos ? "/logo-" : "/fade-") + std::string(3 - number.size(), '0') + number + ".ppm", shown[i]);
    }
    return 0;
}
