// The PS3 download test (docs/ps3-download-test.md). It runs what data/probe.json lists and writes data/probe.log.
// "Turn off the PS3" is a test of its own, which never starts by itself.
// It never shows or logs a token, or an address's query.
#include "hold.hpp"
#include "probe_plan.hpp"
#include "rsxutil.h"

#include <io/pad.h>
#include <malloc.h>
#include <mbedtls/chachapoly.h>
#include <mbedtls/gcm.h>
#include <mbedtls/sha1.h>
#include <mbedtls/x509_crt.h>
#include <net/net.h>
#include <net/netctl.h>
#include <net/netdb.h>
#include <sys/file.h>
#include <sys/process.h>
#include <sys/systime.h>
#include <sys/thread.h>
#include <sysmodule/sysmodule.h>
#include <sysutil/sysutil.h>
#include <sysutil/video.h>
#include <unistd.h>

#include <atomic>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>

namespace {
void* measured_malloc(size_t size);
void* measured_realloc(void* old, size_t size);
}  // namespace
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STBI_MALLOC(size) measured_malloc(size)
#define STBI_REALLOC(old, size) measured_realloc(old, size)
#define STBI_FREE(data) free(data)
#include <stb_image.h>

SYS_PROCESS_PARAM(1001, 0x100000);

