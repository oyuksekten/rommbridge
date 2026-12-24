// Our Http with the console's curl and mbedTLS, as a program for the emulator RPCS3. See run.py.
#include "lookup.hpp"
#include "request_log.hpp"

#include <curl/curl.h>
#include <lv2/process.h>
#include <net/net.h>
#include <net/netdb.h>
#include <net/socket.h>
#include <sys/process.h>
#include <sys/systime.h>
#include <sys/thread.h>
#include <sysmodule/sysmodule.h>

#include <cstdlib>
#include <cstring>
#include <map>

SYS_PROCESS_PARAM(1001, 0x40000);

#if defined(RB_OLD) || defined(RB_REFUSED)
// RB_OLD: as before the fix, when nothing told a socket not to block. RB_REFUSED: the console refuses to.
extern "C" int __real_setsockopt(int, int, int, const void*, socklen_t);
extern "C" int __wrap_setsockopt(int socket, int level, int option, const void* value, socklen_t size) {
    if (level != SOL_SOCKET || option != SO_NBIO) return __real_setsockopt(socket, level, option, value, size);
#ifdef RB_REFUSED
    errno = EINVAL;
    return -1;
#else
    return 0;
#endif
}
#endif

namespace {

std::FILE* report;
std::atomic<bool> stop{false};
std::atomic<int64_t> stopAt{0}, stopped{0}, giveUpAt{0};
std::array<rb::Activity, 3> activities;
int failed = 0;

int64_t now() { return static_cast<int64_t>(sysGetSystemTime()) / 1000; }

void result(const char* name, bool good, int end, int64_t ms) {
    failed += !good;
    const rb::Activity::Request last = activities[2].ended();
    std::fprintf(report, "%s %s: end %d, %s, curl code %d, ms %lld\n", good ? "ok" : "FAILED", name, end, step_name(last.step), last.code,
                 static_cast<long long>(ms));
    std::fflush(report);
}

// Sets stop when it is time, writes the lines that the app's log would get, and ends a program that hangs.
void watch(void*) {
    RequestLog log(activities);
    for (;;) {
        sysUsleep(10000);
        const int64_t time = now();
        log.look(time, [](const char* what, long long value) {
            std::fprintf(report, "log %s %lld\n", what, value);
            std::fflush(report);
        });
        if (int64_t at = stopAt; at != 0 && time >= at && stopAt.compare_exchange_strong(at, 0)) {
            stopped = time;
            stop = true;
            stopLookups = true;  // both, as when the app quits
        }
        if (giveUpAt != 0 && time >= giveUpAt) {
            std::fprintf(report, "FAILED it hangs, %s\n", step_name(activities[2]));
            std::fflush(report);
            sysProcessExit(9);
        }
    }
}

// Looks up its own name again and again. The DNS server gives "one" another address than "two".
struct Repeat {
    const char* name;
    unsigned char last;  // of the address
    int wrong = 0, missing = 0;
    std::atomic<bool> ended{false};
};
void repeat(void* user) {
    Repeat& mine = *static_cast<Repeat*>(user);
    for (int i = 0; i < 300; ++i) {
        const hostent* host = gethostbyname(mine.name);
        if (!host || !host->h_addr_list[0]) {
            ++mine.missing;
            continue;
        }
        sysUsleep(1000);  // the other thread gets its answer meanwhile
        mine.wrong += static_cast<unsigned char>(host->h_addr_list[0][3]) != mine.last || std::strcmp(host->h_name, mine.name) != 0;
    }
    mine.ended = true;
    sysThreadExit(0);
}

}  // namespace

