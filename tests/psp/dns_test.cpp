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

// The Jobs thread's ends when Play wants that thread, and nobody else's does.
TEST(a_thread_can_have_a_stop_of_its_own) {
    psp::LookupStop stop;
    std::atomic<bool> all = false, own = false;
    CHECK(!stop.raised(7));
    stop.set(&all);
    stop.set_for(7, &own);
    CHECK(!stop.raised(7) && !stop.raised(9));
    own = true;
    CHECK(stop.raised(7) && !stop.raised(9));
    stop.set_for(9, nullptr);  // one that has none
    CHECK(stop.raised(7));
    stop.set_for(7, nullptr);
    CHECK(!stop.raised(7) && !stop.raised(9));
    all = true;
    CHECK(stop.raised(7) && stop.raised(9));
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

// The first bytes of an answer: its id, the flags with the code, one question, and no records.
TEST(what_an_answer_says_of_the_name) {
    using psp::DnsName;
    const auto says = [](int flags, int id = 7, size_t size = 12) {
        const std::vector<uint8_t> bytes = {0, static_cast<uint8_t>(id), static_cast<uint8_t>(flags >> 8), static_cast<uint8_t>(flags), 0, 0, 0, 0, 0, 0, 0, 0};
        return psp::dns_name_state(bytes.data(), size, 7);
    };
    CHECK(says(0x8183) == DnsName::Missing && says(0x8180) == DnsName::Exists);
    for (const int code : {1, 2, 4, 5}) CHECK(says(0x8180 + code) == DnsName::Nothing);
    CHECK(says(0x0103) == DnsName::Nothing);  // a question
    CHECK(says(0x8183, 8) == DnsName::Nothing && says(0x8183, 7, 11) == DnsName::Nothing && psp::dns_name_state(nullptr, 0, 7) == DnsName::Nothing);
}

TEST(a_name_is_missing_only_after_a_clear_answer) {
    using psp::DnsName;
    const auto missing = [](std::initializer_list<DnsName> answers) {
        psp::DnsVerdict verdict;
        verdict.begin("before.example.com");
        verdict.add(DnsName::Missing);
        verdict.begin("rom.example.com");
        for (const DnsName one : answers) verdict.add(one);
        CHECK(!verdict.missing("before.example.com") && !verdict.missing(""));
        return verdict.missing("rom.example.com");
    };
    CHECK(!missing({}) && !missing({DnsName::Nothing, DnsName::Nothing}));
    CHECK(missing({DnsName::Missing}) && missing({DnsName::Nothing, DnsName::Missing}) && missing({DnsName::Missing, DnsName::Nothing}));
    CHECK(!missing({DnsName::Missing, DnsName::Exists}) && !missing({DnsName::Exists, DnsName::Missing}));
}

TEST_MAIN
