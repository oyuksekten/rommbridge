// Force-included into every PS3 source: newlib 1.20 with GCC 13's libstdc++ has no std::snprintf or std::lround, and the single-threaded libstdc++
// has no std::mutex or std::thread. Reference counts are not atomic there either, so threads must not share a std::shared_ptr.
#pragma once
#include <cmath>
#include <cstdio>
#include <mutex>
#include <ppu-lv2.h>
#include <sys/mutex.h>
namespace std
{
    using ::snprintf;
    using ::lround;

    /// A std::mutex on lv2's mutex: FIFO, not recursive (what the host's std::mutex is). Static ones are never destroyed
    /// before the process exits, so a leaked one costs nothing.
    class mutex
    {
      public:
        mutex()
        {
            sys_mutex_attr_t attr;
            sysMutexAttrInitialize(attr);
            attr.attr_protocol  = SYS_MUTEX_PROTOCOL_FIFO;
            attr.attr_recursive = SYS_MUTEX_ATTR_NOT_RECURSIVE;
            sysMutexCreate(&m_id, &attr);
        }
        ~mutex() { sysMutexDestroy(m_id); }
        mutex(const mutex &)            = delete;
        mutex &operator=(const mutex &) = delete;
        void lock() { sysMutexLock(m_id, 0); }
        bool try_lock() { return sysMutexTryLock(m_id) == 0; }
        void unlock() { sysMutexUnlock(m_id); }

      private:
        sys_mutex_t m_id{};
    };
} // namespace std
