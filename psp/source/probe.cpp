// The PSP download test (docs/psp-download-test.md). It runs what data/probe.json lists and writes data/probe.log.
// It never shows or logs the token, or an address's query.
#include "probe_cover.hpp"
#include "probe_steps.hpp"

#include <psp/dns.hpp>
#include <psp/dns_message.hpp>
#include <psp/net.hpp>

#include <kubridge.h>
#include <malloc.h>
#include <mbedtls/chachapoly.h>
#include <mbedtls/gcm.h>
#include <mbedtls/sha1.h>
#include <mbedtls/x509_crt.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pspctrl.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspiofilemgr.h>
#include <pspkernel.h>
#include <pspnet_apctl.h>
#include <psppower.h>
#include <psputility.h>
#include <pspwlan.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>

PSP_MODULE_INFO("RomMBridgeProbe", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_MAIN_THREAD_STACK_SIZE_KB(128);
// The heap takes everything except this much, which the worker's stack and the network modules need.
PSP_HEAP_SIZE_KB(-1);
PSP_HEAP_THRESHOLD_SIZE_KB(4096);

// Every socket goes through here (-Wl,--wrap=socket), so that a step can try another receive buffer without a change to the core.
namespace {
std::atomic<int> wantedReceiveBuffer{0}, seenReceiveBuffer{0};
}
extern "C" int __real_socket(int domain, int type, int protocol);
extern "C" int __wrap_socket(int domain, int type, int protocol) {
    const int s = __real_socket(domain, type, protocol);
    if (s < 0 || type != SOCK_STREAM) return s;
    int size = wantedReceiveBuffer;
    if (size > 0) setsockopt(s, SOL_SOCKET, SO_RCVBUF, &size, sizeof size);
    socklen_t length = sizeof size;
    size = 0;
    getsockopt(s, SOL_SOCKET, SO_RCVBUF, &size, &length);
    seenReceiveBuffer = size;
    return s;
}

namespace {

using probe::Position;
using probe::Run;
using probe::Step;
using probe::Work;

constexpr size_t KiB = 1024, MiB = 1024 * 1024;
constexpr size_t writeSize = 256 * KiB;
constexpr uint64_t flushEvery = 8 * MiB;
constexpr int64_t speedTime = 30000000;
constexpr int workerStack = 512 * 1024;
// Below the network threads (42 and 48), which must be able to empty the radio while this one decrypts.
constexpr int workerPriority = 50;
// Every file a run makes starts with this, and Square deletes nothing else.
constexpr std::string_view testPrefix = "test-";

std::string appFolder, dataFolder, device, rootsPath;

int64_t now() { return static_cast<int64_t>(sceKernelGetSystemTimeWide()); }
long long ms(int64_t time) { return time / 1000; }
unsigned long long ull(uint64_t value) { return value; }

template <typename... Values>
__attribute__((format(printf, 1, 0))) std::string format(const char* pattern, Values... values) {
    char text[400];
    std::snprintf(text, sizeof text, pattern, values...);
    return text;
}
std::string speed(uint64_t bytesPerSecond) { return format("%.3f MB/s", static_cast<double>(bytesPerSecond) / 1e6); }
std::string speed(uint64_t bytes, int64_t time) {
    return speed(bytes * 1000000 / static_cast<uint64_t>(std::max<int64_t>(time, 1)));
}
std::string megabytes(uint64_t bytes) { return format("%.1f MB", static_cast<double>(bytes) / 1e6); }

class File {
public:
    File() = default;
    File(const std::string& path, int flags) { open(path, flags); }
    ~File() { close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    bool open(const std::string& path, int flags) {
        close();
        fd_ = sceIoOpen(path.c_str(), flags, 0777);
        return fd_ >= 0;
    }
    // The size of a file only reaches the stick when it is closed.
    bool close() {
        const bool ok = fd_ < 0 || sceIoClose(fd_) >= 0;
        fd_ = -1;
        return ok;
    }
    bool is_open() const { return fd_ >= 0; }
    bool write(const char* data, size_t size) {
        while (size > 0) {
            const int written = sceIoWrite(fd_, data, size);
            if (written <= 0) return false;
            data += written;
            size -= static_cast<size_t>(written);
        }
        return true;
    }
    // Bytes read, 0 at the end, or less.
    int read(char* data, size_t size) { return fd_ < 0 ? -1 : sceIoRead(fd_, data, size); }
    bool seek(uint64_t position) {
        return sceIoLseek(fd_, static_cast<SceOff>(position), PSP_SEEK_SET) == static_cast<SceOff>(position);
    }

private:
    SceUID fd_ = -1;
};

std::optional<uint64_t> size_of(const std::string& path) {
    SceIoStat info = {};
    if (sceIoGetstat(path.c_str(), &info) < 0) return {};
    return static_cast<uint64_t>(info.st_size);
}
std::optional<std::string> read_small(const std::string& path, size_t limit) {
    File file(path, PSP_O_RDONLY);
    if (!file.is_open()) return {};
    std::string text(limit, '\0');
    size_t size = 0;
    while (size < limit) {
        const int got = file.read(text.data() + size, limit - size);
        if (got < 0) return {};
        if (got == 0) break;
        size += static_cast<size_t>(got);
    }
    text.resize(size);
    return text;
}
std::optional<uint64_t> free_space() {
    struct {
        uint32_t maxClusters, freeClusters, maxSectors, sectorSize, sectorsPerCluster;
    } size = {};
    void* into = &size;  // the command wants a pointer to this pointer
    if (sceIoDevctl(device.c_str(), 0x02425818, &into, sizeof into, nullptr, 0) < 0 || size.sectorSize == 0) return {};
    return uint64_t{size.freeClusters} * size.sectorsPerCluster * size.sectorSize;
}

// Buffers for the stick are aligned: the PSP copies other ones piece by piece.
struct Free {
    void operator()(char* data) const { free(data); }
};
using Buffer = std::unique_ptr<char, Free>;
Buffer make_buffer(size_t size) {
    Buffer buffer(static_cast<char*>(memalign(64, size)));
    if (!buffer) throw std::bad_alloc();
    return buffer;
}

std::string time_stamp() {
    const time_t seconds = time(nullptr);
    struct tm parts = {};
    gmtime_r(&seconds, &parts);
    char text[32];
    strftime(text, sizeof text, "%Y-%m-%d %H:%M:%SZ", &parts);
    return text;
}

// Each line is on the stick before add returns, so a crash or an empty battery can be read back later.
class Log {
public:
    void add(const std::string& text) {
        const std::string line = time_stamp() + "  " + text;
        const std::lock_guard lock(mutex_);
        lines_.push_back(line.substr(11));
        if (lines_.size() > 40) lines_.pop_front();
        ++count_;
        File file(dataFolder + "/probe.log", PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND);
        if (file.is_open()) file.write((line + "\n").data(), line.size() + 1);
    }
    std::vector<std::string> last(size_t count) {
        const std::lock_guard lock(mutex_);
        return {lines_.end() - static_cast<long>(std::min(count, lines_.size())), lines_.end()};
    }
    int count() const { return count_; }

private:
    std::mutex mutex_;
    std::deque<std::string> lines_;
    std::atomic<int> count_{0};
};
Log logFile;
void note(const std::string& text) { logFile.add(text); }

// How many more lines about the network the current step may write. Below 0: any number.
std::atomic<int> detailsLeft{-1};
void note_detail(const std::string& text) {
    const int left = detailsLeft;
    if (left == 0) return;
    if (left > 0) detailsLeft = left - 1;
    note(left == 1 ? text + " (no more lines like this for this test)" : text);
}

std::string memory() {
    const struct mallinfo heap = mallinfo();
    return format("heap: %d KB used, %d KB at most; outside: %u KB free, largest %u KB", static_cast<int>(heap.uordblks) / 1024,
                  static_cast<int>(heap.arena) / 1024, static_cast<unsigned>(sceKernelTotalFreeMemSize()) / 1024,
                  static_cast<unsigned>(sceKernelMaxFreeMemSize()) / 1024);
}
std::string battery() {
    const bool plugged = scePowerIsPowerOnline() != 0;
    if (!scePowerIsBatteryExist()) return "no battery";
    return format("battery %d%%, %d mV%s", scePowerGetBatteryLifePercent(), scePowerGetBatteryVolt(),
                  plugged ? ", charger in" : "");
}
bool netUp = false;  // only for the worker, and for main once it ended
bool has_address() {
    int state = 0;
    return sceNetApctlGetState(&state) >= 0 && state == PSP_NET_APCTL_STATE_GOT_IP;
}
std::string signal() {
    union SceNetApctlInfo info = {};
    if (!netUp || !has_address()) return "no Wi-Fi";
    if (sceNetApctlGetInfo(PSP_NET_APCTL_INFO_STRENGTH, &info) != 0) return "Wi-Fi up";
    return format("Wi-Fi %d%%", static_cast<int>(info.strength));
}

const char* name_of(rb::FetchEnd end) {
    switch (end) {
        case rb::FetchEnd::Complete: return "complete";
        case rb::FetchEnd::Offline: return "no connection";
        case rb::FetchEnd::BadCertificate: return "the server's certificate was refused";
        case rb::FetchEnd::Stopped: return "stopped";
        case rb::FetchEnd::SinkFailed: return "could not write to the stick";
        case rb::FetchEnd::Unauthorized: return "the server refused the token (401)";
        case rb::FetchEnd::Missing: return "the server does not have the file";
        case rb::FetchEnd::ServerBusy: return "the server is busy or sent a web page";
        case rb::FetchEnd::Changed: return "not the expected file or size";
        case rb::FetchEnd::Redirected: return "the server redirected";
    }
    return "?";
}

class Sha1 {
public:
    Sha1() {
        mbedtls_sha1_init(&state_);
        mbedtls_sha1_starts_ret(&state_);
    }
    void add(const char* data, size_t size) {
        mbedtls_sha1_update_ret(&state_, reinterpret_cast<const unsigned char*>(data), size);
    }
    std::string finish() {
        unsigned char digest[20];
        mbedtls_sha1_finish_ret(&state_, digest);
        return probe::to_hex(digest, sizeof digest);
    }
    std::string save() const { return probe::to_hex(&state_, sizeof state_); }
    bool load(const std::string& text) { return probe::from_hex(text, &state_, sizeof state_); }

private:
    mbedtls_sha1_context state_;
};

// Turns the screen off and on. Only for the main thread.
// Both calls are kernel functions, so their addresses come from the list of exports of the display driver.
class Screen {
public:
    using State = probe::ScreenSwitch::State;
    bool is_off() const { return switch_.state() == State::Off; }

    // False when it can't be done. The screen is on then.
    bool turn_off() {
        if (switch_.state() != State::On) return is_off();
        if (!enable_ && !find()) return false;
        // The buttons are read with each picture on the screen, and there may be none while it is off. This takes a timer instead.
        if (const int code = sceCtrlSetSamplingCycle(10000); code < 0) {
            note(format("screen: the buttons can't be read without it (0x%08x)", static_cast<unsigned>(code)));
            return false;
        }
        const unsigned before = pictures();
        const bool off = switch_.turn_off([this](bool on) { return call(on); }, now());
        if (!off) after_turning_on();
        const unsigned after = pictures();
        note(format("%sscreen off: call %d, answer 0x%08x; pictures in 0.1 s: %u before, %u after", off ? "" : "FAIL ", offAnswer_.call,
                    static_cast<unsigned>(offAnswer_.result), before, after));
        if (!off) note_on();
        return off;
    }
    // Does nothing when the screen is on. Never throws. The log comes last, because it needs memory.
    void turn_on() {
        if (switch_.state() == State::On) return;
        switch_.turn_on([this](bool on) { return call(on); }, now());
        after_turning_on();
        try {
            note_on();
        } catch (const std::exception&) {
        }
    }
    // For the main loop: turns the screen on, or tries again now and then when it refused.
    void keep_on() {
        if (switch_.state() == State::Off || switch_.due(now())) turn_on();
    }

private:
    // The PSP counts the pictures it shows. Nobody wrote down what the two calls answer, so this goes into the log beside it.
    static unsigned pictures() {
        const unsigned start = sceDisplayGetVcount();
        sceKernelDelayThread(100000);
        return sceDisplayGetVcount() - start;
    }
    probe::ScreenAnswer call(bool on) {
        KernelCallArg values = {};
        const int code = kuKernelCall(on ? enable_ : disable_, &values);
        return (on ? onAnswer_ : offAnswer_) = {code, static_cast<int32_t>(values.ret1)};
    }
    void after_turning_on() {
        // The timer goes on reading the buttons as long as the screen may be off.
        if (switch_.state() == State::On) sceCtrlSetSamplingCycle(0);
        // The PSP's own timer may have turned the light off meanwhile. This turns it on.
        scePowerTick(PSP_POWER_TICK_ALL);
    }
    void note_on() {
        constexpr int mostLines = 3;
        const bool on = switch_.state() == State::On;
        if (switch_.failures() > mostLines) return;
        note(format("%sscreen on: call %d, answer 0x%08x; pictures in 0.1 s: %u%s", on ? "" : "FAIL ", onAnswer_.call,
                    static_cast<unsigned>(onAnswer_.result), pictures(),
                    on ? "" : switch_.failures() == mostLines ? "; trying on without more lines" : "; trying again"));
    }

    bool find() {
        // Room for a longer record than the SDK knows.
        union {
            SceModule module;
            char room[1024];
        } found;
        memset(&found, 0, sizeof found);
        char name[] = "sceDisplay_Service";
        const int code = kuKernelFindModuleByName(name, &found.module);
        if (code != 0 || strncmp(found.module.modname, name, sizeof name) != 0) {
            note(format("screen: the display driver was not found (0x%08x)", static_cast<unsigned>(code)));
            return false;
        }
        const auto read = [](uint32_t from, void* into, size_t size) {
            return kuKernelMemcpy(into, reinterpret_cast<const void*>(from), size) == into;
        };
        // The SDK's number of each function, then the one that firmware 6.60 and 6.61 have (ARK-4's nid_660_data.c).
        constexpr uint32_t enableNumbers[] = {0x432D133F, 0x117C3E2C}, disableNumbers[] = {0x681EE6A7, 0x33B620AF};
        const auto address_of = [&](std::span<const uint32_t> numbers) {
            return probe::find_export(read, reinterpret_cast<uint32_t>(found.module.ent_top), found.module.ent_size,
                                      "sceDisplay_driver", numbers, found.module.text_addr, found.module.text_size);
        };
        const auto enable = address_of(enableNumbers), disable = address_of(disableNumbers);
        if (!enable || !disable || *enable == *disable) {
            note("screen: " + (!enable ? enable.error() : !disable ? disable.error() : std::string("both functions are the same")) +
                 format(" (exports 0x%08x, %u bytes, code 0x%08x, %u bytes)", reinterpret_cast<unsigned>(found.module.ent_top),
                        static_cast<unsigned>(found.module.ent_size), static_cast<unsigned>(found.module.text_addr),
                        static_cast<unsigned>(found.module.text_size)));
            return false;
        }
        enable_ = reinterpret_cast<void*>(*enable);
        disable_ = reinterpret_cast<void*>(*disable);
        note(format("screen: on is at 0x%08x, off at 0x%08x", static_cast<unsigned>(*enable), static_cast<unsigned>(*disable)));
        return true;
    }

    void *enable_ = nullptr, *disable_ = nullptr;
    probe::ScreenSwitch switch_;
    probe::ScreenAnswer onAnswer_, offAnswer_;
};
Screen screen;

enum class Dark { Waiting, Off, Unavailable };
// Why the dark part ended early.
enum class Wake { None, Button, Sleep, Limit };

// What the worker does now. The main thread reads the atomics.
struct Job {
    probe::Plan plan;
    probe::Item item;
    std::string token;
    int profile = 1;
    std::string prefix;  // of the current step's log lines, only for the worker

    std::atomic<bool> stop{false}, done{false};
    // 32 bits, all that the PSP has atomics for: enough for a file on FAT32, and only differences of received are used.
    std::atomic<uint32_t> received{0}, position{0}, size{0};
    std::atomic<const char*> phase{"starting"};
    std::atomic<int> step{0};
    // The worker asks for a dark screen for some minutes, the main thread answers in screen. It takes the request back for the reason
    // in wake.
    std::atomic<int> darkMinutes{0};
    std::atomic<Wake> wake{Wake::None};
    std::atomic<bool> dark{false};
    std::atomic<Dark> screen{Dark::Waiting};

    void note(const std::string& text) const { ::note(prefix + text); }
    void note_detail(const std::string& text) const { ::note_detail(prefix + text); }
    // False when stopped.
    bool wait(int seconds) const {
        for (int i = 0; i < seconds * 10 && !stop; ++i) sceKernelDelayThread(100000);
        return !stop;
    }
};

bool join(Job& job) {
    if (netUp && has_address()) return true;
    job.phase = "joining Wi-Fi";
    if (netUp) {
        job.note_detail("the Wi-Fi connection is gone: joining again");
        psp::net_down();
        netUp = false;
    }
    const int code = psp::net_up(job.profile, 30000, &job.stop);
    netUp = code == 0;
    if (!netUp) job.note_detail(psp::net_text(code, job.profile));
    return netUp;
}
void leave() {
    if (netUp) psp::net_down();
    netUp = false;
}

void set_clock(Job& job, int clock) {
    const int code = scePowerSetClockFrequency(clock, clock, clock / 2);
    job.note(format("clock: asked for %d MHz (answer 0x%08x), got %d MHz, bus %d MHz", clock, static_cast<unsigned>(code),
                    scePowerGetCpuClockFrequency(), scePowerGetBusClockFrequency()));
}

// How fast the PSP decrypts and hashes in memory, to tell a slow network from slow code.
void run_memory(Job& job) {
    job.phase = "measuring in memory";
    constexpr size_t record = 16 * KiB;  // the size of a TLS record
    constexpr int rounds = 64;
    std::vector<unsigned char> data(record);
    const unsigned char key[32] = {}, nonce[12] = {};
    unsigned char tag[16];
    const auto measure = [&](auto work) {
        const int64_t start = now();
        for (int i = 0; i < rounds; ++i) work();
        return speed(uint64_t{record} * rounds, now() - start);
    };
    // Encrypting takes the same steps as decrypting.
    mbedtls_chachapoly_context chacha;
    mbedtls_chachapoly_init(&chacha);
    mbedtls_chachapoly_setkey(&chacha, key);
    job.note("ChaCha20-Poly1305 " + measure([&] {
        mbedtls_chachapoly_encrypt_and_tag(&chacha, record, nonce, nullptr, 0, data.data(), data.data(), tag);
    }));
    mbedtls_chachapoly_free(&chacha);
    for (const unsigned bits : {128u, 256u}) {
        mbedtls_gcm_context gcm;
        mbedtls_gcm_init(&gcm);
        mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, bits);
        job.note(format("AES-%u-GCM ", bits) + measure([&] {
            mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, record, nonce, sizeof nonce, nullptr, 0, data.data(),
                                      data.data(), sizeof tag, tag);
        }));
        mbedtls_gcm_free(&gcm);
    }
    Sha1 sha1;
    job.note("SHA-1 " + measure([&] { sha1.add(reinterpret_cast<const char*>(data.data()), record); }));

    // curl reads these again for every HTTPS connection.
    mbedtls_x509_crt roots;
    mbedtls_x509_crt_init(&roots);
    const int before = static_cast<int>(mallinfo().uordblks);
    const int64_t start = now();
    const int result = mbedtls_x509_crt_parse_file(&roots, rootsPath.c_str());
    if (result < 0)
        job.note("FAIL assets/roots.pem is missing or damaged: HTTPS will not work");
    else
        job.note(format("root certificates read in %lld ms, %d not understood, %d KB of memory", ms(now() - start), result,
                        (static_cast<int>(mallinfo().uordblks) - before) / 1024));
    mbedtls_x509_crt_free(&roots);
}

std::string describe(const probe::WriteTimes& times) {
    return format("%d writes, %lld ms on average (%lld to %lld ms), %d took 200 ms or more, ", times.count(), ms(times.average()),
                  ms(times.shortest()), ms(times.longest()), times.slow_count()) +
           speed(times.speed());
}

void run_stick(Job& job) {
    constexpr size_t total = 8 * MiB;
    const std::string path = dataFolder + "/" + std::string(testPrefix) + "stick";
    const auto space = free_space();
    if (!space || *space < 32 * MiB) return job.note("FAIL less than 32 MB free on the stick");
    job.note("free on the stick: " + megabytes(*space));
    const Buffer buffer = make_buffer(MiB);
    for (size_t i = 0; i < MiB; ++i) buffer.get()[i] = static_cast<char>(i * 7 + (i >> 8));
    job.size = total;
    for (const size_t block : {16 * KiB, 64 * KiB, 256 * KiB, MiB}) {
        job.phase = "writing to the stick";
        probe::WriteTimes times;
        File file(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC);
        const int64_t start = now();
        bool ok = file.is_open();
        for (size_t at = 0; ok && at < total && !job.stop; at += block) {
            const int64_t begin = now();
            ok = file.write(buffer.get(), block);
            times.add(block, now() - begin);
            job.position = at + block;
        }
        if (!ok || !file.close()) return job.note("FAIL could not write to the stick");
        const int64_t time = now() - start;
        if (job.stop) break;
        job.phase = "reading from the stick";
        file.open(path, PSP_O_RDONLY);
        const int64_t begin = now();
        int got = 0;
        size_t size = 0;
        while (!job.stop && (got = file.read(buffer.get(), block)) > 0) size += static_cast<size_t>(got);
        const int64_t readTime = now() - begin;
        if (job.stop) break;
        if (size != total) return job.note("FAIL could not read the stick");
        job.note(format("blocks of %u KB: ", static_cast<unsigned>(block / KiB)) + describe(times) + ", with closing " +
                 speed(total, time) + ", read " + speed(total, readTime));
    }
    sceIoRemove(path.c_str());
}

// Downloads for 30 seconds from the start of the file, with or without writing.
void run_speed(Job& job, const Run& run, const Step& step) {
    const std::string path = dataFolder + "/" + std::string(testPrefix) + "speed";
    wantedReceiveBuffer = step.receiveBuffer;
    job.size = run.size;
    for (int tries = 0; tries < 10; ++tries) {
        if (tries > 0 && !job.wait(probe::retry_seconds(tries - 1))) return;
        if (!join(job)) {
            if (job.stop) return;
            continue;
        }
        job.phase = "downloading";
        const Buffer buffer = make_buffer(writeSize);
        File file;
        if (step.write && !file.open(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC))
            return job.note("FAIL could not write to the stick");
        probe::WriteTimes times;
        size_t buffered = 0;
        uint64_t bytes = 0, chunks = 0;
        int64_t first = 0, last = 0, longestGap = 0;
        const int64_t start = now();
        const auto http = rb::curl_http(rootsPath, &job.stop);
        const rb::FetchEnd end = http->fetch(
            {.url = run.url,
             .bearer = run.bearer,
             .expectedSize = run.size,
             .stop = &job.stop,
             .keepGoing = [&] { return first == 0 || now() - first < speedTime; }},
            [&](const char* data, size_t size) {
                const int64_t time = now();
                if (first == 0) first = last = time;
                longestGap = std::max(longestGap, time - last);
                bytes += size;
                ++chunks;
                job.received += static_cast<uint32_t>(size);
                job.position = bytes;
                while (step.write && size > 0) {
                    const size_t part = std::min(size, writeSize - buffered);
                    memcpy(buffer.get() + buffered, data, part);
                    buffered += part;
                    data += part;
                    size -= part;
                    if (buffered < writeSize) continue;
                    buffered = 0;
                    const int64_t begin = now();
                    if (!file.write(buffer.get(), writeSize)) return false;
                    times.add(writeSize, now() - begin);
                }
                last = now();
                return true;
            });
        const int64_t finish = now();
        file.close();
        sceIoRemove(path.c_str());
        if (job.stop) return;
        const bool enough = end == rb::FetchEnd::Complete || end == rb::FetchEnd::Stopped;
        if (!enough) {
            job.note(format("%s after %llu bytes and %lld ms (%s)", name_of(end), ull(bytes), ms(finish - start), signal().c_str()));
            if (end != rb::FetchEnd::Offline && end != rb::FetchEnd::ServerBusy) return job.note("FAIL");
            continue;
        }
        const int64_t time = std::max<int64_t>(finish - first, 1);
        job.note("RESULT " + speed(bytes, time) + format(": %llu bytes in %lld ms, first byte after %lld ms, longest wait %lld ms, "
                 "%u bytes at a time, receive buffer %d", ull(bytes), ms(time), ms(first - start), ms(longestGap),
                 static_cast<unsigned>(bytes / std::max<uint64_t>(chunks, 1)), seenReceiveBuffer.load()));
        if (step.write)
            job.note(describe(times) + format(", %d%% of the time", static_cast<int>(times.total() * 100 / time)));
        job.note(signal() + ", " + memory());
        return;
    }
    job.note("FAIL gave up after 10 tries");
}

// The whole file, with records on the stick, so that any stop goes on from there. cutAt: ends once there, as if the app was closed.
class Download {
public:
    enum class End { Complete, Cut, Failed };

    Download(Job& job, const Run& run)
        : job_(job), run_(run), base_(dataFolder + "/" + std::string(testPrefix) + run.name), buffer_(make_buffer(writeSize)) {}

    End receive(uint64_t cutAt) {
        if (!open()) return End::Failed;
        meter_.begin(now());
        const auto http = rb::curl_http(rootsPath, &job_.stop);
        int64_t trouble = 0;  // since when nothing came
        for (int failures = 0;;) {
            const uint64_t before = position();
            bool cut = false;
            rb::FetchEnd end = rb::FetchEnd::Offline;
            if (join(job_)) {
                job_.phase = "downloading";
                bool first = true;
                end = http->fetch({.url = run_.url,
                                   .bearer = run_.bearer,
                                   .offset = before,
                                   .expectedSize = run_.size,
                                   .stop = &job_.stop,
                                   .validator = &validator_,
                                   .keepGoing = [&] { return !(cut = cutAt > 0 && position() >= cutAt); }},
                                  [&](const char* data, size_t size) {
                                      if (first && before > 0) job_.note(format("going on from %llu", ull(before)));
                                      if (first && trouble)
                                          job_.note(format("back after %lld s without data", ms(now() - trouble) / 1000));
                                      first = false;
                                      trouble = 0;
                                      return add(data, size);
                                  });
            }
            if (end == rb::FetchEnd::Complete) break;
            if (cut) {
                job_.note(format("cut on purpose at %llu; the stick is sure of %llu", ull(position()), ull(flushed_)));
                return End::Cut;
            }
            if (end == rb::FetchEnd::Stopped || job_.stop) {
                job_.note(format("stopped at %llu; the next start goes on from %llu", ull(position()), ull(flushed_)));
                return End::Failed;
            }
            if (position() > before) failures = 0;
            if (end == rb::FetchEnd::Changed && before > 0) {
                job_.note("the file changed on the server: starting over");
                if (!start_over()) return End::Failed;
                continue;
            }
            if (end != rb::FetchEnd::Offline && end != rb::FetchEnd::ServerBusy) {
                job_.note(std::string("FAIL ") + name_of(end));
                return End::Failed;
            }
            meter_.failed(now());
            if (!trouble) trouble = now();
            const int seconds = probe::retry_seconds(failures++);
            job_.note(format("%s at %llu (%s): trying again in %d s", name_of(end), ull(position()), signal().c_str(), seconds));
            // A full signal with no answers for minutes was seen on this console: every third failure in a row joins anew.
            if (failures % 3 == 0) {
                job_.note("joining Wi-Fi again");
                leave();
            }
            job_.phase = "waiting to try again";
            if (!job_.wait(seconds)) return End::Failed;
        }
        if (!write_buffer() || !flush()) return stick_failed();
        file_.close();
        job_.note("RESULT " + speed(meter_.receiving()) + " while receiving, " + speed(meter_.overall(now())) + " with pauses");
        job_.note("writing: " + describe(times_));
        job_.note(format("making it safe every 8 MB: %d times, %lld ms on average, %lld ms at most", flushes_.count(),
                         ms(flushes_.average()), ms(flushes_.longest())));
        if (hash_.finish() != run_.sha1) {
            remove_records();
            job_.note("FAIL the SHA-1 of the bytes received is wrong");
            return End::Failed;
        }
        return End::Complete;
    }

    void check_file() {
        job_.phase = "reading the file back";
        job_.position = 0;
        const int64_t start = now();
        Sha1 hash;
        uint64_t size = 0;
        File file(base_ + ".part", PSP_O_RDONLY);
        for (;;) {
            if (job_.stop) return job_.note("stopped while reading back; the next start reads it again");
            const int got = file.read(buffer_.get(), writeSize);
            if (got < 0) return job_.note("FAIL could not read the file back");
            if (got == 0) break;
            hash.add(buffer_.get(), static_cast<size_t>(got));
            size += static_cast<uint64_t>(got);
            job_.position = size;
        }
        file.close();
        remove_records();
        if (size != run_.size || hash.finish() != run_.sha1) return job_.note("FAIL the file on the stick is wrong");
        job_.note("PASS the file on the stick is right, read and hashed at " + speed(size, now() - start));
        sceIoRemove((base_ + ".part").c_str());
    }

private:
    std::string record(uint64_t slot) const { return base_ + (slot % 2 ? ".pos1" : ".pos0"); }
    uint64_t position() const { return written_ + buffered_; }
    End stick_failed() {
        job_.note("FAIL could not write to the stick");
        return End::Failed;
    }
    void remove_records() {
        for (int slot = 0; slot < 2; ++slot) sceIoRemove(record(static_cast<uint64_t>(slot)).c_str());
    }

    bool open() {
        std::optional<Position> saved;
        for (int slot = 0; slot < 2; ++slot)
            if (const auto text = read_small(record(static_cast<uint64_t>(slot)), 4096))
                saved = probe::newest(saved, probe::position_from(*text));
        const uint64_t partSize = size_of(base_ + ".part").value_or(0);
        uint64_t at = probe::resume_at(saved, run_, partSize);
        if (at > 0 && !hash_.load(saved->hash)) at = 0;
        const auto space = free_space();
        const uint64_t available = space.value_or(0) + partSize, needed = run_.size + 16 * MiB;
        if (!space || available < needed || run_.size > probe::largestFile) {
            job_.note("FAIL no room on the stick: " + megabytes(available) + ", needs " + megabytes(needed));
            return false;
        }
        if (at == 0) return start_over();
        if (!file_.open(base_ + ".part", PSP_O_WRONLY) || !file_.seek(at)) return stick_failed() == End::Complete;
        written_ = flushed_ = at;
        sequence_ = saved->sequence;
        validator_ = saved->validator;
        job_.position = at;
        job_.note(format("the part file has %llu bytes, %llu of them are sure", ull(partSize), ull(at)));
        return true;
    }
    bool start_over() {
        remove_records();
        if (!file_.open(base_ + ".part", PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC)) return stick_failed() == End::Complete;
        hash_ = Sha1();
        validator_.clear();
        written_ = flushed_ = sequence_ = 0;
        buffered_ = 0;
        job_.position = 0;
        job_.note("starting from the beginning");
        return true;
    }
    bool add(const char* data, size_t size) {
        meter_.add(size, now());
        job_.received += static_cast<uint32_t>(size);
        while (size > 0) {
            const size_t part = std::min(size, writeSize - buffered_);
            memcpy(buffer_.get() + buffered_, data, part);
            buffered_ += part;
            data += part;
            size -= part;
            if (buffered_ < writeSize) continue;
            if (!write_buffer()) return false;
            if (written_ - flushed_ >= flushEvery && !flush()) return false;
        }
        job_.position = position();
        return true;
    }
    bool write_buffer() {
        if (buffered_ == 0) return true;
        hash_.add(buffer_.get(), buffered_);
        const int64_t start = now();
        if (!file_.write(buffer_.get(), buffered_)) return false;
        times_.add(buffered_, now() - start);
        written_ += buffered_;
        buffered_ = 0;
        return true;
    }
    // Only called with an empty buffer. The bytes reach the stick before the record that counts on them.
    bool flush() {
        const int64_t start = now();
        if (!file_.close()) return false;
        sceIoSync(device.c_str(), 0);
        const std::string text = probe::to_text({.sequence = ++sequence_,
                                                 .offset = written_,
                                                 .size = run_.size,
                                                 .sha1 = run_.sha1,
                                                 .validator = validator_,
                                                 .hash = hash_.save()});
        File file(record(sequence_), PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC);
        if (!file.is_open() || !file.write(text.data(), text.size()) || !file.close()) return false;
        if (!file_.open(base_ + ".part", PSP_O_WRONLY) || !file_.seek(written_)) return false;
        flushed_ = written_;
        flushes_.add(0, now() - start);
        return true;
    }

    Job& job_;
    const Run& run_;
    const std::string base_;
    const Buffer buffer_;
    File file_;
    Sha1 hash_;
    std::string validator_;
    probe::Meter meter_;
    probe::WriteTimes times_, flushes_;
    uint64_t written_ = 0, flushed_ = 0, sequence_ = 0;
    size_t buffered_ = 0;
};

void run_full(Job& job, const Run& run, const Step& step) {
    wantedReceiveBuffer = step.receiveBuffer;
    job.size = run.size;
    job.note(battery());
    // Two halves, each with a Download of its own: the second one knows only what the first left on the stick.
    auto end = Download(job, run).receive(run.size / 2);
    if (end == Download::End::Failed) return;
    Download rest(job, run);
    if (rest.receive(0) == Download::End::Complete) rest.check_file();
    job.note(battery() + ", " + memory());
}

void run_cover(Job& job) {
    job.phase = "decoding covers";
    constexpr int width = 126, height = 190;
    constexpr size_t largest = 8 * MiB;
    for (const char* name : {"cover-600x900.png", "cover-1000x1500.png"}) {
        if (job.stop) return;
        const std::string path = dataFolder + "/" + name;
        const auto size = size_of(path);
        if (!size) {
            job.note(std::string("FAIL data/") + name + " is missing: psp_probe_files.py makes it with --cover");
            continue;
        }
        if (*size == 0 || *size > largest) {
            job.note(std::string("FAIL data/") + name + " is empty or larger than 8 MB");
            continue;
        }
        const int64_t start = now();
        const auto file = read_small(path, static_cast<size_t>(*size));
        const int64_t reading = now() - start;
        if (!file || file->size() != *size) {
            job.note(std::string("FAIL could not read data/") + name);
            continue;
        }
        const CoverCost cost = measure_cover(*file, width, height);
        if (!cost.error.empty()) {
            job.note(std::string("FAIL ") + name + ": " + cost.error + ", " + memory());
            continue;
        }
        job.note(format("RESULT %d x %d, %u KB: read %lld ms, decoded %lld ms, scaled to %d x %d %lld ms; most memory %u KB, and %u KB "
                        "for the file", cost.width, cost.height, static_cast<unsigned>(*size / KiB), ms(reading), ms(cost.decoding),
                        width, height, ms(cost.scaling), static_cast<unsigned>(cost.most / KiB), static_cast<unsigned>(*size / KiB)));
    }
    job.note(memory());
}

// Downloads one file over and over without keeping it.
class Endless {
public:
    static constexpr int64_t second = 1000000;

    Endless(Job& job, const Run& run, bool announce, int details, int silenceLines)
        : job_(job), run_(run), announce_(announce), silenceLines_(silenceLines) {
        detailsLeft = details;
    }
    ~Endless() { detailsLeft = -1; }
    Endless(const Endless&) = delete;
    Endless& operator=(const Endless&) = delete;

    // Goes on until `going(now)` is false. It is asked several times a second from the first byte on, except while Wi-Fi is joined.
    void run(const std::function<bool(int64_t)>& going) {
        constexpr int retrySeconds = 5;
        const int64_t begun = now();
        bool over = false;
        const auto poll = [&] {
            const int64_t time = now();
            if (over || job_.stop) return false;
            if (announce_ && time >= nextAnnounce_ && netUp && has_address()) {
                nextAnnounce_ = time + 60 * second;
                announce();
            }
            if (first_ != 0) return !(over = !going(time));
            if (time - begun < 300 * second) return true;
            job_.note("FAIL nothing came in the first 5 minutes");
            return !(over = true);
        };
        const auto http = rb::curl_http(rootsPath, &job_.stop);
        for (int failures = 0; poll();) {
            const uint64_t before = bytes_;
            rb::FetchEnd end = rb::FetchEnd::Offline;
            const bool joining = !(netUp && has_address());
            if (joining && joined_) silences_.joining();
            if (join(job_)) {
                if (joining) ++joins_;
                // Wi-Fi can still be up from the step before.
                if (!joined_) silences_.begin(start_ = now());
                joined_ = true;
                if (!server_ || !router_) find_addresses();
                job_.phase = "downloading";
                uint64_t position = 0;
                silences_.connecting(now());
                end = http->fetch({.url = run_.url,
                                   .bearer = run_.bearer,
                                   .expectedSize = run_.size,
                                   .stop = &job_.stop,
                                   .keepGoing = poll},
                                  [&](const char*, size_t size) {
                                      last_ = now();
                                      if (first_ == 0) first_ = last_;
                                      report(silences_.data(last_));
                                      bytes_ += size;
                                      position += size;
                                      job_.received += static_cast<uint32_t>(size);
                                      job_.position = static_cast<uint32_t>(position);
                                      return true;
                                  });
            }
            if (over || job_.stop) break;
            if (end == rb::FetchEnd::Complete) {
                ++files_;
                failures = 0;
                continue;
            }
            if (end != rb::FetchEnd::Offline && end != rb::FetchEnd::ServerBusy) {
                job_.note(std::string("FAIL ") + name_of(end));
                break;
            }
            ++breaks_;
            if (bytes_ > before) failures = 0;
            job_.note_detail(format("%s (%s): trying again in %d s", name_of(end), signal().c_str(), retrySeconds));
            if (++failures % 3 == 0) {
                job_.note_detail("joining Wi-Fi again");
                leave();
            }
            job_.phase = "waiting to try again";
            for (const int64_t until = now() + retrySeconds * second; now() < until && poll();) sceKernelDelayThread(100000);
        }
        if (joined_) report(silences_.end(now()), true);
    }

    void note_summary() {
        const std::string sent =
            announce_ ? format(", %d datagrams sent, %d not (last error %d)", sent_, unsent_, lastError_) : std::string(", nothing sent");
        job_.note(format("%d silences of 20 s or more, %lld s together, the longest %lld s; %d of them with joining Wi-Fi again",
                         silences_.count(), ms(silences_.total()) / 1000, ms(silences_.longest()) / 1000, silences_.joined_count()) +
                  (silences_.open() ? format("; one more was still open at the end, after %lld s", ms(silences_.open()) / 1000) : ""));
        job_.note(format("%d whole downloads, %d broken off, Wi-Fi joined %d times", files_, breaks_, joins_) + sent);
    }
    uint64_t bytes() const { return bytes_; }
    int64_t first() const { return first_; }  // 0 until something came
    int64_t last() const { return last_; }
    probe::Silences& silences() { return silences_; }

private:
    void report(const std::optional<probe::Silences::Silence>& silence, bool atEnd = false) {
        if (!silence || silenceLines_ == 0) return;
        --silenceLines_;
        const auto seconds = [&](int64_t time) { return ms(time - start_) / 1000; };
        job_.note(format("silence of %lld s, from %lld to %lld s after the start, ", ms(silence->length) / 1000, seconds(silence->from),
                         seconds(silence->from + silence->length)) +
                  (silence->joined ? "Wi-Fi was joined again" : "without joining Wi-Fi again") +
                  (atEnd ? ", still silent at the end" : "") + "; " +
                  (announce_ ? probe::contact_text("datagram", silence->datagrams, silence->datagramBefore) + "; " : std::string()) +
                  probe::contact_text("new connection", silence->connections, silence->connectionBefore) +
                  (silenceLines_ == 0 ? " (later ones are only counted)" : ""));
    }
    // Also when nothing will be sent, so that both halves of the test do the same.
    void find_addresses() {
        job_.phase = "looking up the server";
        if (!server_) {
            const struct hostent* host = gethostbyname(probe::host_of(run_.url).c_str());
            if (host && host->h_addr_list && host->h_addr_list[0] && host->h_length == 4)
                memcpy(server_.emplace().data(), host->h_addr_list[0], 4);
        }
        if (!router_) {
            union SceNetApctlInfo info = {};
            if (sceNetApctlGetInfo(PSP_NET_APCTL_INFO_GATEWAY, &info) == 0) {
                info.gateway[sizeof info.gateway - 1] = '\0';
                router_ = psp::parse_ipv4(info.gateway);
            }
        }
        if (announce_ && (!server_ || !router_))
            job_.note_detail(std::string("no address to announce to: ") + (server_ ? "" : "server ") + (router_ ? "" : "router"));
    }
    void announce() {
        const int before = sent_;
        for (const auto& address : {server_, router_}) {
            if (!address) continue;
            int error = 0;
            const int s = socket(AF_INET, SOCK_DGRAM, 0);
            if (s < 0) {
                error = errno;
            } else {
                const int one = 1;
                setsockopt(s, SOL_SOCKET, SO_NONBLOCK, &one, sizeof one);
                struct sockaddr_in to = {};
                to.sin_len = sizeof to;
                to.sin_family = AF_INET;
                to.sin_port = htons(9);  // "discard"
                memcpy(&to.sin_addr, address->data(), 4);
                if (sendto(s, "hello", 5, 0, reinterpret_cast<struct sockaddr*>(&to), sizeof to) != 5) error = errno ? errno : -1;
                close(s);
            }
            ++(error ? unsent_ : sent_);
            if (error) lastError_ = error;
        }
        if (sent_ > before) silences_.datagrams(now(), sent_ - before);
    }

    Job& job_;
    const Run& run_;
    const bool announce_;
    int silenceLines_;
    probe::Silences silences_;
    std::optional<psp::Ipv4> server_, router_;
    bool joined_ = false;
    int64_t start_ = 0, first_ = 0, last_ = 0, nextAnnounce_ = 0;
    uint64_t bytes_ = 0;
    int files_ = 0, breaks_ = 0, joins_ = 0, sent_ = 0, unsent_ = 0, lastError_ = 0;
};

void run_announce(Job& job, const Run& run, const Step& step) {
    wantedReceiveBuffer = step.receiveBuffer;
    job.size = run.size;
    const int64_t length = step.minutes * 60 * Endless::second;
    // With a line a minute from the main thread this stays below 100 lines.
    Endless download(job, run, step.announce, 25, 30);
    int64_t end = 0;
    download.run([&](int64_t time) { return (end = time) - download.first() < length; });
    if (download.first() != 0) {
        const int64_t time = std::max(end, download.last()) - download.first();
        job.note("RESULT " + speed(download.bytes(), time) + format(" on average in %lld of %d minutes", ms(time) / 60000, step.minutes));
    }
    download.note_summary();
    job.note(signal() + ", " + memory());
}

// A minute with the screen on, the time asked for with it off, and half a minute with it on again.
void run_screen(Job& job, const Run& run, const Step& step) {
    wantedReceiveBuffer = step.receiveBuffer;
    job.size = run.size;
    enum class Part { Before, Asking, Dark, After } part = Part::Before;
    struct {
        int64_t time = 0;
        uint64_t bytes = 0;
        std::string text() const { return speed(bytes, time); }
    } before, dark, after;
    const int64_t length = step.minutes * 60 * Endless::second;
    int64_t from = 0, silent = 0;
    uint64_t bytesFrom = 0;
    probe::Silences::Part quiet;
    // With a line a minute from the main thread an hour gives about 100 lines.
    Endless download(job, run, false, 15, 15);
    const auto finish = [&](auto& result, int64_t time) {
        result.time = time - from;
        result.bytes = download.bytes() - bytesFrom;
        from = time;
        bytesFrom = download.bytes();
    };
    const auto finish_dark = [&](int64_t time) {
        quiet = download.silences().part(time);
        silent = time - std::max(download.last(), from);
        finish(dark, time);
        job.dark = false;
        part = Part::After;
    };
    download.run([&](int64_t time) {
        switch (part) {
            case Part::Before:
                if (from == 0) from = download.first();
                if (time - from < 60 * Endless::second) return true;
                finish(before, time);
                job.screen = Dark::Waiting;
                job.wake = Wake::None;
                job.darkMinutes = step.minutes;
                job.dark = true;
                part = Part::Asking;
                return true;
            case Part::Asking:
                if (job.screen == Dark::Waiting) return true;
                from = time;
                bytesFrom = download.bytes();
                download.silences().begin_part(time);
                part = Part::Dark;
                return true;
            case Part::Dark:
                if (job.dark && time - from < length) return true;
                finish_dark(time);
                return true;
            case Part::After:
                if (time - from < 30 * Endless::second) return true;
                finish(after, time);
                return false;
        }
        return false;
    });
    if (part == Part::Dark) finish_dark(now());
    job.dark = false;
    if (dark.time == 0) {
        job.note("ended before the screen was turned off");
    } else {
        const bool own = job.screen == Dark::Unavailable;
        const Wake wake = job.wake;
        const char* until = wake == Wake::Button  ? " until a button"
                            : wake == Wake::Sleep ? " until the PSP woke from sleep"
                            : wake == Wake::Limit ? " until the main thread's limit"
                                                  : "";
        const std::string silences = format(", %d silences in that time, %lld s together", quiet.count, ms(quiet.total) / 1000);
        job.note("RESULT " + before.text() + " before, " + dark.text() +
                 (own ? " with the screen left to the PSP's own timer" : " with the screen off") +
                 format(" for %lld of %d minutes%s, ", ms(dark.time) / 60000, step.minutes, until) +
                 (after.time ? after.text() + " after" : std::string("not measured after")));
        if (own)
            job.note("the screen could not be turned off by the program: see the lines above" + silences);
        else if (probe::went_on(dark.bytes, silent, quiet.joined))
            job.note("PASS the download went on with the screen off" + silences);
        else if (quiet.joined)
            job.note("FAIL Wi-Fi had to be joined again with the screen off" + silences);
        else
            job.note(format("FAIL nothing had come for %lld s when the screen came on", ms(silent) / 1000) + silences);
    }
    download.note_summary();
    job.note(battery() + ", " + signal() + ", " + memory());
}

std::string prefix_of(const Step& step, const std::string& run) {
    switch (step.work) {
        case Work::Memory: return format("memory %d MHz: ", step.clock);
        case Work::Stick: return format("stick %d MHz: ", step.clock);
        case Work::Cover: return format("cover %d MHz: ", step.clock);
        case Work::Screen: return "screen off " + run + ": ";
        case Work::Announce: return (step.announce ? "announce " : "no announce ") + run + ": ";
        case Work::Speed:
        case Work::Full: break;
    }
    return (step.work == Work::Full ? "whole " : "speed ") + run + format(" %d MHz", step.clock) +
           (step.write ? " to stick" : " receive only") + (step.receiveBuffer ? ", 64K: " : ", own: ");
}

int worker(SceSize, void* argument) {
    Job& job = **static_cast<Job**>(argument);
    try {
        for (const Step& step : job.item.steps) {
            if (job.stop) break;
            ++job.step;
            job.position = job.size = 0;
            const bool network = probe::uses_network(step.work);
            Run run = network ? job.plan.runs[step.run] : Run();
            job.prefix = prefix_of(step, run.name);
            if (network) {
                if (run.bearer == probe::tokenFile) {
                    if (job.token.empty()) {
                        job.note("FAIL data/token.txt is missing, empty or not a token");
                        continue;
                    }
                    run.bearer = job.token;
                }
                job.note("start " + probe::shown_url(run.url));
            }
            set_clock(job, step.clock);
            switch (step.work) {
                case Work::Memory: run_memory(job); break;
                case Work::Stick: run_stick(job); break;
                case Work::Speed: run_speed(job, run, step); break;
                case Work::Full: run_full(job, run, step); break;
                case Work::Cover: run_cover(job); break;
                case Work::Screen: run_screen(job, run, step); break;
                case Work::Announce: run_announce(job, run, step); break;
            }
        }
    } catch (const std::exception& error) {
        job.note(std::string("FAIL ") + error.what() + ", " + memory());
    }
    job.prefix.clear();
    leave();
    job.done = true;
    sceKernelExitThread(0);
    return 0;
}

std::atomic<bool> exitAsked{false};
int exit_asked(int, int, void*) {
    exitAsked = true;
    return 0;
}
// The events since the main thread last looked.
std::atomic<uint32_t> powerEvents{0};
int power_changed(int, int events, void*) {
    powerEvents |= static_cast<uint32_t>(events);
    return 0;
}
int callback_thread(SceSize, void*) {
    sceKernelRegisterExitCallback(sceKernelCreateCallback("rb-exit", exit_asked, nullptr));
    scePowerRegisterCallback(0, sceKernelCreateCallback("rb-power", power_changed, nullptr));
    sceKernelSleepThreadCB();
    return 0;
}

class App {
public:
    void run() {
        try {
            loop();
        } catch (const std::exception& error) {
            // The screen first: everything after it can fail again. The worker still uses its job, so that is never deleted.
            screen.turn_on();
            Job* const job = job_.release();
            if (job) job->stop = true;
            try {
                note(std::string("FAIL ") + error.what());
            } catch (const std::exception&) {
            }
            for (int i = 0; job && !job->done && i < 200; ++i) sceKernelDelayThread(100000);
        }
    }

private:
    void loop() {
        find_profiles();
        load_plan();
        const bool automatic = plan_.automatic;
        if (automatic) start(items_[0]);
        int64_t lastTick = 0, lastDraw = 0;
        for (;;) {
            finish_job();
            if (waking_.woke(powerEvents.exchange(0), now())) {
                end_dark(Wake::Sleep);
                note("the PSP woke from sleep");
            }
            update_screen();
            if (automatic && !job_) break;
            if (exitAsked) {
                if (!job_) break;
                stop_job("leaving the app");
                // A name lookup or a slow stick can hold the worker for some seconds.
                if (now() - stopAsked_ > 20000000) {
                    note("the worker did not stop in time");
                    (void)job_.release();  // still in use
                    break;
                }
            }
            press();
            log_progress();
            if (now() - lastTick > 1000000) {
                lastTick = now();
                if (job_) scePowerTick(job_->dark ? PSP_POWER_TICK_SUSPEND : PSP_POWER_TICK_ALL);
            }
            if (!screen.is_off() && now() - lastDraw > 200000) {
                lastDraw = now();
                draw();
            }
            sceKernelDelayThread(20000);
        }
    }

    void find_profiles() {
        for (int id = 1; id <= 10; ++id) {
            if (sceUtilityCheckNetParam(id) != 0) continue;
            netData data = {};
            sceUtilityGetNetParam(id, PSP_NETPARAM_NAME, &data);
            data.asString[sizeof data.asString - 1] = '\0';
            profiles_.push_back({id, data.asString});
        }
        note(format("%d Wi-Fi connections saved on this PSP, Wi-Fi switch %s", static_cast<int>(profiles_.size()),
                    sceWlanGetSwitchState() ? "on" : "off"));
    }

    void load_plan() {
        plan_ = {};
        error_.clear();
        if (const auto text = read_small(dataFolder + "/probe.json", probe::maxPlanBytes + 1); !text)
            error_ = "data/probe.json is missing";
        else if (auto plan = probe::parse_plan(*text))
            plan_ = std::move(*plan);
        else
            error_ = plan.error();
        const auto token = read_small(dataFolder + "/" + std::string(probe::tokenFile), 1024);
        token_ = token ? probe::token_from(*token).value_or("") : "";
        items_ = probe::items_for(plan_);
        selected_ = 0;
        note(!error_.empty() ? "FAIL " + error_ : format("probe.json lists %d runs", static_cast<int>(plan_.runs.size())));
        note(token_.empty() ? "no usable data/token.txt" : "data/token.txt has a token");
        changed_ = true;
    }

    // Off only while the worker asks for it and nothing ends.
    void update_screen() {
        const bool dark = job_ && job_->dark && !job_->done && !stopAsked_ && !exitAsked;
        if (!dark) {
            screen.keep_on();
        } else if (job_->screen != Dark::Waiting) {
            if (!probe::dark_too_long(darkSince_, now(), job_->darkMinutes)) return;
            end_dark(Wake::Limit);
            note("FAIL the test did not end the dark part in time");
        } else {
            darkSince_ = now();
            const bool off = screen.turn_off();
            job_->screen = off ? Dark::Off : Dark::Unavailable;
        }
    }

    // The screen comes on before anything else.
    void end_dark(Wake reason) {
        if (job_ && job_->dark && job_->screen != Dark::Waiting) {
            job_->wake = reason;
            job_->dark = false;
        }
        screen.turn_on();
        scePowerTick(PSP_POWER_TICK_ALL);
    }

    void press() {
        SceCtrlData pad = {};
        sceCtrlPeekBufferPositive(&pad, 1);
        const unsigned fresh = pad.Buttons & ~held_;
        held_ = pad.Buttons;
        // While the screen is dark a button only turns it on. HOME is seen when the PSP asks whether to quit.
        if (screen.is_off() || (job_ && job_->dark && job_->screen != Dark::Waiting)) {
            constexpr unsigned any = PSP_CTRL_SELECT | PSP_CTRL_START | PSP_CTRL_UP | PSP_CTRL_RIGHT | PSP_CTRL_DOWN | PSP_CTRL_LEFT |
                                     PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER | PSP_CTRL_TRIANGLE | PSP_CTRL_CIRCLE | PSP_CTRL_CROSS |
                                     PSP_CTRL_SQUARE | PSP_CTRL_HOME;
            if (!(fresh & any)) return;
            end_dark(Wake::Button);
            note("a button turned the screen on");
            return;
        }
        // When the screen refused to come on, each button tries again. It also does its own work: the screen may be on after all.
        if (fresh) screen.turn_on();
        constexpr unsigned known = PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_CROSS | PSP_CTRL_CIRCLE | PSP_CTRL_SQUARE |
                                   PSP_CTRL_TRIANGLE | PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER;
        if (!(fresh & known)) return;
        changed_ = true;
        if (job_) {
            if (fresh & PSP_CTRL_CIRCLE) stop_job("Circle");
            return;
        }
        if (fresh & PSP_CTRL_UP) selected_ = (selected_ + items_.size() - 1) % items_.size();
        if (fresh & PSP_CTRL_DOWN) selected_ = (selected_ + 1) % items_.size();
        if (!profiles_.empty()) {
            if (fresh & PSP_CTRL_LTRIGGER) profile_ = (profile_ + profiles_.size() - 1) % profiles_.size();
            if (fresh & PSP_CTRL_RTRIGGER) profile_ = (profile_ + 1) % profiles_.size();
        }
        if (fresh & PSP_CTRL_SQUARE) {
            if (confirmDelete_) delete_files();
            confirmDelete_ = !confirmDelete_;
            return;
        }
        confirmDelete_ = false;
        if (fresh & PSP_CTRL_TRIANGLE) return load_plan();
        if (fresh & PSP_CTRL_CROSS) start(items_[selected_]);
    }

    void start(const probe::Item& item) {
        const bool network = std::ranges::any_of(item.steps, [](const Step& step) { return probe::uses_network(step.work); });
        if (network && profiles_.empty()) return note("FAIL no Wi-Fi connection is saved in Network Settings");
        job_ = std::make_unique<Job>();
        job_->plan = plan_;
        job_->item = item;
        job_->token = token_;
        if (!profiles_.empty()) job_->profile = profiles_[profile_].id;
        note("start " + item.name + ", " + battery());
        reported_ = now();
        reportedBytes_ = 0;
        speed_ = 0;
        stopAsked_ = 0;
        reports_ = 0;
        psp::dns_set_stop(&job_->stop);
        thread_ = sceKernelCreateThread("rb-probe", worker, workerPriority, workerStack, THREAD_ATTR_USER | THREAD_ATTR_VFPU, nullptr);
        Job* job = job_.get();
        if (thread_ < 0 || sceKernelStartThread(thread_, sizeof job, &job) < 0) {
            note(format("FAIL could not start a thread (0x%08x)", static_cast<unsigned>(thread_)));
            if (thread_ >= 0) sceKernelDeleteThread(thread_);
            psp::dns_set_stop(nullptr);
            job_.reset();
        }
    }
    void stop_job(const char* reason) {
        if (stopAsked_) return;
        stopAsked_ = now();
        job_->stop = true;
        note(std::string("stop asked: ") + reason);
    }
    void finish_job() {
        if (!job_ || !job_->done) return;
        sceKernelWaitThreadEnd(thread_, nullptr);
        sceKernelDeleteThread(thread_);
        psp::dns_set_stop(nullptr);
        note(stopAsked_ ? format("stopping took %lld ms", ms(now() - stopAsked_)) : "finished " + job_->item.name + ", " + battery());
        job_.reset();
        changed_ = true;
    }

    // Written from this thread, so the log goes on while the other one waits for the network.
    void log_progress() {
        if (!job_ || now() - reported_ < 10000000) return;
        const uint32_t received = job_->received;
        const int64_t time = now() - reported_;
        speed_ = uint64_t{received - reportedBytes_} * 1000000 / static_cast<uint64_t>(time);
        reported_ = now();
        reportedBytes_ = received;
        // One line a minute, or fewer in a long test.
        const auto step = static_cast<size_t>(std::max(job_->step.load(), 1) - 1);
        const int minutes = step < job_->item.steps.size() ? job_->item.steps[step].minutes : 0;
        if (++reports_ % (6 * probe::minutes_between_lines(minutes)) == 0) note("now: " + progress() + ", " + battery());
    }
    std::string progress() const {
        std::string text = format("step %d of %d, %s", job_->step.load(), static_cast<int>(job_->item.steps.size()), job_->phase.load());
        if (const uint64_t size = job_->size)
            text += format(", %llu of %llu KB", ull(uint64_t{job_->position} / 1000), ull(size / 1000));
        return text + ", " + speed(speed_);
    }

    void delete_files() {
        const SceUID folder = sceIoDopen(dataFolder.c_str());
        if (folder < 0) return note("FAIL could not list the data folder");
        std::vector<std::string> names;
        for (;;) {
            SceIoDirent entry;
            memset(&entry, 0, sizeof entry);  // the PSP reads a pointer from it
            if (sceIoDread(folder, &entry) <= 0) break;
            if (std::string_view(entry.d_name).starts_with(testPrefix)) names.push_back(entry.d_name);
        }
        sceIoDclose(folder);
        for (const std::string& name : names)
            note((sceIoRemove((dataFolder + "/" + name).c_str()) >= 0 ? "deleted " : "FAIL could not delete ") + name);
        if (names.empty()) note("no test files to delete");
    }

    void line(int row, const std::string& text, u32 color) {
        constexpr size_t columns = 67;
        std::string padded = text.substr(0, columns);
        padded.resize(columns, ' ');
        pspDebugScreenSetXY(0, row);
        pspDebugScreenSetTextColor(color);
        pspDebugScreenPrintData(padded.data(), static_cast<int>(padded.size()));
    }
    void draw() {
        constexpr int rows = 34;
        constexpr u32 white = 0xffffffff, grey = 0xffa0a0a0, yellow = 0xff80ffff, blue = 0xffffc080, red = 0xff6060ff,
                      green = 0xff80ff80;
        if (job_) line(1, progress() + (stopAsked_ ? ", stopping" : ""), blue);
        if (!changed_ && logFile.count() == drawnLines_) return;
        changed_ = false;
        drawnLines_ = logFile.count();
        int row = 0;
        line(row++, "RomMBridge PSP download test", white);
        if (!job_)
            line(row, profiles_.empty() ? "No Wi-Fi connection saved in Network Settings"
                                        : "L/R  Wi-Fi: " + std::to_string(profiles_[profile_].id) + " " + profiles_[profile_].name,
                 blue);
        ++row;
        line(row++, job_             ? "Circle: stop"
                    : confirmDelete_ ? "Square again: delete the test files"
                                     : "Cross: start  Square: delete test files  Triangle: read again", white);
        if (!error_.empty()) line(row++, error_, red);
        for (size_t i = 0; i < items_.size() && row < rows / 2; ++i)
            line(row++, (i == selected_ ? "> " : "  ") + items_[i].name, i == selected_ ? yellow : grey);
        line(row++, "", white);
        // Long lines go on in the next row.
        std::vector<std::pair<std::string, u32>> wrapped;
        for (const std::string& text : logFile.last(static_cast<size_t>(rows))) {
            const u32 color = text.find("FAIL") != text.npos                                      ? red
                              : text.find("PASS") != text.npos || text.find("RESULT") != text.npos ? green
                                                                                                   : grey;
            for (size_t at = 0; at < text.size(); at += 66) wrapped.push_back({(at ? " " : "") + text.substr(at, 66), color});
        }
        const size_t room = static_cast<size_t>(rows - row);
        for (size_t i = wrapped.size() > room ? wrapped.size() - room : 0; i < wrapped.size(); ++i)
            line(row++, wrapped[i].first, wrapped[i].second);
        while (row < rows) line(row++, "", grey);
    }

    struct Profile {
        int id;
        std::string name;
    };
    std::vector<Profile> profiles_;
    size_t profile_ = 0;
    probe::Plan plan_;
    std::string token_, error_;
    std::vector<probe::Item> items_;
    size_t selected_ = 0;
    bool confirmDelete_ = false, changed_ = true;
    unsigned held_ = 0;
    int drawnLines_ = 0, reports_ = 0;
    std::unique_ptr<Job> job_;
    SceUID thread_ = -1;
    int64_t stopAsked_ = 0, reported_ = 0, darkSince_ = 0;
    probe::Waking waking_;
    uint32_t reportedBytes_ = 0;
    uint64_t speed_ = 0;
};

}  // namespace

