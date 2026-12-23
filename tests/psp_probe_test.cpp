#include "check.hpp"
#include "probe_steps.hpp"

using namespace probe;

TEST(token_from_a_file) {
    CHECK(token_from("abc_123") == "abc_123");
    CHECK(token_from("\xEF\xBB\xBF  abc_123 \r\n\r\n") == "abc_123");
    CHECK(!token_from(""));
    CHECK(!token_from(" \r\n"));
    CHECK(!token_from("two words"));
    CHECK(!token_from("two\nlines"));
    CHECK(!token_from(std::string(513, 'a')));
}

TEST(write_times) {
    WriteTimes times;
    CHECK(times.average() == 0 && times.speed() == 0);
    times.add(1000, 300000);
    times.add(1000, 100000);
    times.add(1000, 200000);
    CHECK(times.count() == 3 && times.slow_count() == 2);
    CHECK(times.shortest() == 100000 && times.longest() == 300000 && times.average() == 200000);
    CHECK(times.speed() == 5000);
}

TEST(menu_items) {
    Plan plan;
    CHECK(items_for(plan).size() == 3);
    plan.runs.resize(3);
    plan.runs[0].name = "Http";
    plan.runs[1].name = "D";
    plan.runs[1].kind = Kind::Covers;
    plan.runs[2].name = "Https";
    const auto list = items_for(plan);
    CHECK(list.size() == 7);
    CHECK(list[3].name == "Speed Http" && list[4].name == "Speed Https");
    CHECK(list[5].name == "Whole file Http" && list[6].name == "Whole file Https");
    size_t steps = 0;
    for (size_t i = 1; i < list.size(); ++i) steps += list[i].steps.size();
    CHECK(list[0].steps.size() == steps);
    for (const Step& step : list[4].steps) CHECK(step.run == 2);
    CHECK(list[6].steps[0].run == 2 && list[6].steps[0].write);
}

TEST_MAIN
