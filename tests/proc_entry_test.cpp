// The PS5 SDK keeps the kernel's address of each process that it was asked for, also when the process has ended and its number belongs to
// another. ps5/launcher/proc_entry.c takes care of that. Here is the SDK's kernel_get_proc (v0.50, crt/kernel.c) with a kernel of the test's.
#include "../ps5/launcher/proc_entry.h"

#include <cstring>
#include <map>

#include "check.hpp"

static std::map<long, int> kernel;  // the address of each process, and its number
static int walks;
static bool readable = true;
static int endsWhileFound = 0;  // the number of the process that has the address by the time it is read

extern "C" {
rb_proc_entry proc_cache[RB_PROC_ENTRIES];
extern const long KERNEL_OFFSET_PROC_P_PID;
const long KERNEL_OFFSET_PROC_P_PID = 0xbc;

long kernel_get_proc(int pid) {
    static int next = -1;
    for (const rb_proc_entry& entry : proc_cache)
        if (entry.pid == pid) return static_cast<long>(entry.address);
    ++walks;
    for (const auto& [address, owner] : kernel) {
        if (owner != pid) continue;
        next = (next + 1) % RB_PROC_ENTRIES;
        proc_cache[next] = {pid, static_cast<unsigned long>(address)};
        return address;
    }
    return 0;
}

int kernel_copyout(long address, void* to, size_t size) {
    const auto found = kernel.find(address - KERNEL_OFFSET_PROC_P_PID);
    if (!readable || found == kernel.end() || size != sizeof found->second) return -1;
    std::memcpy(to, endsWhileFound ? &endsWhileFound : &found->second, size);
    return 0;
}
}

static void begin() {
    kernel = {{0x1000, 50}, {0x2000, 51}};
    std::memset(proc_cache, 0, sizeof proc_cache);
    walks = 0;
    readable = true;
    endsWhileFound = 0;
}

TEST(a_process_is_found) {
    begin();
    CHECK(rb_find_process(50) == 0 && kernel_get_proc(50) == 0x1000);
    CHECK(rb_find_process(52) != 0);  // there is none
}

TEST(an_old_address_is_dropped) {
    begin();
    kernel_get_proc(50);
    kernel_get_proc(51);
    // 50 ends. Another process gets its address, and a new one its number.
    kernel = {{0x1000, 99}, {0x2000, 51}, {0x3000, 50}};
    CHECK(kernel_get_proc(50) == 0x1000);  // what the SDK does by itself
    CHECK(rb_find_process(50) == 0);
    CHECK(kernel_get_proc(50) == 0x3000);
    walks = 0;
    CHECK(kernel_get_proc(51) == 0x2000 && walks == 0);  // the others stay
}

TEST(every_entry_of_the_process_is_dropped) {
    begin();
    for (rb_proc_entry& entry : proc_cache) entry = {50, 0x7000};
    CHECK(rb_find_process(50) == 0 && kernel_get_proc(50) == 0x1000);
}

TEST(a_process_that_cannot_be_read_is_refused) {
    begin();
    readable = false;
    CHECK(rb_find_process(50) != 0);
}

TEST(an_address_with_another_process_is_refused) {
    begin();
    endsWhileFound = 99;
    CHECK(rb_find_process(50) != 0);
}

TEST(only_real_numbers_are_looked_for) {
    begin();
    kernel[0x4000] = 0;
    CHECK(rb_find_process(0) != 0 && rb_find_process(-1) != 0 && walks == 0);  // the SDK takes them for the caller itself
}

TEST_MAIN
