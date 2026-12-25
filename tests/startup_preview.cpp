// Pictures of the start-up logo at 720 lines, see startup_preview.sh. The app's own code draws them.
#include "rb/fade.hpp"
#include "rb/startup_mark.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr size_t width = 1280, height = 720;
using Canvas = std::vector<uint32_t>;

void save(const std::string& path, const uint32_t* pixels, size_t rowPixels, size_t columns, size_t rows) {
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) std::exit(1);
    std::fprintf(file, "P6 %zu %zu 255\n", columns, rows);
    for (size_t y = 0; y < rows; ++y) {
        for (size_t x = 0; x < columns; ++x)
            for (const int shift : {16, 8, 0}) std::fputc(static_cast<int>(pixels[y * rowPixels + x] >> shift & 255), file);
    }
    std::fclose(file);
}
std::string numbered(const char* what, int number) {
    char name[60];
    std::snprintf(name, sizeof name, "/%s-%03d.ppm", what, number);
    return name;
}

}  // namespace

// <folder> <a page of 1280 x 720 as a P6 file>
int main(int count, char** arguments) {
    if (count != 3) return 2;
    const std::string folder = arguments[1];
    startup::Mark mark(startup::mark_unit(height));
    const auto side = static_cast<size_t>(mark.size());
    Canvas canvas(width * height, 0xFF11151B);
    uint32_t* const box = canvas.data() + (height - side) / 2 * width + (width - side) / 2;

    // 12 moments: ten of the draw, two of the light.
    int number = 0;
    for (const double t : {0.1, 0.2, 0.3, 0.45, 0.6, 0.7, 0.8, 0.9, 1.0, 1.2, 1.6, 2.0}) {
        mark.draw(t, startup::light_at(t, {}), box, width);
        save(folder + numbered("moment", number++), box, width, side, side);
    }

    // An app that is ready after 2.4 s, 30 pictures a second, and its page.
    Canvas page(width * height);
    std::FILE* file = std::fopen(arguments[2], "rb");
    if (!file || std::fscanf(file, "P6 1280 720 255") != 0 || std::fgetc(file) == EOF) return 1;
    for (uint32_t& pixel : page) {
        pixel = 255;
        for (int i = 0; i < 3; ++i) pixel = pixel << 8 | static_cast<uint32_t>(std::fgetc(file) & 255);
    }
    std::fclose(file);
    number = 0;
    for (int i = 0; i <= 72; ++i) {
        const double t = i / 30.0;
        mark.draw(t, startup::light_at(t, {}), box, width);
        save(folder + numbered("frame", number++), canvas.data(), width, width, height);
    }
    Fade fade;
    fade.keep(canvas.data(), canvas.size());
    canvas = page;
    int64_t time = 0;
    fade.run(canvas.data(), [&] { return time; }, [&] {
        save(folder + numbered("frame", number++), canvas.data(), width, width, height);
        time += 33333;
        return true;
    });

    // What a picture costs here.
    const auto cost = [](const char* what, auto work) {
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 240; ++i) work(i);
        const std::chrono::duration<double, std::micro> took = std::chrono::steady_clock::now() - start;
        std::printf("%s: %.0f us\n", what, took.count() / 240);
    };
    cost("a picture of the draw", [&](int i) { mark.draw(i / 200.0, false, box, width); });
    cost("a picture with the light", [&](int i) { mark.draw(1.2 + i / 100.0, true, box, width); });
    cost("a picture of the fade", [&](int i) { mix_pictures(canvas.data(), page.data(), static_cast<uint32_t>(i), canvas.data(), canvas.size()); });
    cost("making the mark", [](int) { startup::Mark made(12); });
}
