#pragma once
#include <SDL2/SDL.h>
#include <atomic>
#include <cstdlib>
#include <cstring>

// SDL's PS5 software backend creates full-size display and window surfaces before
// the application texture. Keep these large allocations out of the small libc heap.
// SDL_SetMemoryFunctions is installed before any SDL API, for this test only.
namespace rb::sdl_memory {
constexpr size_t limit = 1920u * 1080 * 4 + 65536;
struct Slot {
    alignas(64) unsigned char bytes[limit];
    std::atomic<bool> used{false};
};
inline constinit Slot slots[4]{};

inline Slot* owner(void* ptr) {
    for (auto& s : slots) if (ptr == s.bytes) return &s;
    return nullptr;
}
inline void* allocate(size_t size) {
    if (size < 1024 * 1024) return std::malloc(size);
    if (size > limit) return nullptr;
    for (auto& s : slots) {
        bool unused = false;
        if (!s.used.compare_exchange_strong(unused, true)) continue;
        return s.bytes;
    }
    return nullptr;
}
inline void* zeroed(size_t n, size_t size) {
    if (size && n > SIZE_MAX / size) return nullptr;
    void* p = allocate(n * size);
    if (p) std::memset(p, 0, n * size);
    return p;
}
inline void release(void* ptr) {
    if (auto* s = owner(ptr)) s->used.store(false);
    else std::free(ptr);
}
inline void* resize(void* ptr, size_t size) {
    if (!ptr) return allocate(size);
    if (!size) { release(ptr); return nullptr; }
    if (owner(ptr)) {
        if (size > limit) return nullptr;
        return ptr;
    }
    // Preserve libc ownership for existing small blocks.
    return std::realloc(ptr, size);
}
inline bool install() {
    return SDL_SetMemoryFunctions(allocate, zeroed, resize, release) == 0;
}
}  // namespace rb::sdl_memory
