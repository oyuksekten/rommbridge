#include "check.hpp"

#include <psp/dns_threads.hpp>

#include <string>
#include <thread>
#include <vector>

namespace {

bool none(int) { return false; }

}  // namespace

TEST(each_thread_has_its_own_answer) {
    psp::PerThread<std::string, 3> answers;
    std::string* const first = answers.of(7, none);
    std::string* const second = answers.of(9, none);
    CHECK(first && second && first != second && answers.of(7, none) == first && answers.of(9, none) == second);
    CHECK(answers.of(11, none) && !answers.of(13, none) && answers.of(7, none) == first);
}

TEST(the_place_of_a_thread_that_has_ended) {
    psp::PerThread<std::string, 2> answers;
    std::string* const first = answers.of(7, none);
    std::string* const second = answers.of(9, none);
    const auto gone = [](int thread) { return thread == 9; };
    CHECK(answers.of(11, gone) == second && answers.of(7, gone) == first && !answers.of(13, none));
}

TEST(threads_that_ask_at_once) {
    for (int round = 0; round < 200; ++round) {
        psp::PerThread<int, 4> answers;
        std::atomic<int> ready{0}, wrong{0};
        std::vector<std::thread> threads;
        for (int id = 1; id <= 4; ++id)
            threads.emplace_back([&, id] {
                ++ready;
                while (ready < 4) {}
                for (int i = 0; i < 50; ++i) {
                    int* const mine = answers.of(id, none);
                    if (!mine) {
                        ++wrong;
                        return;
                    }
                    *mine = id;
                    std::this_thread::yield();
                    wrong += *mine != id;
                }
            });
        for (std::thread& thread : threads) thread.join();
        CHECK(wrong == 0);
    }
}

// Four servers that say nothing: the connection's two, a public one and the router.
TEST(all_servers_together_have_a_limit) {
    int elapsed = 0, asked = 0;
    while (const int wait = psp::dns_wait_ms(elapsed, 3000)) {
        elapsed += wait;
        ++asked;
    }
    CHECK(asked == 4 && elapsed == psp::DNS_TOTAL_MS);
    CHECK(psp::dns_wait_ms(12000, 3000) == 0 && psp::dns_wait_ms(0, 3000) == 3000);
}

TEST_MAIN
