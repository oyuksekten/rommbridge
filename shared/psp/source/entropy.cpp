// The random numbers of libcurl's mbedTLS (its keys come from them) and of the app. The C library's own getentropy starts from the time,
// which can be guessed. This one, built with PSP_ENTROPY_HOOKS, reads the hardware's random numbers through the custom firmware's
// sctrlKernelRand and mixes them with the system timer; mbedTLS hashes what it gathers before use. The import comes from the SDK's
// libpspsystemctrl_user and is weak; tools/psp_imports.sh checks it, and psp/build.sh that the C library's getentropy isn't used.
#ifdef PSP_ENTROPY_HOOKS
#include <cstddef>

extern "C"
{
    /// ARK's SystemCtrlForUser: 32 bits from the KIRK's random number generator.
    unsigned int sctrlKernelRand(void);
    unsigned int sceKernelGetSystemTimeLow(void);

    /// -1, and only zeros, when the firmware has no such call or it gives no random numbers. The PSP answers a call that isn't linked with
    /// the same error each time, so a number that comes again and again is none. Without this, only the timer would be in the keys.
    int getentropy(void *buffer, size_t length)
    {
        unsigned char *out  = static_cast<unsigned char *>(buffer);
        size_t at           = 0;
        unsigned int before = sctrlKernelRand();
        while (at < length)
        {
            unsigned int bits = sctrlKernelRand();
            // The same one twice comes by chance once in 2^32 times, so it is asked again.
            for (int more = 0; bits == before && more < 3; ++more) { bits = sctrlKernelRand(); }
            if (bits == before)
            {
                for (size_t i = 0; i < length; ++i) { out[i] = 0; }
                return -1;
            }
            before                  = bits;
            const unsigned int tick = sceKernelGetSystemTimeLow();
            bits ^= (tick << 11) ^ (tick >> 5);
            for (int byte = 0; byte < 4 && at < length; ++byte) { out[at++] = static_cast<unsigned char>(bits >> (8 * byte)); }
        }
        return 0;
    }
}
#endif