int main(int argc, char* argv[]) {
    const SceUID callbacks = sceKernelCreateThread("rb-callbacks", callback_thread, 0x11, 0x1000, THREAD_ATTR_USER, nullptr);
    if (callbacks >= 0) sceKernelStartThread(callbacks, 0, nullptr);
    pspDebugScreenInit();
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_DIGITAL);

    // "ms0:/PSP/GAME/ROMMBRIDGEPROBE/EBOOT.PBP", or ef0: on a PSP Go.
    const std::string self = argc > 0 && argv[0] ? argv[0] : "";
    const size_t slash = self.rfind('/');
    appFolder = slash == self.npos ? "ms0:/PSP/GAME/ROMMBRIDGEPROBE" : self.substr(0, slash);
    device = appFolder.substr(0, appFolder.find(':') + 1);
    dataFolder = appFolder + "/data";
    rootsPath = appFolder + "/assets/roots.pem";
    sceIoMkdir(dataFolder.c_str(), 0777);

    note("---- start");
    note(format("PSP model %d (0 = 1000, 1 = 2000, 2 = 3000, 4 = Go), firmware %08x, folder %s", kuKernelGetModel(),
                static_cast<unsigned>(sceKernelDevkitVersion()), appFolder.c_str()));
    note(battery() + ", " + memory());
    psp::net_set_log([](const char* line) { note_detail(std::string("net: ") + line); });
    psp::dns_set_log([](const char* line) { note_detail(std::string("dns: ") + line); });

    App().run();
    // More tries than the loop had time for. Does nothing when the screen is on.
    for (int i = 0; i < 10; ++i) {
        screen.turn_on();
        sceKernelDelayThread(20000);
    }

    // The largest block says how much memory an app like this one would have.
    size_t low = 0, high = 64 * MiB;
    while (high - low > 64 * KiB) {
        const size_t middle = (low + high) / 2;
        void* volatile block = malloc(middle);  // or the compiler leaves it out
        (block ? low : high) = middle;
        free(block);
    }
    note(format("---- end, largest block the heap can give: %u KB", static_cast<unsigned>(low / KiB)));
    sceKernelExitGame();
    return 0;
}
