// The clock and the switches of the speed test. Only in the package that `ps3/build.sh speed` makes, and in the PC tests.
#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#ifdef __PPU__
#include <ppu-lv2.h>
#include <ppu-asm.h>
#include <sys/systime.h>
#else
#include <chrono>
#endif

namespace speed {

#ifdef __PPU__
inline uint64_t ticks() { return __gettime(); }
inline uint64_t ticks_per_second() {
    static const uint64_t frequency = sysGetTimebaseFrequency();
    return frequency;
}
#else
inline uint64_t ticks() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
inline uint64_t ticks_per_second() { return 1'000'000'000; }
#endif
inline double milliseconds(uint64_t ticks) { return 1000.0 * static_cast<double>(ticks) / static_cast<double>(ticks_per_second()); }

// What the download's thread can be doing. Rest: everything that has no name of its own, most of it curl.
enum class Column : uint8_t {
    Rest,
    Wait,     // until the server's bytes are there
    Look,     // whether bytes are there, without waiting
    Receive,  // from the system into mbedTLS
    Decrypt,
    Record,  // the rest of mbedtls_ssl_read
    Copy,    // the rest of Files::append
    Hash,
    Check,  // what the queue asks for each block
    Write,
    Flush,
    Small  // the small files: the record and the lease
};
inline constexpr size_t columnCount = 12;
inline constexpr std::array<const char*, columnCount> columnNames = {"rest", "wait",  "look",  "receive", "decrypt", "record",
                                                                     "copy", "hash", "check", "write",   "flush",   "small"};

// Every moment between start and stop belongs to exactly one column, so that they add up to the whole. Only for the
// download's thread; only between start and stop does it cost anything.
class Meter {
public:
    void start() {
        *this = {};
        on_ = true;
        last_ = ticks();
    }
    void stop() {
        if (on_) change(Column::Rest);
        on_ = false;
    }
    uint64_t in(Column column) const { return spent_[static_cast<size_t>(column)]; }
    uint64_t calls(Column column) const { return calls_[static_cast<size_t>(column)]; }
    uint64_t whole() const {
        uint64_t sum = 0;
        for (const uint64_t spent : spent_) sum += spent;
        return sum;
    }
    uint64_t all_calls() const {
        uint64_t sum = 0;
        for (const uint64_t calls : calls_) sum += calls;
        return sum;
    }

    // Of the receive calls. empty: there was nothing yet.
    uint64_t receivedBytes = 0, pieces = 0, empty = 0;
    void received(int result) {
        if (!on_) return;
        if (result > 0) {
            receivedBytes += static_cast<uint64_t>(result);
            ++pieces;
        } else {
            ++empty;
        }
    }

private:
    friend class Timed;
    void change(Column to) {
        const uint64_t now = ticks();
        spent_[static_cast<size_t>(now_)] += now - last_;
        last_ = now;
        now_ = to;
    }

    bool on_ = false;
    Column now_ = Column::Rest;
    uint64_t last_ = 0;
    std::array<uint64_t, columnCount> spent_{}, calls_{};
};
inline Meter meter;

// Its lifetime belongs to this column, without what other ones inside it take. Inside Small there are no others.
class Timed {
public:
    explicit Timed(Column column) : on_(meter.on_ && meter.now_ != Column::Small), before_(meter.now_) {
        if (!on_) return;
        meter.change(column);
        ++meter.calls_[static_cast<size_t>(column)];
    }
    ~Timed() {
        if (on_ && meter.on_) meter.change(before_);
    }
    Timed(const Timed&) = delete;
    Timed& operator=(const Timed&) = delete;

private:
    const bool on_;
    const Column before_;
};

// What a run changes. Set between two runs, by the thread that downloads.
struct Switches {
    int receiveBuffer = 0;          // SO_RCVBUF of new connections; 0: the system's
    bool readOn = false;            // don't wait as long as bytes arrive
    bool onlyChaCha = false;        // offer the server no other cipher
    size_t writeBytes = 256 << 10;  // how much Ps3Files collects before it writes. Fixed for the lifetime of a Ps3Files
};
inline Switches switches;

// What the last connection was like. Never its address.
struct Facts {
    const char* cipher = nullptr;
    int privateAddress = -1;                       // 1: the server's address is one of a home network
    int bufferBefore = -1, bufferAfter = -1, bufferError = 0;  // SO_RCVBUF: the system's, the one set, and errno
};
inline Facts facts;

// The bytes that have reached the sink, for readOn.
inline uint64_t arrived = 0;

}  // namespace speed
