// The PS3 system keyboard: the OSK (sysutil/osk.h) over a 4 MiB memory container. Events come through the app's sysutil callback.
#include "keyboard.hpp"

#include <cstdio>
#include <sys/memory.h>
#include <sysutil/osk.h>
#include <sysutil/sysutil.h>

namespace ps3
{
    namespace
    {
        constexpr size_t CONTAINER_BYTES = 4 * 1024 * 1024;
        /// How long the OSK may take to load, or to unload once the input ended.
        constexpr int STEP_SECONDS = 5;

        void (*s_log)(const char *line) = nullptr;

        /// oskUnloadAsync's answer: written by the OSK while it unloads, read at SYSUTIL_OSK_UNLOADED. One keyboard at a time.
        oskCallbackReturnParam s_unload{};

        /// One "keyboard: ..." line, to the app's log (Keyboard::set_log) or the console.
        void klog(const char *what, int value)
        {
            char line[96]{};
            std::snprintf(line, sizeof(line), "keyboard: %s %d", what, value);
            if (s_log) { s_log(line); }
            else { std::printf("%s\n", line); }
        }
    } // namespace

    void Keyboard::set_log(void (*log)(const char *line)) { s_log = log; }

    bool Keyboard::open(std::string_view title, std::string_view text, size_t maxLength)
    {
        // After a timeout or abort the old OSK may still send LOADED/UNLOADED, which a new session could not tell from its own, and
        // each retry would leak another container: so no keyboard opens again for the rest of the run.
        if (m_open || m_abandoned) { return false; }
        if (maxLength == 0) { return false; }
        m_max       = maxLength;
        m_message   = ps::utf16_of(title, 64);
        m_message.push_back(0);
        m_start = ps::utf16_of(text, maxLength);
        m_start.push_back(0);
        m_buffer.assign(maxLength + 1, 0);
        m_text.clear();
        m_outcome   = Outcome::None;
        m_loaded    = false;
        m_closing   = false;
        m_unloading = false;
        m_unloaded  = false;

        oskInputFieldInfo info{};
        info.message   = reinterpret_cast<u16 *>(m_message.data());
        info.startText = reinterpret_cast<u16 *>(m_start.data());
        info.maxLength = static_cast<s32>(maxLength);

        klog("set input device", oskSetInitialInputDevice(OSK_DEVICE_PAD));
        klog("set key layout", oskSetKeyLayoutOption(OSK_FULLKEY_PANEL));
        klog("set layout mode", oskSetLayoutMode(OSK_LAYOUTMODE_HORIZONTAL_ALIGN_CENTER | OSK_LAYOUTMODE_VERTICAL_ALIGN_CENTER));

        // The default panels with a 4 MiB container answered 0x8002B504 (parameter) on the PS3; the first try, what
        // working PS3 homebrew uses (the letter, number and English panels; 8 MiB), loads there. The others stay as fallbacks, and
        // boot.txt says which one loaded.
        struct Try
        {
                uint32_t panels, first;
                size_t bytes;
        };
        constexpr uint32_t LETTERS = OSK_PANEL_TYPE_ALPHABET | OSK_PANEL_TYPE_NUMERAL | OSK_PANEL_TYPE_ENGLISH;
        const Try tries[] = {{LETTERS, OSK_PANEL_TYPE_ALPHABET, 8 * 1024 * 1024},
                             {OSK_PANEL_TYPE_DEFAULT, OSK_PANEL_TYPE_DEFAULT, 8 * 1024 * 1024},
                             {LETTERS, OSK_PANEL_TYPE_ALPHABET, CONTAINER_BYTES}};
        int attempt = 0;
        for (const Try &t : tries)
        {
            ++attempt;
            sys_mem_container_t container = 0;
            if (const int made = sysMemContainerCreate(&container, t.bytes); made != 0)
            {
                klog("container failed", made);
                continue;
            }
            m_container = container;
            oskParam param{};
            param.allowedPanels  = t.panels;
            param.firstViewPanel = t.first;
            param.controlPoint   = {0.0f, 0.0f};
            param.prohibitFlags  = OSK_PROHIBIT_RETURN;
            if (const int loaded = oskLoadAsync(m_container, &param, &info); loaded != 0)
            {
                klog("oskLoadAsync failed", loaded);
                finish_container();
                continue;
            }
            m_open = true;
            wait_for(STEP_SECONDS);
            klog("loading, try", attempt);
            return true;
        }
        return false;
    }

    void Keyboard::wait_for(int seconds)
    {
        m_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    }

