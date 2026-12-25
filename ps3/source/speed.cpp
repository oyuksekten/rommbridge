#include "speed.hpp"

#include "disk.hpp"
#include "rb/account.hpp"
#include "rb/romm.hpp"
#include "rb/sha1.hpp"

#include "../../core/source/lock.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <utility>

namespace speed {
namespace {

const std::string recordPath = filePrefix + "record.txt", leasePath = filePrefix + "lease.txt", askPath = filePrefix + "ask.txt";
constexpr int tries = 3;            // of one run that was spoiled
constexpr int hopeless = 3;         // ways in a row that gave nothing
constexpr int secondsForARun = 63;  // with the pause after it, for the time that is left
constexpr size_t tlsRecord = 16 * 1024;

std::string format(const char* form, ...) __attribute__((format(printf, 1, 2)));
std::string format(const char* form, ...) {
    char text[600];
    va_list values;
    va_start(values, form);
    std::vsnprintf(text, sizeof text, form, values);
    va_end(values);
    return text;
}

double megabytes(uint64_t bytes) { return static_cast<double>(bytes) / 1e6; }
double rate(uint64_t bytes, double milliseconds) { return milliseconds > 0 ? megabytes(bytes) / milliseconds * 1000 : 0; }
double per_megabyte(double milliseconds, uint64_t bytes) { return bytes > 0 ? milliseconds / megabytes(bytes) : 0; }

const char* word(rb::FetchEnd end) {
    switch (end) {
        case rb::FetchEnd::Complete: return "ok";
        case rb::FetchEnd::Offline: return "offline";
        case rb::FetchEnd::BadCertificate: return "certificate";
        case rb::FetchEnd::Stopped: return "stopped";
        case rb::FetchEnd::SinkFailed: return "memory";
        case rb::FetchEnd::Unauthorized: return "signed out";
        case rb::FetchEnd::Missing: return "missing";
        case rb::FetchEnd::ServerBusy: return "busy";
        case rb::FetchEnd::Changed: return "changed";
        case rb::FetchEnd::Redirected: return "redirected";
    }
    return "unknown";
}

// Only reads, and leaves alone what a power loss left beside the account: Ps3Files would tidy that up.
class ReadOnly final : public rb::Files {
public:
    bool exists(const std::string&) override { return true; }
    rb::FileResult size(const std::string&, uint64_t&) override { return rb::FileResult::Failed; }
    rb::FileResult read(const std::string& path, uint64_t offset, char* buffer, size_t length, size_t& got) override {
        got = 0;
        int handle = -1;
        const disk::Error error = disk::open(path, disk::Mode::Read, handle);
        if (error != disk::Error::None) return error == disk::Error::Missing ? rb::FileResult::Missing : rb::FileResult::Failed;
        const bool read = disk::read(handle, offset, buffer, length, got);
        disk::close(handle);
        return read ? rb::FileResult::Ok : rb::FileResult::Failed;
    }
    bool write_atomic(const std::string&, std::string_view) override { return false; }
    bool append(const std::string&, std::string_view) override { return false; }
    bool flush(const std::string&) override { return false; }
    void drop() override {}
    bool truncate(const std::string&, uint64_t) override { return false; }
    bool rename(const std::string&, const std::string&) override { return false; }
    bool remove(const std::string&) override { return false; }
    bool remove_folder(const std::string&) override { return false; }
    rb::FileResult free_bytes(const std::string&, uint64_t&) override { return rb::FileResult::Failed; }
    rb::FileResult list(const std::string&, std::vector<std::string>&) override { return rb::FileResult::Failed; }
};

// As much work as the queue has for each round and each block: it asks the clock once, takes its lock for each MB, renews the
// lease every 3 seconds and looks once a second whether another program wants it. See going_in_silence, may_write and mostUncounted
// in core/source/queue.cpp.
class QueueChecks {
public:
    QueueChecks(rb::Files& files, const std::function<uint64_t()>& seconds) : files_(files), seconds_(seconds) {}

    void round() { ask(false); }
    void block(size_t length) {
        uncounted_ += length;
        const bool lock = uncounted_ >= 1 << 20;
        if (lock) uncounted_ = 0;
        ask(lock);
    }

private:
    void ask(bool lock) {
        uint64_t now = 0;
        {
            const Timed timed(Column::Check);
            now = seconds_();
            if (lock) {
                const std::lock_guard<rb::Lock> guard(lock_);
                ++counted_;
            }
        }
        if (now == second_) return;
        second_ = now;
        const Timed timed(Column::Small);
        char text[256];
        size_t got = 0;
        files_.read(askPath, 0, text, sizeof text, got);
        if (now - renewed_ < 3) return;
        renewed_ = now;
        files_.read(leasePath, 0, text, sizeof text, got);
        files_.write_atomic(leasePath, "app\t" + std::to_string(now) + "\t" + std::to_string(counted_) + "\theld\n");
    }

