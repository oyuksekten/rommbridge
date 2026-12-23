// The PS3 system keyboard (the OSK, sysutil/osk.h), shown over the app's frames. No PSL1GHT type here. Defined in
// keyboard.cpp. Main thread only: the OSK's events arrive through the app's sysutil callback, which runs inside
// sysUtilCheckCallback and forwards them to on_sysutil.
#pragma once

#include "ps/keyboard_text.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ps3
{
    class Keyboard
    {
    public:
        /// False when it is already open or the OSK won't start (the memory container, or oskLoadAsync, failed; the log says why).
        /// The OSK has no title bar: `title` is its message line above the field.
        bool open(std::string_view title, std::string_view text, size_t maxLength);
        bool is_open() const { return m_open; }
        /// Once a frame while open. Open until the OSK has unloaded, then Entered (text() holds it) or Cancelled; Failed when it
        /// unloaded without ever loading, or when a step took longer than 5 s (no LOADED after open, no UNLOADED after the input
        /// ended): the OSK is then aborted and the keyboard closed.
        ps::Typed poll();
        /// Closes an open OSK whose text is no longer wanted. Call poll until it isn't open; the keyboard can open again then.
        /// It waits for the OSK to have loaded, so call it each frame.
        void close();
        /// Aborts an open OSK (the app is leaving) and marks the keyboard closed.
        void abort();
        const std::string &text() const { return m_text; }
        /// A sysutil event (SYSUTIL_OSK_*); other statuses are ignored.
        void on_sysutil(uint64_t status);
        /// Where the "keyboard: ..." lines go (the app's boot.txt); stdout when none is set. Numbers and step names only.
        static void set_log(void (*log)(const char *line));

    private:
        enum class Outcome { None, Entered, Cancelled };

        void finish_container();
        void wait_for(int seconds);

        bool m_open      = false;
        bool m_abandoned = false;
        bool m_loaded    = false;
        bool m_closing   = false;
        bool m_unloading = false;
        bool m_unloaded  = false;
        std::chrono::steady_clock::time_point m_deadline{};
        uint32_t m_container = 0;
        size_t m_max     = 0;
        Outcome m_outcome = Outcome::None;
        std::u16string m_message{};
        std::u16string m_start{};
        std::u16string m_buffer{};
        std::string m_text{};
    };
} // namespace ps3
