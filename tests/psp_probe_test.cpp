#include "check.hpp"
#include "probe_steps.hpp"

#include <cstring>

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

TEST(plan_with_the_newer_tests) {
    const std::string run =
        R"({"name":"Http","url":"http://pc.test:8000/f","size":5,"sha1":"0123456789abcdef0123456789abcdef01234567"})";
    const std::string covers = R"({"name":"D","kind":"covers","urls":["http://pc.test/1.png"]})";
    const auto names = [](const std::string& more, const std::string& runs) {
        const auto plan = parse_plan("{" + more + "\"runs\":[" + runs + "]}");
        std::vector<std::string> result;
        if (!plan) return result;
        for (const Item& item : items_for(*plan)) result.push_back(item.name);
        return result;
    };
    using Names = std::vector<std::string>;
    const std::string all = R"("screen":60,"cover":true,"announce":true,)";
    const Names old = {"Everything", "Memory", "Stick", "Speed Http", "Whole file Http"};
    CHECK(names("", run) == old);
    CHECK(names(R"("cover":false,"announce":false,)", run) == old);
    CHECK(names(all, covers + "," + run) == Names({"Everything", "Memory", "Stick", "Speed Http", "Whole file Http", "Cover",
                                                    "Screen off", "No announce", "Announce"}));
    // Without a file to download only the cover is left.
    CHECK(names(all, covers) == Names({"Everything", "Memory", "Stick", "Cover"}));

    const auto plan = parse_plan("{" + all + "\"runs\":[" + covers + "," + run + "]}");
    CHECK(plan.has_value());
    if (!plan) return;
    const auto list = items_for(*plan);
    CHECK(list.size() == 9);
    if (list.size() != 9) return;
    CHECK(list[5].steps.size() == 1 && list[5].steps[0].work == Work::Cover);
    CHECK(list[6].steps.size() == 1 && list[6].steps[0].work == Work::Screen);
    CHECK(list[6].steps[0].run == 1 && list[6].steps[0].minutes == 60);
    CHECK(list[7].steps.size() == 1 && list[7].steps[0].work == Work::Announce && !list[7].steps[0].announce);
    CHECK(list[8].steps.size() == 1 && list[8].steps[0].work == Work::Announce && list[8].steps[0].announce);
    CHECK(list[7].steps[0].run == 1 && list[7].steps[0].minutes == 20 && list[8].steps[0].minutes == 20);
    // Everything has the cover, and none of the long ones.
    const auto has = [&](Work work) {
        return std::ranges::any_of(list[0].steps, [&](const Step& step) { return step.work == work; });
    };
    CHECK(has(Work::Cover) && has(Work::Full) && !has(Work::Screen) && !has(Work::Announce));

    for (const char* wrong : {R"("screen":0,)", R"("screen":601,)", R"("screen":-5,)", R"("screen":true,)", R"("screen":"60",)",
                              R"("cover":1,)", R"("announce":"yes",)"})
        CHECK(!parse_plan(std::string("{") + wrong + "\"runs\":[" + run + "]}"));
}

TEST(host_of_an_address) {
    CHECK(host_of("http://10.0.0.2:8000/test.bin") == "10.0.0.2");
    CHECK(host_of("https://romm.test/a:b/c") == "romm.test");
    CHECK(host_of("nope").empty());
}

TEST(silences) {
    constexpr int64_t second = 1000000;
    Silences silences;
    silences.joining();
    silences.begin(100 * second);
    CHECK(!silences.data(101 * second));
    CHECK(!silences.data(121 * second - 1));
    const auto first = silences.data(141 * second);
    CHECK(first && first->from == 121 * second - 1 && first->length == 20 * second + 1 && !first->joined);
    // Joining again during a short pause says nothing about a later silence.
    silences.joining();
    CHECK(!silences.data(142 * second));
    CHECK(!silences.data(162 * second - 1));
    silences.joining();
    const auto second_one = silences.data(200 * second);
    CHECK(second_one && second_one->joined);
    CHECK(silences.count() == 2 && silences.joined_count() == 1);
    CHECK(silences.longest() == 38 * second + 1 && silences.total() == 58 * second + 2);
}