namespace {

using probe::HeldButton;
using probe::Hold;
using probe::Kind;
using probe::Position;
using probe::Run;

const std::string appFolder = "/dev_hdd0/game/" RB_APP_ID "/USRDIR";
const std::string dataFolder = appFolder + "/data";
const std::string planPath = dataFolder + "/probe.json";
const std::string rootsPath = appFolder + "/assets/roots.pem";
// Every file a run makes starts with this, and Square deletes nothing else.
constexpr std::string_view testPrefix = "test-";

constexpr size_t MiB = 1024 * 1024;
constexpr uint64_t flushEvery = 64 * MiB;
constexpr int coverColumns = 6;

const u8 font[] = {
#include "fontdata.h"
};

int64_t now() { return sysGetSystemTime(); }
long long ms(int64_t time) { return time / 1000; }

template <typename... Values>
__attribute__((format(printf, 1, 0))) std::string format(const char* pattern, Values... values) {
    char text[400];
    std::snprintf(text, sizeof text, pattern, values...);
    return text;
}
std::string speed(uint64_t bytesPerSecond) { return format("%.2f MB/s", static_cast<double>(bytesPerSecond) / 1e6); }
std::string megabytes(uint64_t bytes) { return format("%.1f MB", static_cast<double>(bytes) / 1e6); }

// Free memory outside the heap. The heap gives most of what it frees back, so this follows real use.
uint32_t free_memory() {
    struct {
        u32 total, available;
    } info = {};
    lv2syscall1(352, reinterpret_cast<u64>(&info));  // sys_memory_get_user_memory_size
    return info.available;
}
std::atomic<uint32_t> lowestMemory{UINT32_MAX};
void note_memory() { lowestMemory = std::min(lowestMemory.load(), free_memory()); }
void* measured_malloc(size_t size) {
    void* data = malloc(size);
    note_memory();
    return data;
}
void* measured_realloc(void* old, size_t size) {
    void* data = realloc(old, size);
    note_memory();
    return data;
}

// lv2's own calls, which take 64-bit sizes and offsets.
class File {
public:
    File() = default;
    File(const std::string& path, s32 flags) { open(path, flags); }
    ~File() { close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    bool open(const std::string& path, s32 flags) {
        close();
        if (sysLv2FsOpen(path.c_str(), flags, &fd_, 0666, nullptr, 0) != 0) fd_ = -1;
        return fd_ >= 0;
    }
    void close() {
        if (fd_ >= 0) sysLv2FsClose(fd_);
        fd_ = -1;
    }
    bool is_open() const { return fd_ >= 0; }
    bool write(const char* data, size_t size) {
        while (size > 0) {
            u64 written = 0;
            if (sysLv2FsWrite(fd_, data, size, &written) != 0 || written == 0) return false;
            data += written;
            size -= written;
        }
        return true;
    }
    // Bytes read, 0 at the end, or -1.
    int64_t read(char* data, size_t size) {
        u64 got = 0;
        return sysLv2FsRead(fd_, data, size, &got) == 0 ? static_cast<int64_t>(got) : -1;
    }
    bool cut_to(uint64_t size) {
        u64 position = 0;
        return sysLv2FsFtruncate(fd_, size) == 0 && sysLv2FsLSeek64(fd_, size, SEEK_SET, &position) == 0 &&
               position == size;
    }
    bool sync() { return sysLv2FsFsync(fd_) == 0; }

private:
    s32 fd_ = -1;
};

std::optional<uint64_t> size_of(const std::string& path) {
    sysFSStat info;
    if (sysLv2FsStat(path.c_str(), &info) != 0) return {};
    return static_cast<uint64_t>(info.st_size);
}
std::optional<std::string> read_small(const std::string& path, size_t limit) {
    File file(path, SYS_O_RDONLY);
    if (!file.is_open()) return {};
    std::string text(limit, '\0');
    size_t size = 0;
    while (size < limit) {
        const int64_t got = file.read(text.data() + size, limit - size);
        if (got < 0) return {};
        if (got == 0) break;
        size += static_cast<size_t>(got);
    }
    text.resize(size);
    return text;
}
std::optional<uint64_t> free_space() {
    u32 blockSize = 0;
    u64 blocks = 0;
    if (sysFsGetFreeSize(dataFolder.c_str(), &blockSize, &blocks) != 0) return {};
    return static_cast<uint64_t>(blockSize) * blocks;
}

std::string time_stamp() {
    u64 seconds = 0, nanoseconds = 0;
    sysGetCurrentTime(&seconds, &nanoseconds);
    const time_t time = static_cast<time_t>(seconds);
    struct tm parts = {};
    gmtime_r(&time, &parts);
    char text[32];
    strftime(text, sizeof text, "%Y-%m-%d %H:%M:%SZ", &parts);
    return text;
}

// Each line is on the disk before add returns, so a crash or a power-off can be read back later.
class Log {
public:
    void open() { file_.open(dataFolder + "/probe.log", SYS_O_WRONLY | SYS_O_CREAT | SYS_O_APPEND); }
    void close() { file_.close(); }
    // False when the line isn't on the disk.
    bool add(const std::string& text) {
        const std::string line = time_stamp() + "  " + text;
        const std::lock_guard lock(mutex_);
        lines_.push_back(line.substr(11));
        if (lines_.size() > 60) lines_.pop_front();
        return file_.is_open() && file_.write((line + "\n").data(), line.size() + 1) && file_.sync();
    }
    std::vector<std::string> last(size_t count) {
        const std::lock_guard lock(mutex_);
        return {lines_.end() - static_cast<long>(std::min(count, lines_.size())), lines_.end()};
    }

private:
    std::mutex mutex_;
    std::deque<std::string> lines_;
    File file_;
};
Log logFile;
void note(const std::string& text) { logFile.add(text); }

std::string network() {
    s32 state = -1;
    net_ctl_info info = {};
    netCtlGetState(&state);
    const bool link = netCtlGetInfo(NET_CTL_INFO_LINK, &info) == 0 && info.link == NET_CTL_LINK_CONNECTED;
    return format("cable %s, network state %d (3 = ready)", link ? "in" : "out", static_cast<int>(state));
}

// Once, because the test that turns the PS3 off does it early.
void end_network() {
    static bool ended = false;
    if (ended) return;
    ended = true;
    netCtlTerm();
    netDeinitialize();
}

// Turns the PS3 off and usually doesn't come back. This is sys_sm_shutdown: 0x1100 is off, and other numbers restart.
int turn_off() {
    lv2syscall4(379, 0x1100, 0, 0, 0);
    return_to_user_prog(int);
}

const char* name_of(rb::FetchEnd end) {
    switch (end) {
        case rb::FetchEnd::Complete: return "complete";
        case rb::FetchEnd::Offline: return "no connection";
        case rb::FetchEnd::BadCertificate: return "the server's certificate was refused";
        case rb::FetchEnd::Stopped: return "stopped";
        case rb::FetchEnd::SinkFailed: return "could not write to the disk";
        case rb::FetchEnd::Unauthorized: return "the server refused the token (401)";
        case rb::FetchEnd::Missing: return "the server does not have the file";
        case rb::FetchEnd::ServerBusy: return "the server is busy or sent a web page";
        case rb::FetchEnd::Changed: return "not the expected file or size";
        case rb::FetchEnd::Redirected: return "the server redirected";
    }
    return "?";
}
const char* name_of(rb::Net end) {
    switch (end) {
        case rb::Net::Ok: return "ok";
        case rb::Net::Offline: return "no connection";
        case rb::Net::BadCertificate: return "the server's certificate was refused";
        case rb::Net::Stopped: return "stopped";
        case rb::Net::TooLarge: return "too large";
        case rb::Net::Redirected: return "the server redirected";
        case rb::Net::NoMemory: return "out of memory";
    }
    return "?";
}

class Sha1 {
public:
    Sha1() { reset(); }
    void reset() {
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

struct Picture {
    std::vector<u32> pixels;
    bool logged = false;
};

// One run on its own thread. The main thread reads the atomics; picture belongs to it once done is set.
struct Job {
    explicit Job(const Run& wanted) : run(wanted) {}
    const Run run;
    std::atomic<bool> stop{false}, done{false};
    std::atomic<uint64_t> position{0}, received{0}, receiving{0};
    std::atomic<const char*> phase{"starting"};
    std::unique_ptr<Picture> picture;
    sys_ppu_thread_t thread = 0;

    void note(const std::string& text) const { ::note(run.name + ": " + text); }
    // False when stopped.
    bool wait(int seconds) const {
        for (int i = 0; i < seconds * 10 && !stop; ++i) usleep(100000);
        return !stop;
    }
};

class Download {
public:
    explicit Download(Job& job)
        : job_(job), run_(job.run), base_(dataFolder + "/" + std::string(testPrefix) + run_.name), buffer_(MiB) {}

    // Downloads the whole file and compares the SHA-1 of the bytes received.
    bool receive(rb::Http& http) {
        if (!open()) return false;
        meter_.begin(now());
        const int64_t start = now();
        for (int failures = 0;;) {
            const uint64_t before = position();
            job_.phase = "downloading";
            resuming_ = before > 0 && before < run_.size;
            const auto sink = [this](const char* data, size_t size) { return add(data, size); };
            const rb::FetchEnd end = http.fetch({.url = run_.url,
                                                 .bearer = run_.bearer,
                                                 .offset = before,
                                                 .expectedSize = run_.size,
                                                 .stop = &job_.stop,
                                                 .validator = &validator_},
                                                sink);
            if (end == rb::FetchEnd::Complete) break;
            if (end == rb::FetchEnd::Stopped) {
                job_.note(format("stopped at %llu; the next start goes on from %llu", ull(position()), ull(flushed_)));
                return false;
            }
            if (position() > before) failures = 0;
            if (end == rb::FetchEnd::Changed && before > 0) {
                job_.note("the file changed on the server: starting over");
                if (!start_over()) return false;
                continue;
            }
            if (end != rb::FetchEnd::Offline && end != rb::FetchEnd::ServerBusy) {
                job_.note(std::string("FAIL ") + name_of(end));
                return false;
            }
            meter_.failed(now());
            const int seconds = probe::retry_seconds(failures++);
            job_.note(format("%s at %llu (%s): trying again in %d s", name_of(end), ull(position()), network().c_str(),
                            seconds));
            job_.phase = "waiting to try again";
            if (!job_.wait(seconds)) return false;
        }
        if (!write_buffer() || !flush()) return disk_failed();
        file_.close();
        job_.note(format("all %llu bytes are here. Since this start: %llu bytes in %lld s, %s while receiving, %s with pauses",
                        ull(run_.size), ull(session_), ms(now() - start) / 1000, speed(meter_.receiving()).c_str(),
                        speed(meter_.overall(now())).c_str()));
        if (hash_.finish() != run_.sha1) {
            remove_records();
            job_.note("FAIL the SHA-1 of the bytes received is wrong");
            return false;
        }
        job_.note("the SHA-1 of the bytes received matches");
        return true;
    }

    // Reads the finished file back and renames it.
    void check_file() {
        job_.phase = "reading the file back";
        job_.position = 0;
        const int64_t start = now();
        Sha1 hash;
        uint64_t size = 0;
        File file(base_ + ".part", SYS_O_RDONLY);
        for (;;) {
            if (job_.stop) return job_.note("stopped while reading back; the next start reads it again");
            const int64_t got = file.is_open() ? file.read(buffer_.data(), buffer_.size()) : -1;
            if (got < 0) return job_.note("FAIL could not read the file back");
            if (got == 0) break;
            hash.add(buffer_.data(), static_cast<size_t>(got));
            size += static_cast<uint64_t>(got);
            job_.position = size;
        }
        file.close();
        remove_records();
        if (size != run_.size || hash.finish() != run_.sha1) return job_.note("FAIL the file on the disk is wrong");
        const int64_t time = std::max<int64_t>(now() - start, 1);
        if (sysLv2FsRename((base_ + ".part").c_str(), (base_ + ".bin").c_str()) != 0)
            return job_.note("FAIL could not rename the file");
        job_.note("the file on the disk matches too, read at " + speed(size * 1000000 / static_cast<uint64_t>(time)));
        if (probe::resume_proven(run_.size, highestResume_))
            job_.note("PASS");
        else
            job_.note("FAIL the file is right, but this start never went on from above 4294967296 bytes: run it again");
    }

    void remove_records() {
        for (int slot = 0; slot < 2; ++slot) sysLv2FsUnlink(record(slot).c_str());
    }

private:
    static unsigned long long ull(uint64_t value) { return value; }
    std::string record(uint64_t slot) const { return base_ + (slot % 2 ? ".pos1" : ".pos0"); }
    uint64_t position() const { return written_ + buffered_; }
    bool disk_failed() {
        job_.note("FAIL could not write to the disk");
        return false;
    }

    bool open() {
        sysLv2FsUnlink((base_ + ".bin").c_str());
        std::optional<Position> saved;
        for (int slot = 0; slot < 2; ++slot)
            if (const auto text = read_small(record(slot), 4096))
                saved = probe::newest(saved, probe::position_from(*text));
        const uint64_t partSize = size_of(base_ + ".part").value_or(0);
        uint64_t at = probe::resume_at(saved, run_, partSize);
        if (at > 0 && !hash_.load(saved->hash)) at = 0;

        const auto space = free_space();
        // A start from nothing empties the old part file first.
        const uint64_t available = space.value_or(0) + partSize - at, needed = run_.size - at + 64 * MiB;
        if (!space || available < needed) {
            job_.note("FAIL not enough free space: " + megabytes(available) + ", needs " + megabytes(needed));
            return false;
        }
        job_.note("free space " + megabytes(*space));
        if (at == 0) return start_over();

        if (!file_.open(base_ + ".part", SYS_O_RDWR) || !file_.cut_to(at)) return disk_failed();
        written_ = flushed_ = at;
        sequence_ = saved->sequence;
        validator_ = saved->validator;
        job_.position = at;
        job_.note(format("the part file has %llu bytes, cut back to %llu", ull(partSize), ull(at)));
        return true;
    }
    bool start_over() {
        remove_records();
        if (!file_.open(base_ + ".part", SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC)) return disk_failed();
        hash_.reset();
        validator_.clear();
        written_ = flushed_ = sequence_ = buffered_ = highestResume_ = 0;
        job_.position = 0;
        job_.note("starting from the beginning");
        return true;
    }
    bool add(const char* data, size_t size) {
        if (resuming_) {
            resuming_ = false;
            highestResume_ = std::max(highestResume_, position());
            job_.note(format("going on from %llu", ull(position())));
        }
        meter_.add(size, now());
        session_ += size;
        job_.received += size;
        job_.receiving = meter_.receiving();
        while (size > 0) {
            const size_t part = std::min(size, buffer_.size() - buffered_);
            memcpy(buffer_.data() + buffered_, data, part);
            buffered_ += part;
            data += part;
            size -= part;
            if (buffered_ < buffer_.size()) continue;
            if (!write_buffer()) return false;
            if (written_ - flushed_ >= flushEvery && !flush()) return false;
        }
        job_.position = position();
        return true;
    }
    bool write_buffer() {
        hash_.add(buffer_.data(), buffered_);
        if (!file_.write(buffer_.data(), buffered_)) return false;
        written_ += buffered_;
        buffered_ = 0;
        return true;
    }
    // Only called with an empty buffer. The bytes reach the disk before the record that counts on them.
    bool flush() {
        if (!file_.sync()) return false;
        const std::string text = probe::to_text({.sequence = ++sequence_,
                                                 .offset = written_,
                                                 .size = run_.size,
                                                 .sha1 = run_.sha1,
                                                 .validator = validator_,
                                                 .hash = hash_.save()});
        File file(record(sequence_), SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC);
        if (!file.is_open() || !file.write(text.data(), text.size()) || !file.sync()) return false;
        flushed_ = written_;
        return true;
    }

    Job& job_;
    const Run& run_;
    const std::string base_;
    std::vector<char> buffer_;
    File file_;
    Sha1 hash_;
    std::string validator_;
    probe::Meter meter_;
    uint64_t written_ = 0, flushed_ = 0, sequence_ = 0, session_ = 0, highestResume_ = 0;
    bool resuming_ = false;
    size_t buffered_ = 0;
};

// How fast this console decrypts and hashes in memory, to tell a slow network from slow code.
void note_crypto_speed(const Job& job) {
    constexpr size_t record = 16 * 1024;  // the size of a TLS record
    constexpr int rounds = 128;
    std::vector<unsigned char> data(record);
    const unsigned char key[32] = {}, nonce[12] = {};
    unsigned char tag[16];
    const auto measure = [&](auto work) {
        const int64_t start = now();
        for (int i = 0; i < rounds; ++i) work();
        return speed(uint64_t{record} * rounds * 1000000 / static_cast<uint64_t>(std::max<int64_t>(1, now() - start)));
    };

    // Encrypting takes the same steps as decrypting.
    mbedtls_chachapoly_context chacha;
    mbedtls_chachapoly_init(&chacha);
    mbedtls_chachapoly_setkey(&chacha, key);
    const std::string chachaSpeed = measure([&] {
        mbedtls_chachapoly_encrypt_and_tag(&chacha, record, nonce, nullptr, 0, data.data(), data.data(), tag);
    });
    mbedtls_chachapoly_free(&chacha);

    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);
    mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256);
    const std::string gcmSpeed = measure([&] {
        mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, record, nonce, sizeof nonce, nullptr, 0, data.data(),
                                  data.data(), sizeof tag, tag);
    });
    mbedtls_gcm_free(&gcm);