    rb::Files& files_;
    const std::function<uint64_t()>& seconds_;
    rb::Lock lock_;
    uint64_t second_ = 0, renewed_ = 0, counted_ = 0, uncounted_ = 0;
};

Switches with_receive_buffer(int bytes) {
    Switches switches;
    switches.receiveBuffer = bytes;
    return switches;
}
Switches reading_on() {
    Switches switches;
    switches.readOn = true;
    return switches;
}
Switches writing(size_t bytes) {
    Switches switches;
    switches.writeBytes = bytes;
    return switches;
}
Switches only_chacha() {
    Switches switches;
    switches.onlyChaCha = true;
    return switches;
}

const Setup warmUp = {"W", "first run, doesn't count", Screen::Still, false, false};

}  // namespace

const std::vector<Setup>& Test::split() {
    static const std::vector<Setup> setups = {{"N1", "receive only", Screen::Still, false, false},
                                              {"N2", "receive and hash", Screen::Still, true, false},
                                              {"N3", "save too, with a still screen", Screen::Still},
                                              {"N4", "as the app does today", Screen::Today}};
    return setups;
}

const std::vector<Setup>& Test::candidates() {
    // The cipher comes last: it is left out when the server chooses that one anyway.
    static const std::vector<Setup> setups = {{"SCREEN", "a quieter screen", Screen::Quiet},
                                              {"RCVBUF", "a larger network buffer", Screen::Today, true, true, with_receive_buffer(256 << 10)},
                                              {"READON", "fewer waits", Screen::Today, true, true, reading_on()},
                                              {"WRITE", "smaller writes", Screen::Today, true, true, writing(256 << 10)},
                                              {"CIPHER", "another cipher", Screen::Today, true, true, only_chacha()}};
    return setups;
}

double Result::megabytes_per_second() const { return rate(bytes, milliseconds(meter.whole())); }

bool clearly_faster(double todayBefore, double todayAfter, double first, double second) {
    const double today = (todayBefore + todayAfter) / 2, changed = (first + second) / 2;
    return changed >= 1.1 * today && changed - today > 2 * std::abs(todayBefore - todayAfter);
}

std::vector<std::string> lines_of(const Result& result, const Sizes& sizes, double meterNanoseconds) {
    const Meter& meter = result.meter;
    const double whole = milliseconds(meter.whole());
    std::string line = format("%s %.1f MB %.1f s %.2f MB/s %s |", result.name, megabytes(result.bytes), whole / 1000,
                              result.megabytes_per_second(), result.end);
    // The rest at the end.
    for (size_t i = 1; i <= columnCount; ++i) {
        const auto column = static_cast<Column>(i % columnCount);
        line += format(" %s %.1f", columnNames[i % columnCount], per_megabyte(milliseconds(meter.in(column)), result.bytes));
    }
    const auto each = [](uint64_t sum, uint64_t count) { return static_cast<long long>(count > 0 ? sum / count : 0); };
    const Frames& frames = result.frames;
    line += format(" ms/MB | frames %lld, %lld ms, view %lld us x %lld", static_cast<long long>(frames.drawn),
                   each(frames.drawMicroseconds, frames.drawn) / 1000, each(frames.buildMicroseconds, frames.built),
                   static_cast<long long>(frames.built));
    const Facts& facts = result.facts;
    line += format(" | cipher %s | rcvbuf %d, was %d, error %d | home %d", facts.cipher ? facts.cipher : "none", facts.bufferAfter,
                   facts.bufferBefore, facts.bufferError, facts.privateAddress);
    line += format(" | piece %lld B, empty %lld, waits %lld, looks %lld, writes %lld, flushes %lld", each(meter.receivedBytes, meter.pieces),
                   static_cast<long long>(meter.empty), static_cast<long long>(meter.calls(Column::Wait)),
                   static_cast<long long>(meter.calls(Column::Look)), static_cast<long long>(meter.calls(Column::Write)),
                   static_cast<long long>(meter.calls(Column::Flush)));
    line += format(" | start %.0f ms | longest silence %.0f ms | clock %.2f%% | curl %d", result.startMilliseconds, result.longestSilence,
                   whole > 0 ? static_cast<double>(meter.all_calls()) * meterNanoseconds / 1e6 / whole * 100 : 0, result.curlCode);

    std::vector<std::string> lines = {line};
    double before = 0;
    for (size_t i = 0; i < result.marks.size(); ++i) {
        const Result::Mark& mark = result.marks[i];
        lines.push_back(format("  %s at %.0f MB: %.2f MB/s, longest silence %.0f ms", result.name, megabytes(sizes.mark * (i + 1)),
                               rate(sizes.mark, mark.milliseconds - before), mark.silence));
        before = mark.milliseconds;
    }
    return lines;
}

Result Test::measure(const Setup& setup, const std::string& url, const std::string& token, uint64_t size) {
    Result result;
    result.name = setup.name;
    switches = setup.switches;
    facts = {};
    arrived = 0;
    meter = {};
    out_.position = 0;
    out_.screen(setup.screen);
    out_.menu();

    const std::unique_ptr<rb::Files> files = out_.files();
    QueueChecks checks(*files, out_.seconds);
    rb::Sha1 hash;
    const uint64_t wanted = std::min(sizes_.fetch, size);
    uint64_t position = 0, recorded = 0, first = 0, left = 0;
    double silence = 0, silenceHere = 0;
    bool enough = false, tooLong = false, diskFailed = false;

    // As Queue::record does: the file first, then what is known about it. The queue's file has some 2 KB for four games.
    const auto record = [&] {
        if (!files->flush(testPath)) return false;
        std::string text = hash.save();
        text.resize(2000, '.');
        recorded = position;
        const Timed timed(Column::Small);
        return files->write_atomic(recordPath, text);
    };
    const auto sink = [&](const char* data, size_t length) {
        const uint64_t now = ticks();
        if (first == 0) {
            first = now;
            out_.frames();
            meter.start();
        } else {
            silenceHere = std::max(silenceHere, milliseconds(now - left));
        }
        length = static_cast<size_t>(std::min<uint64_t>(length, wanted - position));
        arrived += length;
        if (setup.save) {
            checks.block(length);
            const Timed timed(Column::Copy);
            diskFailed = !files->append(testPath, {data, length});
        }
        if (diskFailed) return false;
        if (setup.hash) {
            const Timed timed(Column::Hash);
            hash.add(data, length);
        }
        const uint64_t marks = position / sizes_.mark;
        position += length;
        out_.position = position;
        enough = position == wanted;
        if (setup.save && (enough || position - recorded >= sizes_.flush)) diskFailed = !record();
        if (position / sizes_.mark != marks) {
            result.marks.push_back({milliseconds(ticks() - first), silenceHere});
            silence = std::max(silence, silenceHere);
            silenceHere = 0;
        }
        left = ticks();
        tooLong = milliseconds(left - first) > sizes_.runMilliseconds;
        return !enough && !tooLong && !diskFailed;
    };

    rb::Fetch request;
    request.url = url;
    request.bearer = token;
    request.expectedSize = size;
    request.stop = &out_.stop;
    if (setup.save)
        request.keepGoing = [&] {
            checks.round();
            return true;
        };
    const uint64_t asked = ticks();
    const rb::FetchEnd end = out_.http.fetch(request, sink);
    const uint64_t ended = ticks();
    // Closing the connection isn't part of it when all is here.
    meter.stop();
    if (first > 0 && !enough && !tooLong && !diskFailed) silenceHere = std::max(silenceHere, milliseconds(ended - left));

    result.meter = meter;
    result.frames = out_.frames();
    result.facts = facts;
    result.menu = out_.menu();
    result.bytes = position;
    result.startMilliseconds = milliseconds((first > 0 ? first : ended) - asked);
    result.longestSilence = std::max(silence, silenceHere);
    if (diskFailed) result.end = "drive";
    else if (tooLong && !enough) result.end = "too slow";
    else if (!enough) result.end = word(end);
    else if (result.longestSilence > sizes_.silenceMilliseconds) result.end = "silence";
    else if (result.menu) result.end = "PS menu";
    else result.ok = true;
    result.again = tooLong || (enough ? !result.ok : end == rb::FetchEnd::Offline || end == rb::FetchEnd::ServerBusy) || result.menu;
    if (!enough && !tooLong && !diskFailed) result.curlCode = out_.curlCode();
    switches = {};
    return result;
}

void Test::log(const std::string& line) {
    int file = -1;
    if (disk::open(logPath, disk::Mode::Append, file) != disk::Error::None) return;
    const std::string text = format("%7.1f s  ", milliseconds(ticks() - begun_) / 1000) + line + "\n";
    disk::write(file, text.data(), text.size());
    disk::sync(file);
    disk::close(file);
}

void Test::say(const std::string& doing, int secondsLeft) {
    status_.doing = doing;
    status_.minutesLeft = (secondsLeft + 59) / 60;
    out_.position = 0;
    out_.show(status_);
}

bool Test::time_is_up() const { return milliseconds(ticks() - begun_) > sizes_.startMilliseconds; }

void Test::clean() {
    const std::unique_ptr<rb::Files> files = out_.files();
    for (const std::string& path : {testPath, recordPath, leasePath}) files->remove(path);
}

bool Test::room() {
    uint64_t bytes = 0;
    if (disk::free_bytes("/dev_hdd0", bytes) && bytes >= sizes_.free) return true;
    if (!full_) log("the drive has too little room, or couldn't be asked");
    return !(full_ = true);
}

void Test::run() {
    try {
        all();
    } catch (const std::exception&) {
        meter.stop();
        log("the memory is short");
        finish("The PS3's memory was short, so the test ended early.");
    }
    switches = {};
    clean();
    out_.screen(Screen::Still);
    log(out_.stop ? "ended early" : "finished");
    if (out_.stop) finish("The test was ended early. What it measured is saved.");
    else if (full_) finish("The PS3's drive needs 2 GB of free space for this test.");
    status_.minutesLeft = 0;
    out_.show(status_);
}

void Test::all() {
    log("speed test, version 1");
    clean();
    log(format("free memory %lld KB", out_.freeKilobytes()));
    measure_clock();
    runs_ = static_cast<int>(1 + split().size() + 3 * candidates().size());
    const int networkSeconds = (runs_ - 3) * secondsForARun;  // without CIPHER, which is most likely left out
    if (!room()) return;

    say("Looking for a large file on your server", networkSeconds + 120);
    ReadOnly readOnly;
    const std::optional<rb::Account> account = rb::load_account(readOnly);
    if (account) find_file(*account);
    else log("not paired");

    say("Measuring the processor", networkSeconds + 120);
    measure_memory();
    if (out_.stop) return;
    say("Measuring the drive", networkSeconds + 80);
    measure_drive();
    if (out_.stop) return;
    // Again, because the network may be there by now.
    if (account && url_.empty()) find_file(*account);
    if (url_.empty()) {
        return finish(account ? "Your server gave no large file, so only the processor and the drive were measured."
                              : "RomMBridge Test isn't paired, so only the processor and the drive were measured.");
    }
    downloads();
    if (status_.end.empty()) finish("Everything was measured.");
}

void Test::measure_clock() {
    constexpr int times = 100000;
    meter.start();
    for (int i = 0; i < times; ++i) const Timed timed(Column::Look);
    meter.stop();
    meterNanoseconds_ = milliseconds(meter.whole()) * 1e6 / times;
    log(format("one use of the clock %.0f ns", meterNanoseconds_));
}

// The largest games come first. One at a time, because a game can have thousands of files.
void Test::find_file(const rb::Account& account) {
    rb::Romm romm(out_.http, account);
    std::vector<rb::Platform> platforms;
    rb::Api answer = romm.platforms(platforms);
    rb::RomQuery query;
    query.sort = rb::Sort::Largest;
    for (const rb::Platform& platform : platforms)
        if (platform.slug == "ps3" && platform.romCount > 0) query.platformIds.push_back(platform.id);
    for (int game = 0; answer == rb::Api::Ok && game < 10 && size_ < sizes_.least && !out_.stop; ++game) {
        rb::RomPage page;
        // One that is too large to read says nothing about the next.
        const rb::Api one = romm.roms(query, game, 1, page);
        if (one == rb::Api::BadReply || one == rb::Api::NoMemory) continue;
        answer = one;
        if (answer != rb::Api::Ok || page.items.empty()) break;
        const rb::Rom& rom = page.items.front();
        for (const rb::RomFile& file : rom.files) {
            if (file.missing || file.size < sizes_.fetch || file.size <= size_ || size_ >= sizes_.least) continue;
            url_ = romm.file_url(rom, file);
            size_ = file.size;
        }
    }
    token_ = account.token;
    log(format("look for a file: answer %d, found %d, whole GB %lld", static_cast<int>(answer), !url_.empty(),
               static_cast<long long>(size_ / 1'000'000'000)));
}

void Test::measure_memory() {
    std::vector<char> data(tlsRecord, 'x'), copy(1 << 20);
    rb::Sha1 hash;
    size_t place = 0;
    std::vector<MemoryJob> jobs = out_.memory;
    jobs.push_back({"SHA-1 of the app", [&](char* bytes, size_t size) { hash.add(bytes, size); }});
    jobs.push_back({"copy", [&](char* bytes, size_t size) {
                        std::memcpy(copy.data() + place, bytes, size);
                        place = (place + size) % copy.size();
                        asm volatile("" : : "r"(copy.data()) : "memory");
                    }});
    for (const Screen screen : {Screen::Still, Screen::Drawing}) {
        out_.screen(screen);
        out_.sleep(500);
        for (const MemoryJob& job : jobs) {
            if (out_.stop) return;
            out_.frames();
            uint64_t bytes = 0;
            const uint64_t start = ticks();
            double took = 0;
            while (!out_.stop && took < sizes_.memoryMilliseconds) {
                for (int i = 0; i < 8; ++i) job.run(data.data(), data.size());
                bytes += 8 * data.size();
                took = milliseconds(ticks() - start);
            }
            const Frames frames = out_.frames();
            log(format("memory, %s, screen %s: %.1f MB/s, %.1f ms/MB, frames %lld", job.name,
                       screen == Screen::Still ? "still" : "drawing", rate(bytes, took), per_megabyte(took, bytes),
                       static_cast<long long>(frames.drawn)));
        }
    }
    out_.screen(Screen::Still);
}

void Test::measure_drive() {
    constexpr size_t largest = 4 << 20;
    const std::unique_ptr<char[]> data(new (std::nothrow) char[largest]);
    if (!data) return log("drive: no memory");
    std::memset(data.get(), 'x', largest);
    // act: one piece at this position. False when it failed.
    const auto pieces = [&](const char* what, size_t piece, const auto& act, const auto& flush) {
        const uint64_t start = ticks();
        uint64_t done = 0, flushed = 0, flushes = 0, slowest = 0;
        bool good = true;
        while (good && done < sizes_.fetch && !out_.stop && milliseconds(ticks() - start) < sizes_.runMilliseconds) {
            const uint64_t before = ticks();
            const size_t size = static_cast<size_t>(std::min<uint64_t>(piece, sizes_.fetch - done));
            good = act(done, size);
            slowest = std::max(slowest, ticks() - before);
            if (!good) break;
            done += size;
            out_.position = done;
            if (done - flushed < sizes_.flush && done < sizes_.fetch) continue;
            const uint64_t flushStart = ticks();
            good = flush();
            flushes += ticks() - flushStart;
            flushed = done;
        }
        const double took = milliseconds(ticks() - start);
        log(format("drive, %s in pieces of %lld KB: %.1f MB/s, %.1f ms/MB, of it flush %.1f, slowest piece %.0f ms%s", what,
                   static_cast<long long>(piece / 1024), rate(done, took), per_megabyte(took, done),
                   per_megabyte(milliseconds(flushes), done), milliseconds(slowest), good ? "" : ", FAILED"));
        return good;
    };
    for (const size_t piece : {size_t{64} << 10, size_t{256} << 10, size_t{1} << 20, largest}) {
        if (out_.stop || !room()) return;
        int file = -1;
        if (disk::open(testPath, disk::Mode::Replace, file) != disk::Error::None) {
            log("drive: the test file can't be made");
            continue;
        }
        pieces(
            "write", piece, [&](uint64_t, size_t size) { return disk::write(file, data.get(), size); },
            [&] { return disk::sync(file); });
        disk::close(file);
        if (piece == largest) {
            for (const size_t readPiece : {size_t{64} << 10, size_t{1} << 20}) {
                if (out_.stop || disk::open(testPath, disk::Mode::Read, file) != disk::Error::None) break;
                pieces(
                    "read", readPiece,
                    [&](uint64_t at, size_t size) {
                        size_t got = 0;
                        return disk::read(file, at, data.get(), size, got) && got == size;
                    },
                    [] { return true; });
                disk::close(file);
            }
        }
        disk::remove_file(testPath);
        if (!out_.stop) out_.sleep(sizes_.pauseMilliseconds / 4);
    }
}

// A run, again when it was spoiled. MB/s, or 0 when it never worked.
double Test::best_of(const Setup& setup, int secondsLeft) {
    ++run_;
    for (int attempt = 0; attempt < tries && !out_.stop; ++attempt) {
        if (time_is_up()) {
            log(format("%s: no time left", setup.name));
            return 0;
        }
        if (!room()) return 0;
        say(format("Run %d of %d: %s", run_, runs_, setup.text), secondsLeft);
        const Result result = measure(setup, url_, token_, size_);
        for (const std::string& line : lines_of(result, sizes_, meterNanoseconds_)) log(line);
        if (result.facts.cipher) cipher_ = result.facts.cipher;
        if (setup.save) {
            out_.files()->remove(testPath);
            out_.screen(Screen::Still);
            if (!out_.stop) out_.sleep(sizes_.pauseMilliseconds);
        } else if (!out_.stop) {
            out_.sleep(sizes_.pauseMilliseconds / 8);
        }
        if (result.ok) {
            failedInARow_ = 0;
            return result.megabytes_per_second();
        }
        if (!result.again) break;
    }
    ++failedInARow_;
    return 0;
}

void Test::downloads() {
    const auto go_on = [&] {
        if (failedInARow_ >= hopeless) {
            log("too many runs failed, so the rest is left out");
            finish("The downloads kept failing, so the test ended early. What it measured is saved.");
        }
        if (time_is_up()) finish("The time was up before the last run. What was measured is saved.");
        return !out_.stop && !full_ && !time_is_up() && failedInARow_ < hopeless;
    };
    const auto left = [&] { return (runs_ - run_) * secondsForARun; };

    best_of(warmUp, left() - 3 * secondsForARun);
    double today = 0;
    for (const Setup& setup : split()) {
        if (!go_on()) return;
        today = best_of(setup, left() - 3 * secondsForARun);  // the last one is today's way
    }
    std::vector<Setup> toTry = candidates();
    if (cipher_.contains("CHACHA20")) {
        log("CIPHER: left out, the server chooses it anyway");
        toTry.pop_back();
        runs_ -= 3;
    }
    for (const Setup& setup : toTry) {
        if (!go_on()) return;
        const double first = best_of(setup, left());
        if (first == 0 && go_on()) {
            // Such as a cipher that the server refuses.
            log(format("%s: failed", setup.name));
            run_ += 2;
            continue;
        }
        const double second = go_on() ? best_of(setup, left()) : 0;
        if (!go_on()) return;
        const double before = std::exchange(today, best_of(split().back(), left()));
        if (before > 0 && today > 0 && first > 0 && second > 0)
            log(format("%s: %.2f and %.2f MB/s, today's way %.2f and %.2f: %s", setup.name, first, second, before, today,
                       clearly_faster(before, today, first, second) ? "CLEARLY FASTER" : "not clearly faster"));
        else log(format("%s: not decided, a run is missing", setup.name));
    }
}

rb::View page(const Status& status, uint64_t position, uint64_t bytesPerSecond, uint64_t total) {
    rb::View view;
    view.kind = rb::Kind::Downloads;
    view.menu = {{"Speed test", 0}};
    view.place = 0;
    view.title = "Speed test";
    rb::Row now;
    if (status.end.empty()) {
        view.detail = "About " + std::to_string(std::max(status.minutesLeft, 1)) + " min left";
        const uint64_t percent = total > 0 ? std::min<uint64_t>(position * 100 / total, 100) : 0;
        now.text = status.doing;
        now.steady = true;
        if (position > 0) now.percent = static_cast<int>(percent);
        if (position > 0) now.detail = std::to_string(position / 1'000'000) + " MB of " + std::to_string(total / 1'000'000) + " MB, " +
                                       std::to_string(percent) + "%";
        if (position > 0 && bytesPerSecond > 0) now.detail += format(", %.1f MB/s", megabytes(bytesPerSecond));
        view.rows = {now,
                     {.text = "Please leave the PS3 alone", .detail = "Don't press the PS button.", .note = "Other downloads at home change the result."},
                     {.text = "To end the test early", .detail = "Press Circle.", .note = "What was measured until then is kept."},
                     {.text = "When it is finished", .detail = "This page says so.", .note = "Then press the PS button and choose Quit Game."}};
        view.bar = "Circle: end the test";
    } else {
        view.rows = {{.text = "Finished", .detail = status.end, .note = "Press the PS button and choose Quit Game."}};
    }
    view.cursor = 0;
    view.total = static_cast<int>(view.rows.size());
    return view;
}

}  // namespace speed
