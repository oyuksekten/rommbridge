// Sleep, Wi-Fi and the queue together, on a made-up PSP with the real App.
#include "pilot.hpp"

#include "../short_memory.hpp"
#include "app_tools_psp.hpp"

namespace {

using Link = Radio::Link;

constexpr uint32_t switched = 0x80000000, falling = 0x00010000, resuming = 0x00020000, complete = 0x00040000, charging = 0x00001000;

struct Machine {
    Psp psp;
    Sensors sensors = {.now = 1000, .battery = 80};
    bool locked = true, asleep = false;
    bool pending = false;       // the switch was moved while it was locked
    bool refusesSleep = false;  // for example another program of the PSP
    bool airWorks = true;
    uint32_t wakeEvents = resuming | complete;
    int sleeps = 0, joins = 0, ticks = 0, awakes = 0;
    bool stickIsLeftAlone = false;
    int64_t joining = -1;
    bool goesOn = true;  // the queue works
    std::vector<std::string> done;
    Pilot pilot{{.join =
                     [this] {
                         CHECK(!asleep && joining < 0 && sensors.radio.link == Link::None);
                         ++joins;
                         joining = sensors.now;
                         sensors.radio.link = Link::Busy;
                         return true;
                     },
                 .leave =
                     [this] {
                         joining = -1;
                         sensors.radio.link = Link::None;
                     },
                 .stayAwake = [this] { ++ticks; },
                 .prepare =
                     [this] {
                         CHECK(psp.app->holding() && locked);  // all is saved
                         stickIsLeftAlone = true;
                     },
                 .lockSwitch =
                     [this](bool on) {
                         CHECK(locked != on);
                         locked = on;
                         if (!on && std::exchange(pending, false)) fall_asleep();
                     },
                 .sleep =
                     [this] {
                         CHECK(!locked && !asleep && stickIsLeftAlone);
                         if (!refusesSleep) fall_asleep();
                     },
                 .awake =
                     [this] {
                         CHECK(locked);
                         stickIsLeftAlone = false;
                         ++awakes;
                     }}};

    Machine() {
        psp.start();
        psp.app->rejoin_with([this] { pilot.wifi().rejoin([this] { step(); }); });
        pilot.wifi().chosen(true);
        pilot.set_app(psp.app.get());
    }
    void fall_asleep() {
        CHECK(stickIsLeftAlone);
        asleep = true;
        ++sleeps;
        sensors.powerEvents |= falling;
    }
    void move_switch() {
        if (locked) {
            pending = true;
            sensors.powerEvents |= switched;
        } else {
            fall_asleep();
        }
    }
    void wake(int64_t after = 3'600'000) {
        CHECK(asleep);
        asleep = false;
        sensors.now += after;
        sensors.radio.link = Link::None;
        joining = -1;
        sensors.powerEvents |= wakeEvents;
    }
    void step() {
        if (asleep) return;
        if (joining >= 0 && sensors.now - joining >= 7000) {
            sensors.radio.link = airWorks ? Link::Up : Link::None;
            joining = -1;
        }
        sensors.working = psp.view().working;
        const Sensors now = sensors;
        sensors.powerEvents = 0;
        pilot.step(now);
        if (goesOn && sensors.now % 1000 == 0 && !asleep) psp.download();
        sensors.now += 100;
    }
    void run(int64_t milliseconds) {
        for (const int64_t end = sensors.now + milliseconds; sensors.now < end && !asleep;) step();
    }
    bool online() { return pilot.wifi().online(); }
};

}  // namespace

TEST(the_app_hears_once_that_wifi_is_there) {
    Machine machine;
    machine.psp.site.nets[""] = rb::Net::Offline;
    machine.run(5000);
    machine.psp.settle();
    CHECK(!machine.online());
    machine.psp.site.nets.clear();
    machine.run(5000);
    machine.psp.settle();
    CHECK(machine.online() && machine.joins == 1 && machine.psp.view().tiles.size() == 3 && machine.ticks == 0);
}

