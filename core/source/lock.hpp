// std::mutex, which the PS3 compiler doesn't have. Use it with std::lock_guard, and only when ready().
#pragma once
#include <cstdlib>
#include <mutex>
#ifdef __PPU__
#include <sys/mutex.h>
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
#else
class Lock {
public:
    inline static bool failForTest = false;  // for the locks created while it is set

    bool ready() const { return ready_; }
    void lock() {
        if (!ready_) std::abort();
        mutex_.lock();
    }
    void unlock() { mutex_.unlock(); }

private:
    std::mutex mutex_;
    const bool ready_ = !failForTest;
};
#endif

}  // namespace rb