    Sha1 sha1;
    const std::string sha1Speed = measure([&] { sha1.add(reinterpret_cast<const char*>(data.data()), record); });
    job.note("in memory: ChaCha20-Poly1305 " + chachaSpeed + ", AES-256-GCM " + gcmSpeed + ", SHA-1 " + sha1Speed);
}

void run_download(Job& job, rb::Http& http) {
    note_crypto_speed(job);
    Download download(job);
    if (download.receive(http)) download.check_file();
}

void run_idle(Job& job, rb::Http& http) {
    for (int round = 1; !job.stop; ++round) {
        job.note(format("round %d", round));
        Download download(job);
        if (!download.receive(http)) return;
        download.remove_records();
    }
}

void run_lookup(Job& job) {
    const std::string origin = rb::origin_of(job.run.url);
    const size_t start = origin.find("://") + 3;
    const std::string host = origin.substr(start, origin.rfind(':') - start);
    int count = 0;
    do {
        // A new name each time, because the PS3 may remember earlier answers. The server's "no such name" takes as long.
        const std::string name = format("t%lld-%d.", ms(now()), ++count) + host;
        const std::string before = network();
        job.phase = "looking up a name";
        const int64_t begin = now();
        const bool found = gethostbyname(name.c_str()) != nullptr;
        job.note(format("%s: %s after %lld ms (%s)", name.c_str(), found ? "found" : "not found", ms(now() - begin),
                       before.c_str()));
        job.phase = "waiting 5 s";
    } while (job.wait(5));
}

// Shrinks by averaging, which also reads every pixel of the original.
void draw_cover(Picture& page, const unsigned char* source, int width, int height, int left, int top, int boxWidth,
                int boxHeight) {
    const bool tall = static_cast<int64_t>(width) * boxHeight < static_cast<int64_t>(height) * boxWidth;
    const int w = tall ? std::max(1, width * boxHeight / height) : boxWidth;
    const int h = tall ? boxHeight : std::max(1, height * boxWidth / width);
    left += (boxWidth - w) / 2;
    top += (boxHeight - h) / 2;
    for (int y = 0; y < h; ++y) {
        const int y0 = y * height / h, y1 = std::max(y0 + 1, (y + 1) * height / h);
        for (int x = 0; x < w; ++x) {
            const int x0 = x * width / w, x1 = std::max(x0 + 1, (x + 1) * width / w);
            uint32_t red = 0, green = 0, blue = 0;
            for (int sy = y0; sy < y1; ++sy) {
                const unsigned char* pixel = source + (static_cast<size_t>(sy) * width + x0) * 3;
                for (int sx = x0; sx < x1; ++sx, pixel += 3) {
                    red += pixel[0];
                    green += pixel[1];
                    blue += pixel[2];
                }
            }
            const uint32_t count = static_cast<uint32_t>((x1 - x0) * (y1 - y0));
            page.pixels[static_cast<size_t>(top + y) * display_width + static_cast<size_t>(left + x)] =
                (red / count) << 16 | (green / count) << 8 | blue / count;
        }
    }
}

void run_covers(Job& job, rb::Http& http) {
    lowestMemory = free_memory();
    job.note(format("free memory before %u KB", free_memory() / 1024));
    auto page = std::make_unique<Picture>();
    page->pixels.assign(static_cast<size_t>(display_width) * display_height, 0x00101820);

    const int margin = 40, gap = 16;
    const int boxWidth = (static_cast<int>(display_width) - 2 * margin - (coverColumns - 1) * gap) / coverColumns;
    const int boxHeight = std::min(boxWidth * 3 / 2, (static_cast<int>(display_height) - 2 * margin - gap - 40) / 2);
    int64_t decodeTotal = 0, drawTotal = 0;
    int failed = 0;
    const int count = static_cast<int>(job.run.urls.size());
    for (int i = 0; i < count && !job.stop; ++i) {
        const std::string number = format("cover %d", i + 1);
        job.phase = "downloading covers";
        const int64_t start = now();
        rb::Reply reply;
        const rb::Net net = http.send({.method = "GET",
                                       .url = job.run.urls[static_cast<size_t>(i)],
                                       .body = {},
                                       .bearer = job.run.bearer,
                                       .maxBytes = 8 * MiB},
                                      reply);
        if (net != rb::Net::Ok || reply.status != 200) {
            job.note(format("FAIL %s: %s, status %ld", number.c_str(), name_of(net), reply.status));
            ++failed;
            continue;
        }
        job.phase = "decoding and drawing covers";
        const int64_t received = now();
        const auto* data = reinterpret_cast<const unsigned char*>(reply.body.data());
        const int size = static_cast<int>(reply.body.size());
        int width = 0, height = 0, channels = 0;
        std::unique_ptr<unsigned char, void (*)(void*)> pixels(nullptr, free);
        const bool known = stbi_info_from_memory(data, size, &width, &height, &channels);
        const bool fits = width <= 1000 && height <= 1500;
        if (known && fits) pixels.reset(stbi_load_from_memory(data, size, &width, &height, &channels, 3));
        const int64_t decoded = now();
        if (!pixels) {
            job.note(format("FAIL %s: %d x %d, %s", number.c_str(), width, height,
                            fits ? stbi_failure_reason() : "larger than 1000 x 1500"));
            ++failed;
            continue;
        }
        draw_cover(*page, pixels.get(), width, height, margin + i % coverColumns * (boxWidth + gap),
                   margin + i / coverColumns * (boxHeight + gap), boxWidth, boxHeight);
        const int64_t drawn = now();
        decodeTotal += decoded - received;
        drawTotal += drawn - decoded;
        job.note(format("%s: %d x %d, %d KB, received in %lld ms, decoded in %lld ms, drawn in %lld ms, free memory %u KB",
                       number.c_str(), width, height, size / 1024, ms(received - start), ms(decoded - received),
                       ms(drawn - decoded), free_memory() / 1024));
    }
    if (job.stop) return job.note("stopped");
    const bool pass = failed == 0 && decodeTotal + drawTotal < 2000000;
    job.note(format("%s %d of %d covers: decoding %lld ms, drawing %lld ms, together %lld ms (limit 2000)",
                   pass ? "PASS" : "FAIL", count - failed, count, ms(decodeTotal), ms(drawTotal),
                   ms(decodeTotal + drawTotal)));
    job.note(format("lowest free memory %u KB, after %u KB", lowestMemory.load() / 1024, free_memory() / 1024));
    job.picture = std::move(page);
}

void job_thread(void* argument) {
    Job& job = *static_cast<Job*>(argument);
    try {
        const auto http = rb::curl_http(rootsPath);
        switch (job.run.kind) {
            case Kind::Download: run_download(job, *http); break;
            case Kind::Idle: run_idle(job, *http); break;
            case Kind::Covers: run_covers(job, *http); break;
            case Kind::Lookup: run_lookup(job); break;
        }
    } catch (const std::exception& error) {
        job.note(std::string("FAIL ") + error.what());
    }
    job.done = true;
    sysThreadExit(0);
}

bool exitAsked = false, menuOpen = false;
HeldButton heldCross;
static_assert(HeldButton::ports == MAX_PORT_NUM);
void system_event(u64 status, u64, void*) {
    if (status == SYSUTIL_EXIT_GAME) exitAsked = true;
    if (status == SYSUTIL_MENU_OPEN) {
        menuOpen = true;
        heldCross.forget_all();
    }
    if (status == SYSUTIL_MENU_CLOSE) menuOpen = false;
}

struct Buttons {
    bool up = false, down = false, cross = false, circle = false, square = false, triangle = false;
};
// The buttons that went down since the last call.
Buttons new_presses() {
    static Buttons held[MAX_PORT_NUM];
    Buttons fresh;
    padInfo2 info = {};
    ioPadGetInfo2(&info);
    for (int port = 0; port < MAX_PORT_NUM; ++port) {
        padData data = {};
        if (!(info.port_status[port] & 1) || ioPadGetData(static_cast<u32>(port), &data) != 0) {
            heldCross.forget(static_cast<size_t>(port));
            continue;
        }
        if (data.len == 0) continue;  // nothing changed
        const Buttons down = {data.BTN_UP != 0,     data.BTN_DOWN != 0,   data.BTN_CROSS != 0,
                              data.BTN_CIRCLE != 0, data.BTN_SQUARE != 0, data.BTN_TRIANGLE != 0};
        for (const auto button : {&Buttons::up, &Buttons::down, &Buttons::cross, &Buttons::circle, &Buttons::square,
                                  &Buttons::triangle})
            fresh.*button |= down.*button && !(held[port].*button);
        held[port] = down;
        heldCross.report(static_cast<size_t>(port), down.cross);
    }
    if (menuOpen) heldCross.forget_all();  // the menu gets the buttons
    return fresh;
}

class App {
public:
    void run() {
        check_roots();
        load_plan();
        int64_t lastDraw = 0;
        for (;;) {
            sysUtilCheckCallback();
            finish_job();
            if (exitAsked && !job_) break;
            if (exitAsked) stop_job("leaving the app");
            press(new_presses());
            if (off_ == Off::Asking && hold_.update(heldCross.down(), now())) turn_off_now();
            if (off_ == Off::Called && now() >= noteResultAt_) note_result();
            if (automatic_) start_next();
            log_progress();
            // The PS menu is drawn on our frames, so it needs more of them.
            if (now() - lastDraw >= (menuOpen ? 30000 : 100000)) {
                lastDraw = now();
                draw();
            }
            usleep(10000);
        }
    }

private:
    // Called: the call said yes, but the PS3 is still on. It may be closing its drive, so nothing is written, also when the player
    // leaves then: the log is closed. StaysOn: the log says why.
    enum class Off { No, Asking, Turning, Called, StaysOn };

