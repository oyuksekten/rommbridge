// The smallest test helper that works: TEST(name) { CHECK(...); } and one TEST_MAIN per program.
#pragma once
#include <chrono>
#include <cstdio>
#include <exception>
#include <vector>

namespace check {
struct Test {
    const char* name;
    void (*body)();
};
inline std::vector<Test> tests;
inline bool failed;

struct Register {
    Register(const char* name, void (*body)()) { tests.push_back({name, body}); }
};

inline void that(bool ok, const char* text, const char* file, int line) {
    if (ok) return;
    failed = true;
    std::printf("  %s:%d: not true: %s\n", file, line, text);
}

inline int run_all() {
    int failures = 0;
    for (const Test& test : tests) {
        failed = false;
        const auto start = std::chrono::steady_clock::now();
        try {
            test.body();
        } catch (const std::exception& error) {
            failed = true;
            std::printf("  threw: %s\n", error.what());
        }
        const auto time = std::chrono::steady_clock::now() - start;
        std::printf("%s %s (%lld ms)\n", failed ? "FAIL" : "ok  ", test.name,
                    static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(time).count()));
        failures += failed;
    }
    return failures || tests.empty() ? 1 : 0;
}
}  // namespace check

#define TEST(name)                                          \
    static void test_##name();                              \
    static const check::Register register_##name(#name, test_##name); \
    static void test_##name()
#define CHECK(...) check::that(static_cast<bool>(__VA_ARGS__), #__VA_ARGS__, __FILE__, __LINE__)
#define TEST_MAIN \
    int main() { return check::run_all(); }