int main() {
    // Lines of a name and an address, which run.py writes.
    std::map<std::string, std::string> urls;
    char name[40], url[200];
    std::FILE* list = std::fopen("/dev_hdd0/urls.txt", "r");
    if (!list) return 1;
    while (std::fscanf(list, "%39s %199s", name, url) == 2) urls[name] = url;
    std::fclose(list);
    report = std::fopen("/dev_hdd0/tmp/report.txt", "w");
    if (!report || sysModuleLoad(SYSMODULE_NET) < 0 || netInitialize() != 0) return 2;
    sys_ppu_thread_t thread;
    char threadName[] = "watch";
    if (sysThreadCreate(&thread, watch, nullptr, 900, 65536, 0, threadName) != 0) return 3;

    const auto http = rb::curl_http("/dev_hdd0/good.pem", &stop, &activities[2]);
    const auto fetch = [&](const std::string& from, uint64_t size, uint64_t& got) {
        rb::Fetch request;
        request.url = from;
        request.expectedSize = size;
        request.stop = &stop;
        return http->fetch(request, [&](const char* data, size_t count) {
            for (size_t i = 0; i < count; ++i)
                if (static_cast<unsigned char>(data[i]) != (got + i) * 7 % 251) return false;
            got += count;
            return true;
        });
    };
    const auto works = [&](const char* which) {
        giveUpAt = now() + 60000;
        rb::Reply reply;
        int64_t start = now();
        const rb::Net net = http->send({"GET", urls["echo"], "", ""}, reply);
        result((std::string(which) + " GET").c_str(), net == rb::Net::Ok && reply.status == 200 && reply.body == "GET none ",
               static_cast<int>(net), now() - start);
        const std::string large(900000, 'x');
        start = now();
        const rb::Net sent = http->send({"POST", urls["echo"], large, ""}, reply);
        result((std::string(which) + " POST").c_str(), sent == rb::Net::Ok && reply.body == "POST application/json " + large,
               static_cast<int>(sent), now() - start);
        start = now();
        uint64_t got = 0;
        const rb::FetchEnd end = fetch(urls["file"], 5000000, got);
        result((std::string(which) + " download").c_str(), end == rb::FetchEnd::Complete && got == 5000000, static_cast<int>(end),
               now() - start);
        giveUpAt = 0;
    };
    works("first");

    Repeat repeats[] = {{"one.test", 1}, {"two.test", 2}};
    giveUpAt = now() + 60000;
    const int64_t began = now();
    for (Repeat& each : repeats) {
        char repeatName[] = "repeat";
        if (sysThreadCreate(&thread, repeat, &each, 1000, 65536, 0, repeatName) != 0) return 4;
    }
    while (!repeats[0].ended || !repeats[1].ended) sysUsleep(10000);
    giveUpAt = 0;
    const int wrong = repeats[0].wrong + repeats[1].wrong, missing = repeats[0].missing + repeats[1].missing;
    result("two threads at once, wrong results", wrong == 0 && missing == 0, wrong + missing, now() - began);

    for (const char* silence : {"accepts", "handshake", "record", "record-later", "plain", "nowhere", "silent-name"}) {
        if (urls[silence].empty()) continue;
        for (const bool download : {false, true}) {
            stop = stopLookups = false;
            stopAt = now() + 2000;
            giveUpAt = now() + 14000;
            uint64_t got = 0;
            rb::Reply reply;
            bool good = false;
            int end = 0;
            if (download) {
                const rb::FetchEnd fetched = fetch(urls[silence], 1000, got);
                good = fetched == rb::FetchEnd::Stopped;
                end = static_cast<int>(fetched);
            } else {
                const rb::Net net = http->send({"GET", urls[silence], "", ""}, reply);
                good = net == rb::Net::Stopped;
                end = static_cast<int>(net);
            }
            const int64_t late = now() - stopped;
            // curl can't tell a lookup that was ended from one that found nothing.
            const bool lookup = std::strcmp(silence, "silent-name") == 0;
            if (lookup) good |= end == (download ? static_cast<int>(rb::FetchEnd::Offline) : static_cast<int>(rb::Net::Offline));
            good = good && stop && late <= (lookup ? 1200 : 500);
            stopAt = giveUpAt = 0;
            result((std::string(silence) + (download ? " download, stopped" : " GET, stopped")).c_str(), good, end, late);
        }
    }
    stop = stopLookups = false;
    works("later");

    // The DNS server answers this one at once, and the other one late the first time.
    for (const char* found : {"name", "late-name"}) {
        giveUpAt = now() + 30000;
        const int64_t start = now();
        rb::Reply reply;
        const rb::Net net = http->send({"GET", urls[found], "", ""}, reply);
        giveUpAt = 0;
        result(found, net == rb::Net::Ok && reply.body == "GET none ", static_cast<int>(net), now() - start);
    }

    for (const char* silence : {"accepts", "record", "silent-name"}) {
        giveUpAt = now() + 45000;
        const int64_t start = now();
        uint64_t got = 0;
        const rb::FetchEnd end = fetch(urls[silence], 1000, got);
        const int64_t took = now() - start;
        giveUpAt = 0;
        sysUsleep(100000);  // for the log's lines
        result((std::string(silence) + ", never stopped").c_str(), end == rb::FetchEnd::Offline && took > 9000 && took < 35000,
               static_cast<int>(end), took);
    }
    std::fprintf(report, "%s\n", failed ? "FAILED" : "all passed");
    std::fclose(report);
    return failed != 0;
}