    // No run is going on, because the test only opens without one. So what is left is the network and the log.
    void turn_off_now() {
        off_ = Off::Turning;
        if (!logFile.add("turning off the PS3: Cross was held for 3 s")) return stay_on("the log can't be written");
        draw();
        finish_rsx(100);
        end_network();

        // The system's sign that the PS3 is on. If it is still there at the next start, the PS3 asks to check its drive.
        constexpr s32 notThere = static_cast<s32>(0x80010006);
        const s32 removed = sysLv2FsUnlink("/dev_hdd0/tmp/turnoff");
        if (removed != 0 && removed != notThere)
            return stay_on(format("/dev_hdd0/tmp/turnoff can't be removed, 0x%08x", static_cast<unsigned>(removed)));
        note(removed == 0 ? "/dev_hdd0/tmp/turnoff was there and is removed" : "/dev_hdd0/tmp/turnoff was not there");
        if (!logFile.add("the call that turns off the PS3 comes now: 379, 0x1100, 0, 0, 0"))
            return stay_on("the log can't be written");
        logFile.close();
        draw();
        finish_rsx(100);
        // A margin for the drive to take in that the file is gone.
        for (int i = 0; i < 20; ++i) usleep(100000);
        result_ = turn_off();
        off_ = Off::Called;
        noteResultAt_ = now() + (result_ == 0 ? 15000000 : 0);
    }
    void note_result() {
        logFile.open();
        if (result_ != 0) return stay_on(result_text());
        off_ = Off::StaysOn;
        note(result_text() + ", still on after 15 s");
    }
    void stay_on(const std::string& reason) {
        off_ = Off::StaysOn;
        note("FAIL the PS3 stays on: " + reason);
    }
    std::string result_text() const { return format("the call returned 0x%08x", static_cast<unsigned>(result_)); }

