// std::mutex, which the PS3 compiler doesn't have. Use it with std::lock_guard.
#pragma once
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
        sysMutexCreate(&mutex_, &attributes);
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
