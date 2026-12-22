// std::mutex, which the PS3 compiler doesn't have. Use it with std::lock_guard.
#pragma once
#include <mutex>
#ifdef __PPU__
#include <stdexcept>
#include <sys/mutex.h>
#endif

namespace rb {

#ifdef __PPU__
class Lock {
public:
    Lock() {
        sys_mutex_attr_t attributes;
        sysMutexAttrInitialize(attributes);
        // Without it two threads could change the same data unnoticed.
        if (sysMutexCreate(&mutex_, &attributes) != 0) throw std::runtime_error("The PS3 could not create a mutex");
    }
    ~Lock() { sysMutexDestroy(mutex_); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    void lock() { sysMutexLock(mutex_, 0); }
    void unlock() { sysMutexUnlock(mutex_); }

private:
    sys_mutex_t mutex_ = 0;
};
#else
using Lock = std::mutex;
#endif

}  // namespace rb