TEST(the_switch_saves_first_then_sleeps_once) {
    for (const uint32_t events : {resuming | complete, resuming, resuming | complete | switched | charging}) {
        Machine machine;
        machine.wakeEvents = events;
        machine.run(9000);
        machine.goesOn = false;
        machine.psp.download_one("Alpha");
        machine.move_switch();
        machine.step();
        CHECK(machine.pilot.hurry() && machine.locked && machine.sleeps == 0);
        machine.goesOn = true;
        machine.run(3000);
        CHECK(machine.asleep && machine.sleeps == 1);
        const int joins = machine.joins;
        machine.wake();
        machine.step();
        CHECK(!machine.online());
        machine.run(3000);
        CHECK(machine.locked && !machine.stickIsLeftAlone && machine.awakes == 1 && !machine.pilot.hurry());
        machine.run(60'000);
        CHECK(machine.sleeps == 1 && machine.joins == joins + 1 && machine.online());
        machine.psp.settle();
        CHECK(machine.psp.holds("ms0:/ISO/Alpha.iso") && !machine.psp.view().working);

        machine.move_switch();  // and again
        machine.run(3000);
        CHECK(machine.sleeps == 2);
    }
}

TEST(sleeps_by_itself_after_the_last_game) {
    Machine machine;
    machine.run(9000);
    machine.psp.download_one("Alpha");
    machine.run(20'000);
    CHECK(!machine.psp.view().working && machine.ticks > 0);
    machine.run(300'000);
    CHECK(machine.asleep && machine.sleeps == 1);  // asked for, as nobody has moved the switch
    machine.wake();
    machine.run(3'600'000);
    CHECK(machine.sleeps == 1 && machine.locked && machine.online());
}

TEST(a_psp_that_does_not_fall_asleep) {
    Machine machine;
    machine.refusesSleep = true;
    machine.run(9000);
    machine.psp.download_one("Alpha");
    machine.run(20'000);
    machine.run(150'000);
    CHECK(machine.sleeps == 0 && machine.awakes == 1 && machine.locked && !machine.stickIsLeftAlone);
    machine.run(20'000);
    CHECK(machine.online() && !machine.pilot.hurry() && machine.awakes == 1);
}

TEST(woken_where_there_is_no_wifi) {
    Machine machine;
    machine.run(9000);
    machine.psp.download_one("Alpha");
    machine.move_switch();
    machine.run(3000);
    CHECK(machine.sleeps == 1);
    machine.airWorks = false;
    machine.wake();
    const int joins = machine.joins;
    machine.run(longestJoining - 5000);
    CHECK(machine.sleeps == 1 && machine.joins > joins + 5);
    machine.run(30'000);
    CHECK(machine.asleep && machine.sleeps == 2);
    machine.airWorks = true;
    machine.wake();
    machine.run(60'000);
    CHECK(machine.online() && machine.psp.holds("ms0:/ISO/Alpha.iso"));
}

// The Downloads thread leaves Wi-Fi and joins it again just as the player moves the switch.
TEST(the_switch_during_a_rejoin) {
    Machine machine;
    machine.run(9000);
    int64_t waited = 0;
    machine.pilot.wifi().rejoin([&] {
        if (waited == 2000) machine.move_switch();
        machine.goesOn = false;
        machine.step();
        waited += 100;
    });
    CHECK(waited == 2100 && !machine.asleep);
    machine.goesOn = true;
    machine.run(3000);
    CHECK(machine.sleeps == 1);
    machine.wake();
    machine.run(20'000);
    CHECK(machine.online());
    waited = 0;
    machine.pilot.wifi().rejoin([&] {
        machine.step();
        waited += 100;
    });
    CHECK(waited > 7000 && machine.online());  // not given up at once
}

// By its own timer, for example.
TEST(a_psp_that_slept_without_asking) {
    Machine machine;
    machine.run(9000);
    machine.sensors.now += 3'600'000;
    machine.sensors.radio.link = Link::None;
    machine.sensors.powerEvents = resuming | complete;
    machine.run(20'000);
    CHECK(machine.awakes == 1 && machine.locked && machine.online() && machine.joins == 2 && machine.sleeps == 0);
}

TEST(a_low_battery_holds_the_queue_and_does_not_sleep) {
    Machine machine;
    machine.run(9000);
    machine.goesOn = false;
    machine.psp.download_one("Alpha");
    machine.sensors.battery = 10;
    machine.goesOn = true;
    machine.run(20'000);
    CHECK(machine.psp.app->holding() && !machine.pilot.hurry() && machine.online() && machine.sleeps == 0);
    machine.sensors.charger = true;
    machine.run(20'000);
    CHECK(machine.psp.holds("ms0:/ISO/Alpha.iso"));
}

// The memory can run out in any step. The queue is held all the same, a step later.
TEST(a_hold_that_failed_is_said_again) {
    bool failed = true;
    for (int works = 0; failed; ++works) {
        CHECK(works < 2000);
        if (works >= 2000) return;
        Machine machine;
        machine.run(9000);
        machine.goesOn = false;
        machine.psp.download_one("Alpha");
        machine.sensors.battery = 10;
        try {
            const ShortMemory shortMemory(works);
            machine.step();
        } catch (const std::bad_alloc&) {
        }
        failed = ShortMemory::failed();
        machine.run(300);
        CHECK(machine.psp.app->holding() && machine.online());
        machine.sensors.charger = true;
        machine.run(300);
        CHECK(!machine.psp.app->holding());
    }
}

TEST(closing_waits_for_nothing) {
    Machine machine;
    machine.run(9000);
    machine.pilot.close();
    CHECK(machine.pilot.hurry());
    int waits = 0;
    machine.pilot.wifi().rejoin([&] { ++waits; });
    CHECK(waits == 0);
    const int joins = machine.joins;
    machine.sensors.radio.link = Link::None;
    machine.move_switch();
    machine.run(30'000);
    CHECK(machine.joins == joins && machine.sleeps == 0 && machine.locked);
}

TEST(before_the_app_is_there) {
    int joins = 0;
    Pilot pilot({.join = [&] { return ++joins > 1; }, .leave = [] {}, .stayAwake = [] {}, .prepare = [] {}, .lockSwitch = [](bool) {}, .sleep = [] {}, .awake = [] {}});
    pilot.wifi().chosen(true);
    Sensors sensors;
    for (; sensors.now < 10'000; sensors.now += 100) pilot.step(sensors);
    CHECK(joins == 2);  // the first one was refused
}

TEST_MAIN
