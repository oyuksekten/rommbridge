// Draws every page as the PSP shows it, and one sheet with all of them at twice the size.  preview <folder>
#include "pages.hpp"
#include "shell.hpp"

namespace {

constexpr int scale = 2, across = 4, caption = 20;

std::string png_of(const std::vector<Pixel>& pixels, int line, int width, int height) {
    std::string rows;
    rows.reserve(static_cast<size_t>((width * 3 + 1) * height));
    for (int y = 0; y < height; ++y) {
        rows += '\0';
        for (int x = 0; x < width; ++x)
            for (const int shift : {0, 8, 16}) rows += static_cast<char>(pixels[static_cast<size_t>(y * line + x)] >> shift & 255);
    }
    return png(static_cast<uint32_t>(width), static_cast<uint32_t>(height), rows);
}
bool save(const std::string& path, const std::string& content) {
    std::ofstream file(path, std::ios::binary);
    file << content;
    return file.good();
}

}  // namespace

int main(int count, char** values) {
    if (count != 2) return 2;
    const std::string folder = std::string(values[1]) + "/";
    const std::vector<Shot> shots = all_shots();

    std::vector<Pixel> screen(screenLine * screenHeight), label(screenLine * screenHeight);
    const Shot* shot = nullptr;
    const auto file = [&](const std::string& name) {
        const auto found = shot->files.find(name);
        return found == shot->files.end() ? "" : found->second;
    };
    Decoder decoder(file);
    Shell shell(screen.data(), decoder, file);
    Fonts fonts;
    if (!shell.start(file_text("shared/fonts/IBMPlexSans-Regular.ttf"), file_text("shared/fonts/IBMPlexSans-SemiBold.ttf")) ||
        !fonts.start(file_text("shared/fonts/IBMPlexSans-Regular.ttf"), file_text("shared/fonts/IBMPlexSans-SemiBold.ttf")))
        return 1;
    shell.set_logo(file_text("ps3/assets/logo.png"));

    const int columnWidth = screenWidth * scale + 8, rowHeight = screenHeight * scale + caption + 8;
    const int width = columnWidth * across, height = rowHeight * ((static_cast<int>(shots.size()) + across - 1) / across);
    std::vector<Pixel> sheet(static_cast<size_t>(width * height), solid(0x808080));
    int64_t clock = 0;
    bool good = true;
    for (size_t i = 0; i < shots.size(); ++i) {
        shot = &shots[i];
        clock += 1200 - clock % 1200 + 800;  // three dots
        shell.draw(shot->view, shot->around, clock);
        for (int round = 0; round < 2; ++round) {
            do shell.draw(shot->view, shot->around, clock);
            while (decoder.work());
        }
        const std::string number = (i < 9 ? "0" : "") + std::to_string(i + 1);
        good &= save(folder + number + "-" + shot->name + ".png", png_of(screen, screenLine, screenWidth, screenHeight));

        Canvas canvas(label.data());
        canvas.fill({0, 0, screenWidth, caption}, solid(0x808080));
        fonts.draw(canvas, {4, 0, screenWidth, caption}, Style::Bold, solid(0), number + " " + shot->name, {0, 0, screenWidth, caption});
        const int left = static_cast<int>(i) % across * columnWidth, top = static_cast<int>(i) / across * rowHeight;
        for (int y = 0; y < caption; ++y)
            std::copy_n(label.data() + y * screenLine, screenWidth, sheet.data() + (top + y) * width + left);
        for (int y = 0; y < screenHeight * scale; ++y)
            for (int x = 0; x < screenWidth * scale; ++x)
                sheet[static_cast<size_t>((top + caption + y) * width + left + x)] = screen[static_cast<size_t>(y / scale * screenLine + x / scale)];
    }
    good &= save(folder + "all.png", png_of(sheet, width, width, height));
    std::printf("%d pages%s\n", static_cast<int>(shots.size()), good && !check::failed ? "" : ", and something went wrong");
    return good && !check::failed ? 0 : 1;
}