    void Keyboard::abort()
    {
        if (!m_open) { return; }
        oskAbort();
        m_open      = false;
        m_abandoned = true;
        // The OSK may still use the container: it is left in place (4 MiB lost for the rest of the run).
    }

    void Keyboard::close()
    {
        if (!m_open || !m_loaded || m_closing || m_unloading || m_unloaded) { return; }
        m_closing = true;
        m_outcome = Outcome::Cancelled;
        wait_for(STEP_SECONDS);
        // SYSUTIL_OSK_DONE follows, and then all goes on as after a cancel.
        klog("closing", oskAbort());
    }

    void Keyboard::finish_container()
    {
        if (m_container != 0)
        {
            sysMemContainerDestroy(m_container);
            m_container = 0;
        }
    }

    void Keyboard::on_sysutil(uint64_t status)
    {
        if (status >= SYSUTIL_OSK_LOADED && status <= SYSUTIL_OSK_INPUT_CANCELED) { klog(m_open ? "event" : "event while closed", static_cast<int>(status)); }
        if (!m_open) { return; }
        switch (status)
        {
            case SYSUTIL_OSK_LOADED: m_loaded = true; break;
            case SYSUTIL_OSK_INPUT_ENTERED:
            {
                wait_for(STEP_SECONDS);
                oskCallbackReturnParam result{};
                result.res = OSK_OK;
                result.len = static_cast<s32>(m_max);
                result.str = reinterpret_cast<u16 *>(m_buffer.data());
                if (oskGetInputText(&result) == 0 && (result.res == OSK_OK || result.res == OSK_NO_TEXT))
                {
                    m_buffer.back() = 0;
                    m_text          = result.res == OSK_NO_TEXT ? std::string{} : ps::utf8_of(m_buffer.data(), m_max);
                    m_outcome       = Outcome::Entered;
                }
                else { m_outcome = Outcome::Cancelled; }
                break;
            }
            case SYSUTIL_OSK_INPUT_CANCELED:
                wait_for(STEP_SECONDS);
                if (m_outcome == Outcome::None) { m_outcome = Outcome::Cancelled; }
                break;
            case SYSUTIL_OSK_DONE:
                // The panel is finished: ask for it to unload (SYSUTIL_OSK_UNLOADED follows). Input was taken at INPUT_ENTERED.
                if (!m_unloading)
                {
                    m_unloading = true;
                    wait_for(STEP_SECONDS);
                    // The OSK fills this as it unloads (after this call returns), so it lives outside the call: on the PS3 the typed
                    // text arrives here, with no INPUT_ENTERED before DONE (seen on hardware: LOADED, DONE, UNLOADED).
                    s_unload     = oskCallbackReturnParam{};
                    s_unload.res = OSK_OK;
                    s_unload.len = static_cast<s32>(m_max);
                    s_unload.str = reinterpret_cast<u16 *>(m_buffer.data());
                    if (const int unloaded = oskUnloadAsync(&s_unload); unloaded != 0) { klog("oskUnloadAsync failed", unloaded); }
                }
                break;
            case SYSUTIL_OSK_UNLOADED:
                m_unloaded = true;
                if (m_unloading && m_outcome == Outcome::None)
                {
                    klog("unload result", static_cast<int>(s_unload.res));
                    if (s_unload.res == OSK_OK || s_unload.res == OSK_NO_TEXT)
                    {
                        m_buffer.back() = 0;
                        m_text          = s_unload.res == OSK_NO_TEXT ? std::string{} : ps::utf8_of(m_buffer.data(), m_max);
                        m_outcome       = Outcome::Entered;
                    }
                    else { m_outcome = Outcome::Cancelled; }
                }
                break;
            default: break;
        }
    }

    ps::Typed Keyboard::poll()
    {
        if (!m_open) { return ps::Typed::Failed; }
        if (!m_unloaded)
        {
            // LOADED never came, or UNLOADED never followed the input: abort and close. The container stays (the OSK may still use
            // it), a 4 MiB leak for the run. The caller treats Failed as "could not open" and turns Search off.
            // The LOADED wait only applies before LOADED; once loaded the user may type as long as they like.
            const bool waiting = !m_loaded || m_unloading || m_outcome != Outcome::None;
            if (waiting && std::chrono::steady_clock::now() > m_deadline)
            {
                klog("timed out", m_loaded ? 1 : 0);
                oskAbort();
                m_open      = false;
                m_abandoned = true;
                return ps::Typed::Failed;
            }
            return ps::Typed::Open;
        }
        m_open = false;
        finish_container();
        if (!m_loaded) { return ps::Typed::Failed; }
        return m_outcome == Outcome::Entered ? ps::Typed::Entered : ps::Typed::Cancelled;
    }
} // namespace ps3
