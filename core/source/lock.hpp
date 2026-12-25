// std::mutex, which the PS3 compiler doesn't have, and on the PSP a semaphore. Use it with std::lock_guard, and only when ready().
#pragma once
#include <atomic>
#include <cstdlib>
#include <mutex>
#ifdef __PPU__
#include <sys/mutex.h>
#elif defined(__psp__)
#include <pspthreadman.h>
#endif

namespace rb {

#ifdef __PPU__
class Lock {
public:
    Lock() {
        sys_mutex_attr_t attributes;
        sysMutexAttrInitialize(attributes);
        ready_ = sysMutexCreate(&mutex_, &attributes) == 0;
    }
    ~Lock() {
        if (ready_) sysMutexDestroy(mutex_);
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    // False when the PS3 could not create it: then it protects nothing.
    bool ready() const { return ready_; }
    void lock() { sysMutexLock(mutex_, 0); }
    void unlock() { sysMutexUnlock(mutex_); }

private:
    sys_mutex_t mutex_ = 0;
    bool ready_ = false;
};
#elif defined(__psp__)
class Lock {
public:
    Lock() : semaphore_(sceKernelCreateSema("rb::Lock", 0, 1, 1, nullptr)) {}
    ~Lock() {
        if (ready()) sceKernelDeleteSema(semaphore_);
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    // False when the PSP could not create it: then it protects nothing.
    bool ready() const { return semaphore_ >= 0; }
    void lock() { sceKernelWaitSema(semaphore_, 1, nullptr); }
    void unlock() { sceKernelSignalSema(semaphore_, 1); }

private:
    const SceUID semaphore_;
};
#else
class Lock {
public:
    inline static bool failForTest = false;  // for the locks created while it is set
    inline static std::atomic<int> takenForTest = 0;

    bool ready() const { return ready_; }
    void lock() {
        if (!ready_) std::abort();
        mutex_.lock();
        ++takenForTest;
    }
    void unlock() { mutex_.unlock(); }

private:
    std::mutex mutex_;
    const bool ready_ = !failForTest;
};
#endif

}  // namespace rb
