// The random numbers for HTTPS keys: none are better than some that can be guessed.
#include "../check.hpp"

#include <array>
#include <cstdint>
#include <functional>

namespace {
std::function<unsigned()> firmware;
unsigned tick = 0;
}  // namespace

// The PC's C library has one of the same name.
#define PSP_ENTROPY_HOOKS
#define getentropy psp_getentropy
#include "../../shared/psp/source/entropy.cpp"
#undef getentropy

extern "C" unsigned int sctrlKernelRand(void) { return firmware(); }
extern "C" unsigned int sceKernelGetSystemTimeLow(void) { return tick += 977; }

namespace {

using Bytes = std::array<uint8_t, 32>;

// Different numbers, each followed by the next.
unsigned next_random() {
    static unsigned state = 1;
    return state = state * 1664525 + 1013904223;
}

}  // namespace

TEST(random_numbers_fill_all_and_nothing_more) {
    firmware = next_random;
    for (const size_t size : {0, 1, 3, 4, 5, 31}) {
        Bytes bytes = {};
        for (int i = 0; i < 40; ++i) {
            Bytes some = {};
            CHECK(psp_getentropy(some.data(), size) == 0);
            for (size_t at = 0; at < some.size(); ++at) bytes[at] |= some[at];
        }
        for (size_t at = 0; at < bytes.size(); ++at) CHECK((bytes[at] != 0) == (at < size));
    }
}

// What the PSP answers for a call that isn't there is always the same: an error (0x8002013A), or nothing.
TEST(without_the_firmwares_call_there_are_none) {
    for (const unsigned answer : {0x8002013Au, 0u, 0xFFFFFFFFu}) {
        firmware = [answer] { return answer; };
        for (const size_t size : {1, 4, 16, 32}) {
            Bytes bytes = {};
            CHECK(psp_getentropy(bytes.data(), size) == -1 && bytes == Bytes());
        }
    }
}

TEST(it_fails_also_when_the_numbers_stop_in_between) {
    int calls = 0;
    firmware = [&] { return ++calls < 5 ? next_random() : 7u; };
    Bytes bytes = {};
    CHECK(psp_getentropy(bytes.data(), bytes.size()) == -1 && bytes == Bytes());
}

// Two equal ones can come by chance.
TEST(the_same_number_twice_is_asked_again) {
    int calls = 0;
    firmware = [&] { return ++calls <= 2 ? 7u : next_random(); };
    Bytes bytes = {};
    CHECK(psp_getentropy(bytes.data(), bytes.size()) == 0 && calls == 10);
}

TEST_MAIN
