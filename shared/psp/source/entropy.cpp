// mbedTLS's entropy in the plugin and the app. pspdev's mbedTLS seeds its random generator (the TLS keys) from getentropy, which libc
// answers with libcglue's Mersenne Twister seeded from time(): weak for real TLS. Built with PSP_ENTROPY_HOOKS (the
// plugin and the app, both under ARK-4), getentropy here reads the KIRK's hardware random numbers through ARK-4's sctrlKernelRand, mixed
// with the system timer, as the spike's sb_entropy_poll did; mbedTLS hashes what it gathers before use. The import is
// psp/plugin/ark_stubs.S (NID checked by psp/tools/check_prx.py in the plugin), and both link maps must show this getentropy and not
// libc's (psp/Makefile).
#ifdef PSP_ENTROPY_HOOKS
#include <pspthreadman.h>

#include <cstddef>

extern "C"
{
    /// ARK-4's SystemCtrlForUser: 32 bits from the KIRK's random number generator.
    unsigned int sctrlKernelRand(void);

    int getentropy(void *buffer, size_t length)
    {
        unsigned char *out = static_cast<unsigned char *>(buffer);
        size_t at          = 0;
        while (at < length)
        {
            unsigned int bits       = sctrlKernelRand();
            const unsigned int tick = sceKernelGetSystemTimeLow();
            bits ^= (tick << 11) ^ (tick >> 5);
            for (int byte = 0; byte < 4 && at < length; ++byte) { out[at++] = static_cast<unsigned char>(bits >> (8 * byte)); }
        }
        return 0;
    }
}
#endif