namespace {

// A module's exports as they lie in the PSP's memory.
struct Memory {
    static constexpr uint32_t base = 0x88010000, text = base, textSize = 0x800;
    std::vector<unsigned char> bytes = std::vector<unsigned char>(0x1000);

    void word(uint32_t at, uint32_t value) { memcpy(&bytes[at], &value, 4); }
    void entry(uint32_t at, uint32_t name, uint8_t words, uint16_t functions, uint8_t variables, uint32_t table) {
        word(at, name ? base + name : 0);
        word(at + 4, 0x00010011);
        bytes[at + 8] = words;
        bytes[at + 9] = variables;
        memcpy(&bytes[at + 10], &functions, 2);
        word(at + 12, base + table);
    }
    Memory() {
        entry(0x100, 0, 4, 1, 1, 0x200);
        entry(0x110, 0x300, 5, 1, 0, 0x220);
        entry(0x124, 0x320, 4, 2, 1, 0x240);
        memcpy(&bytes[0x300], "sceDisplay", 11);
        memcpy(&bytes[0x320], "sceDisplay_driver", 18);
        word(0x220, 0x33B620AF);  // the same number in another library
        word(0x224, base + 0x10);
        word(0x240, 0x11111111);
        word(0x244, 0x33B620AF);
        word(0x248, 0x22222222);  // a variable
        word(0x24c, base + 0x20);
        word(0x250, base + 0x30);
        word(0x254, base + 0x40);
    }
    std::expected<uint32_t, std::string> find(uint32_t number, uint32_t top = base + 0x100, uint32_t size = 52) const {
        const auto read = [&](uint32_t from, void* into, size_t count) {
            if (from < base || from - base + count > bytes.size()) return false;
            memcpy(into, &bytes[from - base], count);
            return true;
        };
        const uint32_t numbers[] = {0x681EE6A7, number};
        return find_export(read, top, size, "sceDisplay_driver", numbers, text, textSize);
    }
};

}  // namespace

TEST(export_found) {
    const Memory memory;
    CHECK(memory.find(0x33B620AF) == Memory::base + 0x30);
    CHECK(memory.find(0x11111111) == Memory::base + 0x20);
}

TEST(export_not_found) {
    const Memory memory;
    CHECK(!memory.find(0x12345678));
    CHECK(!memory.find(0x22222222));                          // not a function
    CHECK(!memory.find(0x33B620AF, Memory::base + 0x100, 36));  // the library is not in the list
}

TEST(export_table_not_as_expected) {
    const auto refused = [](auto change) {
        Memory memory;
        change(memory);
        return !memory.find(0x33B620AF);
    };
    CHECK(!refused([](Memory&) {}));
    CHECK(refused([](Memory& m) { m.bytes[0x108] = 0; }));                        // would never end
    CHECK(refused([](Memory& m) { m.bytes[0x108] = 200; }));                      // longer than the list
    CHECK(refused([](Memory& m) { m.word(0x124, 0x08900000); }));                 // a name in user memory
    CHECK(refused([](Memory& m) { m.word(0x130, 0x00000000); }));                 // no table
    CHECK(refused([](Memory& m) { m.word(0x130, Memory::base + 0x242); }));       // a table at an odd place
    CHECK(refused([](Memory& m) { m.word(0x130, 0x887ffff8); }));                 // a table over the end of the memory
    CHECK(refused([](Memory& m) { m.word(0x130, 0x88700000); }));                 // cannot be read
    CHECK(refused([](Memory& m) { m.bytes[0x12e] = m.bytes[0x12f] = 0xff; }));    // too many functions
    CHECK(refused([](Memory& m) { m.word(0x250, 0); }));                          // no function
    CHECK(refused([](Memory& m) { m.word(0x250, Memory::base + 0x32); }));        // not at an instruction
    CHECK(refused([](Memory& m) { m.word(0x250, Memory::base + 0x800); }));       // not in the module's code
    const Memory memory;
    CHECK(!memory.find(0x33B620AF, 0x08800000));
    CHECK(!memory.find(0x33B620AF, Memory::base + 0x102));
    CHECK(!memory.find(0x33B620AF, Memory::base + 0x100, 0));
    CHECK(!memory.find(0x33B620AF, Memory::base + 0x100, 0x10000));
}

TEST_MAIN
