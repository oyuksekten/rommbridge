// What psp/source/dns.cpp needs so that several threads can look names up at once. Without anything of the PSP, so that the PC
// tests cover it. RomMBridge's own.
#pragma once
#include "psp/dns_message.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <string>

namespace psp
{
    /// @brief One T for each thread that asks, because gethostbyname gives a pointer to its answer: with one for all of them a
    /// thread could connect to the address that another one asked for.
    template <typename T, int count> class PerThread
    {
        public:
            /// @param thread The thread's id, never 0. nullptr when more than count threads ask.
            /// @param gone Says of an id whether that thread has ended. Its place goes to another one when no place is free.
            template <typename Gone> T *of(int thread, Gone gone)
            {
                for (int i = 0; i < count; ++i)
                {
                    int owner = 0;
                    if (m_owners[i] == thread || m_owners[i].compare_exchange_strong(owner, thread)) { return &m_values[i]; }
                }
                for (int i = 0; i < count; ++i)
                {
                    int owner = m_owners[i];
                    if (gone(owner) && m_owners[i].compare_exchange_strong(owner, thread)) { return &m_values[i]; }
                }
                return nullptr;
            }

        private:
            std::array<std::atomic<int>, count> m_owners{};
            std::array<T, count> m_values{};
    };

    /// @brief When a lookup is to end: a stop for all threads, and one for the lookups of one thread.
    class LookupStop
    {
        public:
            void set(const std::atomic<bool> *stop) { m_all = stop; }
            void set_for(int thread, const std::atomic<bool> *stop)
            {
                if (!stop && m_thread != thread) { return; }
                m_thread = 0; // so that no other thread meets the new stop
                m_own    = stop;
                m_thread = stop ? thread : 0;
            }
            bool raised(int thread) const
            {
                const std::atomic<bool> *const all = m_all, *const own = m_thread == thread ? m_own.load() : nullptr;
                return (all && *all) || (own && *own);
            }

        private:
            std::atomic<const std::atomic<bool> *> m_all{}, m_own{};
            std::atomic<int> m_thread{};
    };

    /// @brief What the servers of a thread's last lookup said together. A name is missing when one of them said so and none
    /// knows it. One that stays silent counts for nothing.
    class DnsVerdict
    {
        public:
            void begin(const char *name) // curl calls it, so it may not throw
            {
                std::snprintf(m_name, sizeof(m_name), "%s", name);
                m_missing = m_exists = false;
            }
            void add(DnsName said)
            {
                m_missing |= said == DnsName::Missing;
                m_exists  |= said == DnsName::Exists;
            }
            bool missing(const std::string &name) const { return m_missing && !m_exists && name == m_name; }

        private:
            char m_name[256]{};
            bool m_missing = false;
            bool m_exists  = false;
    };

    /// @brief All servers of one lookup together get this long.
    constexpr int DNS_TOTAL_MS = 10000;

    /// @brief How long the next server is waited for, when the lookup has taken `elapsed` so far. 0: ask no other one.
    constexpr int dns_wait_ms(int elapsed, int one) { return std::clamp(DNS_TOTAL_MS - elapsed, 0, one); }
} // namespace psp
