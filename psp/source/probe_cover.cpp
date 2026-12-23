#include "probe_cover.hpp"

#include <pspkernel.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace {

// Each block starts with its size, so that the sum of all of them is known.
constexpr size_t headSize = 16;
size_t held = 0, most = 0;

void counted_free(void* data) {
    if (!data) return;
    char* block = static_cast<char*>(data) - headSize;
    size_t size;
    memcpy(&size, block, sizeof size);
    held -= size;
    free(block);
}
void* counted_malloc(size_t size) {
    char* block = static_cast<char*>(malloc(size + headSize));
    if (!block) return nullptr;
    memcpy(block, &size, sizeof size);
    held += size;
    most = std::max(most, held);
    return block + headSize;
}
void* counted_realloc(void* old, size_t oldSize, size_t size) {
    void* data = counted_malloc(size);
    if (!data) return nullptr;
    if (old) memcpy(data, old, std::min(oldSize, size));
    counted_free(old);
    return data;
}

}  // namespace

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STBI_MALLOC(size) counted_malloc(size)
#define STBI_REALLOC_SIZED(old, oldSize, size) counted_realloc(old, oldSize, size)
#define STBI_FREE(data) counted_free(data)
#include <stb_image.h>

CoverCost measure_cover(std::string_view file, int width, int height) {
    const auto now = [] { return static_cast<int64_t>(sceKernelGetSystemTimeWide()); };
    CoverCost cost;
    held = most = 0;
    int channels = 0;
    const int64_t start = now();
    const std::unique_ptr<unsigned char, void (*)(void*)> pixels(
        stbi_load_from_memory(reinterpret_cast<const unsigned char*>(file.data()), static_cast<int>(file.size()), &cost.width,
                              &cost.height, &channels, 3),
        counted_free);
    const int64_t decoded = now();
    cost.decoding = decoded - start;
    cost.most = most;
    if (!pixels) {
        cost.error = stbi_failure_reason();
        return cost;
    }
    if (cost.width < width || cost.height < height) {
        cost.error = "the picture is too small";
        return cost;
    }

    // Averages the pixels that fall together, as the PS3 app does.
    std::vector<uint32_t> small;
    small.reserve(static_cast<size_t>(width) * static_cast<size_t>(height));
    for (int y = 0; y < height; ++y) {
        const int y0 = y * cost.height / height, y1 = (y + 1) * cost.height / height;
        for (int x = 0; x < width; ++x) {
            const int x0 = x * cost.width / width, x1 = (x + 1) * cost.width / width;
            uint32_t red = 0, green = 0, blue = 0;
            for (int row = y0; row < y1; ++row) {
                const unsigned char* pixel = pixels.get() + static_cast<ptrdiff_t>(row * cost.width + x0) * 3;
                for (int column = x0; column < x1; ++column, pixel += 3) {
                    red += pixel[0];
                    green += pixel[1];
                    blue += pixel[2];
                }
            }
            const auto count = static_cast<uint32_t>((x1 - x0) * (y1 - y0));
            small.push_back(0xff000000 | (blue / count) << 16 | (green / count) << 8 | red / count);
        }
    }
    // Or the compiler may leave the work out.
    const volatile uint32_t last = small.back();
    (void)last;
    cost.scaling = now() - decoded;
    return cost;
}
