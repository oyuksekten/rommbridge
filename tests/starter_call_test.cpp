// The PS5 app's way to call libkernel so that the call comes back into the starter's code (ps5/test-app/starter_call.hpp).
#include "../ps5/test-app/starter_call.hpp"

#include <cstring>

#include "../ps5/launcher/starter_mark.h"
#include "../ps5/starter/mark.hpp"
#include "check.hpp"

static uint64_t cameFrom;
static unsigned gotKey;
static const void* gotValue;
static bool aligned;

// In place of libkernel's.
extern "C" __attribute__((noinline)) int __real_pthread_setspecific(unsigned key, const void* value) {
    cameFrom = reinterpret_cast<uint64_t>(__builtin_return_address(0));
    aligned = reinterpret_cast<uintptr_t>(__builtin_frame_address(0)) % 16 == 0;
    gotKey = key;
    gotValue = value;
    return 77;
}
void rb_app_returned() {}

// The starter's own return instruction, found as the helper finds it.
static uint64_t starter_return() {
    static rb_mark mark;
    rb_wait_at_mark(&mark, 1, 0);
    char note[64];
    CHECK(rb_write_note(note, sizeof note, 123, mark.after) > 0);
    return rb_read_note(note, 123);
}

TEST(the_starter_has_a_return_instruction_before_the_end_of_the_mark) {
    const uint64_t at = starter_return();
    CHECK(at != 0 && *reinterpret_cast<const unsigned char*>(at) == 0xc3);
}

TEST(a_call_comes_back_through_the_starter) {
    const uint64_t at = starter_return();
    rb::ps5::set_starter_return(at);
    const int value = 5;
    uint64_t sum = 0;
    for (unsigned key = 0; key < 1000; ++key) {
        cameFrom = 0;
        CHECK(__wrap_pthread_setspecific(key, &value) == 77);
        CHECK(cameFrom == at && gotKey == key && gotValue == &value && aligned);
        sum += key;
    }
    CHECK(sum == 499'500);
    rb::ps5::set_starter_return(0);
}

TEST(outside_the_starter_it_is_the_usual_call) {
    const int value = 5;
    CHECK(__wrap_pthread_setspecific(3, &value) == 77 && gotKey == 3 && gotValue == &value && cameFrom != starter_return());
}

TEST(a_note_is_only_for_its_process) {
    char note[64];
    CHECK(rb_write_note(note, sizeof note, 2169, 0x1083df77) > 0 && std::strcmp(note, "2169 1083df76\n") == 0);
    CHECK(rb_read_note(note, 2169) == 0x1083df76);
    CHECK(rb_read_note(note, 216) == 0 && rb_read_note(note, 21690) == 0);
    for (const char* wrong : {"", "2169", "2169 ", "2169 \n", "2169 xyz\n", "2169 1083df76", "2169 1083df76 1\n", " 2169 1083df76\n", "2169 0\n",
                              "2169 11083df76aaaaaaaa\n"})
        CHECK(rb_read_note(wrong, 2169) == 0);
    CHECK(rb_write_note(note, 5, 2169, 0x1083df77) < 0);
}

TEST_MAIN
