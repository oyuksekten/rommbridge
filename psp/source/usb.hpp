// Whether a PC may have the memory stick now: then the PSP must not write to it. The rule is SaveBridge's (shared/ORIGIN.md). The
// console's calls come from main, so that the PC tests cover it.
#pragma once

struct UsbAnswers {
    int state;    // sceUsbGetState
    int bus;      // sceUsbGetDrvState of the bus driver
    int storage;  // the same of the driver that gives the stick to a PC
};
// True also when the answers don't tell. Below 0 each of them is an error's number.
inline bool usb_may_be_on(const UsbAnswers& usb) {
    constexpr int activated = 0x200, started = 1, stopped = 2;
    if (usb.storage == started) return true;
    if (usb.state >= 0) return (usb.state & activated) != 0;
    return usb.bus != stopped;  // nothing about USB runs without it
}
