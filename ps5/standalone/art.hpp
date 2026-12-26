#pragma once
#include "session.hpp"
#include <algorithm>
#include <cstring>

// One network worker, one bounded arena per decode. A malformed or oversized
// picture must never exhaust the heap used by the menu and pairing dialogs.
namespace rb::art {
alignas(16) inline unsigned char scratch[8 * 1024 * 1024];
inline size_t used;
inline void* reserve(size_t bytes) {
    if (bytes > sizeof scratch - used) return nullptr;
    auto* data = scratch + used;
    used += (bytes + 15) & ~size_t(15);
    return data;
}
inline void* grow(void* old, size_t size, size_t requested) {
    void* fresh = reserve(requested);
    if (fresh && old) std::memcpy(fresh, old, std::min(size, requested));
    return fresh;
}
}
#define STBI_MALLOC(n) rb::art::reserve(n)
#define STBI_REALLOC_SIZED(p,old,n) rb::art::grow(p,old,n)
#define STBI_FREE(p) ((void)(p))
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_MAX_DIMENSIONS 1024
#define STBI_ASSERT(x) ((void)0)
#define STB_IMAGE_IMPLEMENTATION
#include "shared/stb/stb_image.h"

namespace rb::art {
struct Cover {
    int id = 0, width = 0, height = 0;
    unsigned char rgb[192 * 192 * 3];
    void decode(const unsigned char* data, int bytes) {
        used = 0;
        width = height = 0;
        int w, h, channels;
        if (!bytes || !stbi_info_from_memory(data, bytes, &w, &h, &channels) ||
            w < 1 || h < 1 || w > 1024 || h > 1024) return;
        used = 0;
        auto* src = stbi_load_from_memory(data, bytes, &w, &h, &channels, 3);
        if (!src) return;
        width = std::max(1, w * 192 / std::max(w, h));
        height = std::max(1, h * 192 / std::max(w, h));
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                std::memcpy(rgb + 3 * (y * width + x), src + 3 * (y * h / height * w + x * w / width), 3);
        stbi_image_free(src);
    }
};

struct Cache {
    Cover slots[16]{};
    unsigned char buffer[1024 * 1024];
    int slot = 0, game = 0, platform = 0;
    void clear() {
        for (auto& cover : slots) cover.id = 0;
    }
    const Cover* find(int id) const {
        for (const auto& cover : slots) if (id && cover.id == id) return &cover;
        return nullptr;
    }
    bool next(const tv::Panel& view) {
        if (view.kind == Kind::Game) {
            if (!view.artPlatform || !view.gameId || find(view.gameId)) return false;
            game = view.gameId;
            platform = view.artPlatform;
            slot = (slot + 1) % 16;
            slots[slot].id = 0;
            return true;
        }
        if (view.kind != Kind::Library || !view.grid || view.keyboard || view.sorting >= 0) return false;
        for (const auto& entry : view.cells) {
            if (!entry.artPlatform || find(entry.id)) continue;
            game = entry.id;
            platform = entry.artPlatform;
            do {
                slot = (slot + 1) % 16;
            } while (std::any_of(view.cells.begin(), view.cells.end(),
                     [&](const auto& visible) { return visible.id == slots[slot].id; }));
            slots[slot].id = 0;
            return true;
        }
        return false;
    }
    void fetch(tv::Session& session) {
        int count = session.cover(platform, game, buffer, sizeof buffer);
        slots[slot].decode(buffer, count);
    }
    // Only publish after the worker has finished. Cache failures until eviction too.
    void publish() { slots[slot].id = game; }
};
inline Cache cache;
}
