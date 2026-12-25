// Puts the speed test's clock and switches around calls of curl, mbedTLS and the drive, with the linker's --wrap, so that the app's
// own code stays as it is. ps3/Makefile and tests/run.sh name the calls. Only for the speed test.
#include "speed_meter.hpp"

#include <curl/curl.h>
#ifdef __PPU__
#include <errno.h>
#include <mbedtls/cipher.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_ciphersuites.h>
#include <net/poll.h>
#include <net/socket.h>
#include <netinet/in.h>
#endif

using speed::Column;
using speed::facts;
using speed::meter;
using speed::switches;
using speed::Timed;

extern "C" {

// disk::write and disk::sync
bool __real__ZN4disk5writeEiPKcm(int handle, const char* data, size_t size);
bool __wrap__ZN4disk5writeEiPKcm(int handle, const char* data, size_t size) {
    const Timed timed(Column::Write);
    return __real__ZN4disk5writeEiPKcm(handle, data, size);
}
bool __real__ZN4disk4syncEi(int handle);
bool __wrap__ZN4disk4syncEi(int handle) {
    const Timed timed(Column::Flush);
    return __real__ZN4disk4syncEi(handle);
}

CURLMcode __real_curl_multi_wait(CURLM* multi, curl_waitfd* more, unsigned count, int milliseconds, int* ready);
CURLMcode __wrap_curl_multi_wait(CURLM* multi, curl_waitfd* more, unsigned count, int milliseconds, int* ready) {
    static uint64_t before = 0;
    // Http asks after every round whether to stop, so this one needs no limit of its own.
    const bool goOn = switches.readOn && speed::arrived != before;
    before = speed::arrived;
    if (goOn) {
        *ready = 1;
        return CURLM_OK;
    }
    const Timed timed(Column::Wait);
    return __real_curl_multi_wait(multi, more, count, milliseconds, ready);
}

#ifdef __PPU__
int __real_poll(pollfd* sockets, nfds_t count, int milliseconds);
int __wrap_poll(pollfd* sockets, nfds_t count, int milliseconds) {
    // The ones that wait are curl_multi_wait's, which has its clock already.
    if (milliseconds != 0) return __real_poll(sockets, count, milliseconds);
    const Timed timed(Column::Look);
    return __real_poll(sockets, count, milliseconds);
}

int __real_mbedtls_net_recv(void* context, unsigned char* buffer, size_t size);
int __wrap_mbedtls_net_recv(void* context, unsigned char* buffer, size_t size) {
    const Timed timed(Column::Receive);
    const int result = __real_mbedtls_net_recv(context, buffer, size);
    meter.received(result);
    return result;
}

int __real_mbedtls_cipher_auth_decrypt_ext(mbedtls_cipher_context_t* context, const unsigned char* iv, size_t ivSize,
                                           const unsigned char* more, size_t moreSize, const unsigned char* input, size_t inputSize,
                                           unsigned char* output, size_t outputSize, size_t* written, size_t tagSize);
int __wrap_mbedtls_cipher_auth_decrypt_ext(mbedtls_cipher_context_t* context, const unsigned char* iv, size_t ivSize,
                                           const unsigned char* more, size_t moreSize, const unsigned char* input, size_t inputSize,
                                           unsigned char* output, size_t outputSize, size_t* written, size_t tagSize) {
    const Timed timed(Column::Decrypt);
    return __real_mbedtls_cipher_auth_decrypt_ext(context, iv, ivSize, more, moreSize, input, inputSize, output, outputSize, written,
                                                  tagSize);
}

int __real_mbedtls_ssl_read(mbedtls_ssl_context* ssl, unsigned char* buffer, size_t size);
int __wrap_mbedtls_ssl_read(mbedtls_ssl_context* ssl, unsigned char* buffer, size_t size) {
    const Timed timed(Column::Record);
    const int result = __real_mbedtls_ssl_read(ssl, buffer, size);
    if (!facts.cipher) facts.cipher = mbedtls_ssl_get_ciphersuite(ssl);
    return result;
}

void __real_mbedtls_ssl_conf_ciphersuites(mbedtls_ssl_config* config, const int* list);
void __wrap_mbedtls_ssl_conf_ciphersuites(mbedtls_ssl_config* config, const int* list) {
    static constexpr int chaCha[] = {MBEDTLS_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
                                     MBEDTLS_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256, 0};
    __real_mbedtls_ssl_conf_ciphersuites(config, switches.onlyChaCha ? chaCha : list);
}

// Http tells each new socket not to block, before it connects.
int __real_setsockopt(int socket, int level, int option, const void* value, socklen_t size);
int __wrap_setsockopt(int socket, int level, int option, const void* value, socklen_t size) {
    const int result = __real_setsockopt(socket, level, option, value, size);
    const int error = errno;
    if (level != SOL_SOCKET || option != SO_NBIO) return result;
    const auto buffer = [socket] {
        int bytes = -1;
        socklen_t length = sizeof bytes;
        return getsockopt(socket, SOL_SOCKET, SO_RCVBUF, &bytes, &length) == 0 ? bytes : -1;
    };
    if (facts.bufferBefore < 0) facts.bufferBefore = buffer();
    // A failure is only told: the connection works without it.
    if (switches.receiveBuffer > 0)
        facts.bufferError =
            __real_setsockopt(socket, SOL_SOCKET, SO_RCVBUF, &switches.receiveBuffer, sizeof switches.receiveBuffer) == 0 ? 0 : errno;
    facts.bufferAfter = buffer();
    errno = error;
    return result;
}

int __real_connect(int socket, const sockaddr* address, socklen_t size);
int __wrap_connect(int socket, const sockaddr* address, socklen_t size) {
    if (address && address->sa_family == AF_INET && size >= sizeof(sockaddr_in)) {
        const uint32_t to = ntohl(reinterpret_cast<const sockaddr_in*>(address)->sin_addr.s_addr);
        facts.privateAddress = to >> 24 == 10 || to >> 24 == 127 || to >> 20 == 0xAC1 || to >> 16 == 0xC0A8;
    }
    return __real_connect(socket, address, size);
}
#endif

}  // extern "C"
