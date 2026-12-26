// Layout from ps5-native-app-boilerplate 1b8dc01 examples/self-update/src/main.cpp.
// Copyright (C) 2026 BlackBearReloaded, GPL-3.0-or-later.
#pragma once
#include "buttons.hpp"

namespace rb::preview {
struct PadSample {
    uint32_t buttons;
    uint8_t sticksAndTriggers[6];
    uint8_t reserved0[66];
    int32_t connected;
    uint64_t microseconds;
    uint8_t reserved1[32];
};
static_assert(sizeof(PadSample) == 120);
}

extern "C" {
int sceUserServiceInitialize(const void*);
int sceUserServiceGetInitialUser(int*);
int scePadInit(void);
int scePadOpen(int, int, int, const void*);
int scePadRead(int, rb::preview::PadSample*, int);
int scePadClose(int);
}

namespace rb::preview {
class Pad {
public:
    enum class State { Closed, Opening, Ready, System, Disconnected, ReadError, CloseError };

    bool open() const { return handle_ >= 0; }
    State state() const { return state_; }
    unsigned handoffs() const { return handoffs_; }
    bool interrupted() const { return interrupted_; }

    // Called only from the frame callback. Never open a second handle after a failed close.
    bool release() {
        if (!open()) return true;
        buttons_.reset();
        if (scePadClose(handle_) != 0) {
            state_ = State::CloseError;
            return false;
        }
        state_ = State::Closed;
        handle_ = -1;
        nextTry_ = timestamp_ = 0;
        return true;
    }

    const Button* poll(uint64_t now) {
        interrupted_ = false;
        if (!open()) {
            if (now < nextTry_) return nullptr;
            nextTry_ = now + 1'000'000;
            state_ = State::Opening;
            int user = 0;
            if (sceUserServiceGetInitialUser(&user) != 0) return nullptr;
            handle_ = scePadOpen(user, 0, 0, nullptr);
            if (!open()) return nullptr;
            buttons_.reset();
        }
        const int count = scePadRead(handle_, samples_, capacity);
        if (!count) return nullptr;
        if (count < 0 || count > capacity) {
            state_ = State::ReadError;
            buttons_.reset();
            timestamp_ = 0;
            return nullptr;
        }

        // Never replay a backlog of actions across screens. A focus or connection
        // transition anywhere in this batch also invalidates the previous held keys.
        const PadSample* newest = nullptr;
        bool systemSeen = false;
        for (int i = 0; i < count; ++i) {
            const auto& sample = samples_[i];
            if (sample.microseconds && sample.microseconds <= timestamp_) continue;
            if (!newest || sample.microseconds >= newest->microseconds) newest = &sample;
            if (sample.buttons & systemMask) systemSeen = true;
            if (!sample.connected || systemSeen) interrupted_ = true;
        }
        if (!newest) return nullptr;
        if (newest->microseconds) timestamp_ = newest->microseconds;
        if (interrupted_) buttons_.reset();
        if (systemSeen && state_ != State::System) ++handoffs_;
        if (newest->buttons & systemMask) {
            state_ = State::System;
            return nullptr;
        }
        if (!newest->connected) {
            state_ = State::Disconnected;
            timestamp_ = 0;
            return nullptr;
        }
        state_ = State::Ready;
        return buttons_.read(newest->buttons);
    }

private:
    static constexpr int capacity = 64;
    PadSample samples_[capacity]{};
    Buttons buttons_;
    int handle_ = -1;
    State state_ = State::Closed;
    unsigned handoffs_ = 0;
    bool interrupted_ = false;
    uint64_t nextTry_ = 0, timestamp_ = 0;
};
}  // namespace rb::preview