    void press_off(const Buttons& pressed) {
        if (!pressed.circle) return;
        // The network is gone after a try, so there is no way back to the runs.
        if (off_ == Off::Asking) off_ = Off::No;
        if (off_ == Off::StaysOn) exitAsked = true;
    }

    void draw_off() {
        constexpr u32 white = 0x00ffffff, red = 0x00ff6060, yellow = 0x00ffff80;
        int row = 0;
        text(row++, "Turn off the PS3", white);
        ++row;
        if (off_ == Off::Asking) {
            text(row++, "This turns off the whole console. Nothing may be downloading, copying or installing.", white);
            ++row;
            switch (hold_.phase()) {
                case Hold::Phase::LetGoFirst: text(row++, "Let go of Cross first", yellow); break;
                case Hold::Phase::Ready:
                    text(row++, "Hold Cross for 3 seconds to turn off the PS3. If it is down already, let go first", yellow);
                    break;
                case Hold::Phase::Holding:
                    text(row++, format("Keep holding Cross: %.1f s", static_cast<double>(hold_.left()) / 1e6), yellow);
                    break;
            }
            text(row++, "Circle: back, the PS3 stays on", white);
        } else if (off_ == Off::Called) {
            text(row++, "The PS3 should turn off within 15 s. Press nothing: " + result_text(), yellow);
        } else if (off_ == Off::StaysOn) {
            text(row++, "The PS3 stays on. The last line below says why", red);
            text(row++, "Circle: leave the app. Then turn off the PS3 from its own menu", white);
        } else {
            text(row++, "The PS3 turns off in about 2 seconds", yellow);
        }
        draw_log(row + 1);
    }

