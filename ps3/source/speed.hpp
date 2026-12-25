// The speed test: where a download's time goes, and what makes it faster. It downloads the start of one large file from the paired
// server again and again, each time a little differently, and writes numbers to data/speed-log.txt. It never uses the app's
// queue, settings or logs, and only reads the account. Without anything of the console, so that the PC tests cover it;
// speed_ps3.cpp has the rest.
#pragma once
#include "rb/account.hpp"
#include "rb/app.hpp"
#include "rb/files.hpp"
#include "rb/http.hpp"
#include "speed_meter.hpp"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace speed {

// Every file of the test starts with this.
inline const std::string filePrefix = std::string(rb::data_folder()) + "/speed-";
inline const std::string logPath = filePrefix + "log.txt", testPath = filePrefix + "test.bin";

// What the main thread does meanwhile.
enum class Screen : uint8_t {
    Still,   // nearly nothing: one drawing in 10 seconds
    Today,   // as the app does: the page is built for every picture of the TV, and drawn when it changed, once a second
    Quiet,   // the page is built and drawn once a second, and the thread sleeps in between
    Drawing  // draws without a pause
};
// What the main thread did since the last look.
struct Frames {
    uint64_t drawn = 0, drawMicroseconds = 0, built = 0, buildMicroseconds = 0;
};

// For the screen.
struct Status {
    std::string doing;  // such as "Run 4 of 15: as today"
    std::string end;    // once there is nothing left to do: how it went
    int minutesLeft = 0;
};

// One way to download.
struct Setup {
    const char* name;  // in the log
    const char* text;  // on the screen
    Screen screen = Screen::Still;
    bool hash = true, save = true;
    Switches switches = {};
};

struct Sizes {
    uint64_t fetch = 256'000'000, mark = 32'000'000, flush = 64ull << 20, free = 2'000'000'000;
    uint64_t least = 1'000'000'000;  // of the file on the server. Without one so large, the largest that is enough for fetch
    int memoryMilliseconds = 3000;
    int pauseMilliseconds = 20000;    // after a file was deleted: the drive is slow for a while then
    int silenceMilliseconds = 2000;   // a longer one spoils a run
    int runMilliseconds = 120000;     // the longest run
    int startMilliseconds = 1500000;  // after that no run starts
};

struct Result {
    const char* name = "";
    const char* end = "ok";  // or why it ended early
    bool ok = false;         // all of it came, and nothing spoiled it
    bool again = false;      // not ok, but another try can be
    int curlCode = 0;
    uint64_t bytes = 0;
    double startMilliseconds = 0, longestSilence = 0;  // start: until the first bytes
    Meter meter;                                       // from the first bytes on
    Frames frames;
    Facts facts;
    bool menu = false;  // the PS menu was open
    struct Mark {
        double milliseconds, silence;
    };
    std::vector<Mark> marks;  // at each Sizes::mark bytes

    double megabytes_per_second() const;
};
// Only fixed words, numbers and the cipher's name. meterNanoseconds: what one use of the clock costs.
std::vector<std::string> lines_of(const Result&, const Sizes&, double meterNanoseconds);

// At least 10% faster, and by more than twice what the runs of today's way differ from each other.
bool clearly_faster(double todayBefore, double todayAfter, double first, double second);

// Ways to use the processor, measured in memory.
struct MemoryJob {
    const char* name;
    std::function<void(char* data, size_t size)> run;  // on 16 KB each time, as large as a TLS record
};

struct Outside {
    rb::Http& http;
    std::function<std::unique_ptr<rb::Files>()> files;  // a new one for each run, because of Switches::writeBytes
    const std::atomic<bool>& stop;
    std::function<void(int milliseconds)> sleep;  // may end early when stop is set
    std::function<uint64_t()> seconds;            // the system time, as the queue asks for it
    std::function<void(Screen)> screen;
    std::function<Frames()> frames;
    std::function<void(const Status&)> show;
    std::function<int()> curlCode;    // of the last request
    std::function<bool()> menu;       // whether the PS menu was open since the last look
    std::function<long long()> freeKilobytes;
    std::vector<MemoryJob> memory;
    std::atomic<uint64_t>& position;  // of the run, for the screen
};

class Test {
public:
    explicit Test(Outside outside, Sizes sizes = {}) : out_(std::move(outside)), sizes_(sizes) {}

    // All of it. Leaves only the log behind. Throws only when the memory is short.
    void run();

    // One download. It leaves the test file for the caller to delete.
    Result measure(const Setup&, const std::string& url, const std::string& token, uint64_t size);

    static const std::vector<Setup>& split();       // where the time goes
    static const std::vector<Setup>& candidates();  // each is one change to the last of split()

private:
    enum class Next { Go, Stop };

    void all();
    void clean();
    bool room();
    void log(const std::string& line);
    void finish(const std::string& text) { status_.end = text; }
    void say(const std::string& doing, int secondsLeft);
    void measure_clock();
    void find_file(const rb::Account&);
    void measure_memory();
    void measure_drive();
    double best_of(const Setup&, int secondsLeft);
    void downloads();
    bool time_is_up() const;

    const Outside out_;
    const Sizes sizes_;
    Status status_;
    uint64_t begun_ = ticks();
    double meterNanoseconds_ = 0;
    std::string url_, token_;
    uint64_t size_ = 0;
    std::string cipher_;
    int run_ = 0, runs_ = 0;  // for the screen
    int failedInARow_ = 0;
    bool full_ = false;
};

// The page that every kind of Screen shows. It looks like the app's Downloads with one download and three finished ones.
rb::View page(const Status&, uint64_t position, uint64_t bytesPerSecond, uint64_t total);

}  // namespace speed
