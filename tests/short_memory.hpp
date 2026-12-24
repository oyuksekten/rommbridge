// Lets the memory of this thread run out. Include it in one file of a test program: it replaces the global new and delete.
#pragma once
#include <cstddef>
#include <cstdlib>
#include <new>

class ShortMemory {
public:
    // The first `good` allocations of at least `size` bytes work, and all later ones fail until the object is gone.
    explicit ShortMemory(int good, std::size_t size = 0) {
        left_ = good;
        from_ = size;
        failed_ = false;
    }
    ~ShortMemory() { left_ = -1; }
    ShortMemory(const ShortMemory&) = delete;
    ShortMemory& operator=(const ShortMemory&) = delete;
    static bool failed() { return failed_; }  // of the last one, also after its end

    // While it exists, all allocations work: for what a test does in place of the console.
    class Enough {
    public:
        Enough() : before_(left_) { left_ = -1; }
        ~Enough() { left_ = before_; }
        Enough(const Enough&) = delete;
        Enough& operator=(const Enough&) = delete;

    private:
        const int before_;
    };

    static void* allocate(std::size_t size, std::size_t alignment = 0) {
        if (left_ >= 0 && size >= from_ && left_-- == 0) {
            left_ = 0;
            failed_ = true;
            return nullptr;
        }
        if (alignment > 0) return std::aligned_alloc(alignment, (size + alignment - 1) / alignment * alignment);
        return std::malloc(size > 0 ? size : 1);
    }

private:
    inline static thread_local int left_ = -1;  // -1: no limit
    inline static thread_local std::size_t from_ = 0;
    inline static thread_local bool failed_ = false;
};

// Not inlined, because the compiler warns when it sees free for memory from new.
[[gnu::noinline]] void* operator new(std::size_t size) {
    if (void* memory = ShortMemory::allocate(size)) return memory;
    throw std::bad_alloc();
}
[[gnu::noinline]] void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return ShortMemory::allocate(size); }
[[gnu::noinline]] void* operator new[](std::size_t size) { return operator new(size); }
[[gnu::noinline]] void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return ShortMemory::allocate(size); }
[[gnu::noinline]] void operator delete(void* memory) noexcept { std::free(memory); }
[[gnu::noinline]] void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
[[gnu::noinline]] void operator delete(void* memory, const std::nothrow_t&) noexcept { std::free(memory); }
[[gnu::noinline]] void operator delete[](void* memory) noexcept { std::free(memory); }
[[gnu::noinline]] void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }
[[gnu::noinline]] void operator delete[](void* memory, const std::nothrow_t&) noexcept { std::free(memory); }
[[gnu::noinline]] void* operator new(std::size_t size, std::align_val_t alignment) {
    if (void* memory = ShortMemory::allocate(size, static_cast<std::size_t>(alignment))) return memory;
    throw std::bad_alloc();
}
[[gnu::noinline]] void operator delete(void* memory, std::align_val_t) noexcept { std::free(memory); }
[[gnu::noinline]] void operator delete(void* memory, std::size_t, std::align_val_t) noexcept { std::free(memory); }