    void check_roots() {
        mbedtls_x509_crt roots;
        mbedtls_x509_crt_init(&roots);
        const int64_t start = now();
        const int result = mbedtls_x509_crt_parse_file(&roots, rootsPath.c_str());
        rootsReady_ = result >= 0;
        if (result < 0) {
            note("FAIL assets/roots.pem is missing or damaged: HTTPS runs will not start");
        } else {
            int count = 0;
            for (const mbedtls_x509_crt* root = &roots; root && root->version; root = root->next) ++count;
            note(format("%d root certificates read in %lld ms, %d not understood", count, ms(now() - start), result));
        }
        mbedtls_x509_crt_free(&roots);
    }

    void load_plan() {
        plan_ = {};
        selected_ = 0;
        const auto text = read_small(planPath, probe::maxPlanBytes + 1);
        if (!text) {
            planError_ = "probe.json is missing";
        } else if (auto plan = probe::parse_plan(*text)) {
            plan_ = std::move(*plan);
            planError_.clear();
        } else {
            planError_ = plan.error();
        }
        automatic_ = plan_.automatic;
        note(planError_.empty() ? format("probe.json lists %d runs", static_cast<int>(plan_.runs.size()))
                               : "FAIL " + planError_);
    }

    void press(const Buttons& pressed) {
        const bool any = pressed.up || pressed.down || pressed.cross || pressed.circle || pressed.square || pressed.triangle;
        if (!any) return;
        if (off_ != Off::No) return press_off(pressed);
        if (picture_) {
            picture_.reset();
            return;
        }
        if (job_) {
            if (pressed.circle) stop_job("Circle");
            return;
        }
        const size_t runs = plan_.runs.size(), count = runs + 1;  // the last one turns off the PS3
        if (pressed.up) selected_ = (selected_ + count - 1) % count;
        if (pressed.down) selected_ = (selected_ + 1) % count;
        if (pressed.square) {
            if (confirmDelete_) delete_files();
            confirmDelete_ = !confirmDelete_;
            return;
        }
        confirmDelete_ = false;
        if (pressed.triangle) return load_plan();
        if (!pressed.cross || automatic_) return;
        if (selected_ < runs) return start(plan_.runs[selected_]);
        off_ = Off::Asking;
        hold_ = {};
    }

