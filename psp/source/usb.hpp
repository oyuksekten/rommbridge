// Whether a PC may have the memory stick now: then the PSP must not write to it. The rule is SaveBridge's (shared/ORIGIN.md). The
// console's calls come from main, so that the PC tests cover it.
#pragma once
#include "rb/updates.hpp"

#include <atomic>

struct UsbAnswers {
    int state;    // sceUsbGetState
    int bus;      // sceUsbGetDrvState of the bus driver
    int storage;  // the same of the driver that gives the stick to a PC
};
// Below 0 each answer is an error's number.
inline rb::UsbNow usb_now(const UsbAnswers& usb) {
    constexpr int activated = 0x200, started = 1, stopped = 2;
    using rb::UsbNow;
    if (usb.storage == started) return UsbNow::On;
    if (usb.state >= 0) return (usb.state & activated) != 0 ? UsbNow::On : UsbNow::Off;
    return usb.bus == stopped ? UsbNow::Off : UsbNow::Unknown;  // nothing about USB runs without it
}

// For the log: the numbers, once, when they don't tell. Any thread may use it.
class UsbLog {
public:
    template <typename Log>
    rb::UsbNow note(const UsbAnswers& usb, const Log& log) {
        const rb::UsbNow now = usb_now(usb);
        if (now == rb::UsbNow::Unknown && !told_.exchange(true)) {
            log("USB isn't known, its state:", usb.state);
            log("USB isn't known, the bus driver:", usb.bus);
            log("USB isn't known, the driver of the stick:", usb.storage);
        }
        return now;
    }

private:
    std::atomic<bool> told_{false};
};