    void start(const Run& run) {
        const bool https = std::ranges::any_of(run.urls, is_https) || is_https(run.url);
        if (https && !rootsReady_) return note("FAIL " + run.name + ": assets/roots.pem is needed for HTTPS");
        job_ = std::make_unique<Job>(run);
        job_->note("start " + probe::shown_url(run.url.empty() ? run.urls[0] : run.url) + ", " + network());
        started_ = reported_ = now();
        reportedBytes_ = current_ = 0;
        stopAsked_ = 0;
        char name[] = "rb-probe";
        if (sysThreadCreate(&job_->thread, job_thread, job_.get(), 1001, MiB, THREAD_JOINABLE, name) != 0) {
            job_->note("FAIL could not start a thread");
            job_.reset();
        }
    }
    static bool is_https(const std::string& url) { return rb::origin_of(url).starts_with("https:"); }

    void start_next() {
        const bool endless = job_ && (job_->run.kind == Kind::Idle || job_->run.kind == Kind::Lookup);
        if (endless && now() - started_ > 20000000) stop_job("20 s are over");
        if (job_) return;
        if (next_ < plan_.runs.size())
            start(plan_.runs[next_++]);
        else
            exitAsked = true;
    }

    void stop_job(const char* reason) {
        if (stopAsked_) return;
        stopAsked_ = now();
        job_->stop = true;
        job_->note(std::string("stop asked: ") + reason);
    }
    void finish_job() {
        if (!job_ || !job_->done) return;
        u64 result = 0;
        sysThreadJoin(job_->thread, &result);
        if (stopAsked_) job_->note(format("stopping took %lld ms", ms(now() - stopAsked_)));
        picture_ = std::move(job_->picture);
        job_.reset();
    }

    // Written from this thread, so the log goes on while the other one waits for the network.
    void log_progress() {
        if (!job_) return;
        const int64_t every = job_->run.kind == Kind::Idle ? 30000000 : 10000000, time = now();
        if (time - reported_ < every) return;
        const uint64_t received = job_->received;
        current_ = (received - reportedBytes_) * 1000000 / static_cast<uint64_t>(time - reported_);
        reported_ = time;
        reportedBytes_ = received;
        job_->note(progress() + format(", free memory %u KB", free_memory() / 1024));
    }
    std::string progress() const {
        const std::string phase = job_->phase.load();
        if (job_->run.size == 0) return phase;
        return phase + format(", %llu of %llu bytes", static_cast<unsigned long long>(job_->position.load()),
                              static_cast<unsigned long long>(job_->run.size)) +
               ", now " + speed(current_) + ", average " + speed(job_->receiving);
    }

    void delete_files() {
        s32 folder = -1;
        if (sysLv2FsOpenDir(dataFolder.c_str(), &folder) != 0) return note("FAIL could not list the data folder");
        std::vector<std::string> names;
        sysFSDirent entry = {};
        u64 got = 0;
        while (sysLv2FsReadDir(folder, &entry, &got) == 0 && got > 0)
            if (std::string_view(entry.d_name).starts_with(testPrefix)) names.push_back(entry.d_name);
        sysLv2FsCloseDir(folder);
        for (const std::string& name : names)
            note((sysLv2FsUnlink((dataFolder + "/" + name).c_str()) == 0 ? "deleted " : "FAIL could not delete ") + name);
        if (names.empty()) note("no test files to delete");
    }

    void draw() {
        canvas_.resize(static_cast<size_t>(display_width) * display_height);
        if (picture_)
            canvas_ = picture_->pixels;
        else
            std::ranges::fill(canvas_, 0x00101820);
        if (off_ != Off::No) {
            draw_off();
        } else if (picture_) {
            text(rows() - 1, "Press a button to go back", 0x00e0e0e0);
        } else {
            int row = 0;
            text(row++, "RomMBridge download test", 0x00ffffff);
            if (!planError_.empty()) {
                text(row++, planError_, 0x00ff6060);
                text(row++, "Send it to " + planPath, 0x00ff6060);
            }
            for (size_t i = 0; i < plan_.runs.size(); ++i)
                text(row++, (i == selected_ ? "> " : "  ") + plan_.runs[i].name, i == selected_ ? 0x00ffff80 : 0x00a0a0a0);
            const bool offSelected = selected_ == plan_.runs.size();
            text(row++, offSelected ? "> Turn off the PS3" : "  Turn off the PS3", offSelected ? 0x00ffff80 : 0x00a0a0a0);
            if (job_)
                text(row++, job_->run.name + ": " + (stopAsked_ ? "stopping, " : "") + progress(), 0x0080c0ff);
            text(row++,
                 job_             ? "Circle: stop"
                 : confirmDelete_ ? "Square again: delete the test files. Any other button: keep them"
                                  : "Cross: start   Square: delete test files   Triangle: read probe.json again",
                 0x00ffffff);
            draw_log(row + 1);
        }
        const int64_t begin = now();
        memcpy(color_buffer[curr_fb], canvas_.data(), canvas_.size() * sizeof(u32));
        if (picture_ && !picture_->logged) {
            picture_->logged = true;
            note(format("copying the page to the screen took %lld ms", ms(now() - begin)));
        }
        flip();
    }

    static int rows() { return (static_cast<int>(display_height) - 60) / 20; }
    void draw_log(int row) {
        for (const std::string& line : logFile.last(static_cast<size_t>(std::max(rows() - row, 1))))
            text(row++, line,
                 line.find("FAIL") != line.npos   ? 0x00ff6060
                 : line.find("PASS") != line.npos ? 0x0080ff80
                                                  : 0x00e0e0e0);
    }

    // The 128x128 8-bit letters of PSL1GHT's debugfont sample: 16 a row, from character 32, drawn at half width.
    void text(int row, const std::string& line, u32 color) {
        const int left = 30, top = 30 + row * 20;
        const int columns = (static_cast<int>(display_width) - 2 * left) / 9;
        if (top + 18 > static_cast<int>(display_height)) return;
        for (int column = 0; column < std::min(columns, static_cast<int>(line.size())); ++column) {
            const int c = static_cast<unsigned char>(line[static_cast<size_t>(column)]);
            if (c < 32 || c > 127) continue;
            const u8* letter = font + (((c / 16) - 2) * 9 + 1) * 128 + (c % 16) * 8;
            for (int y = 0; y < 18; ++y)
                for (int x = 0; x < 8; ++x)
                    if (letter[y / 2 * 128 + x])
                        canvas_[static_cast<size_t>(top + y) * display_width + static_cast<size_t>(left + column * 9 + x)] =
                            color;
        }
    }

    probe::Plan plan_;
    std::string planError_;
    size_t selected_ = 0, next_ = 0;
    bool automatic_ = false, rootsReady_ = false, confirmDelete_ = false;
    std::unique_ptr<Job> job_;
    std::unique_ptr<Picture> picture_;
    int64_t started_ = 0, stopAsked_ = 0, reported_ = 0;
    uint64_t reportedBytes_ = 0, current_ = 0;
    std::vector<u32> canvas_;
    Off off_ = Off::No;
    Hold hold_;
    int result_ = 0;
    int64_t noteResultAt_ = 0;
};

}  // namespace

int main() {
    sysLv2FsMkdir(dataFolder.c_str(), 0777);
    logFile.open();
    note("---- start");
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, system_event, nullptr);
    ioPadInit(7);
    void* host = memalign(MiB, HOST_SIZE);
    if (!host) {
        note("FAIL no memory for the screen");
        return 1;
    }
    if (const int made = init_screen_at(host, HOST_SIZE, VIDEO_RESOLUTION_720); made != 1) {
        note(format("FAIL the screen, 0 is no answer from the RSX: %d", made));
        return 1;
    }
    setRenderTarget(curr_fb);
    note(format("screen %u x %u", static_cast<unsigned>(display_width), static_cast<unsigned>(display_height)));

    sysModuleLoad(SYSMODULE_FS);
    const int net = netInitialize(), control = netCtlInit();
    note(format("network start %d, %d: %s", net, control, network().c_str()));
    note(format("free memory %u KB", free_memory() / 1024));

    App().run();

    end_network();
    gcmSetWaitFlip(context);
    finish_rsx(100);
    note("---- end");
    return 0;
}
