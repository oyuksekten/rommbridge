#include "first_steps.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

#include "../launcher/starter_mark.h"
#include "../shared.hpp"
#include "starter_call.hpp"

extern "C" {
int sceKernelGetCompiledSdkVersion(uint32_t* version);
int sceKernelGetProsperoCompiledSdkVersion(uint32_t* version);
}

namespace rb::ps5 {

namespace {

// ---- A crash in a step: the log gets it, and the next step is tried ----

void* wayBack[5];
pthread_t stepsThread;
volatile sig_atomic_t inStep = 0;

void crashed(int number, siginfo_t* info, void*) {
    char text[120];
    snprintf(text, sizeof text, "crashed with signal %d, address 0x%llx", number,
             static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(info->si_addr)));
    say(text);
    if (inStep && pthread_equal(pthread_self(), stepsThread)) __builtin_longjmp(wayBack, 1);
    signal(number, SIG_DFL);  // in another thread: it happens again, and the kernel log gets it
}

constexpr int signals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP};

void catch_crashes(bool on) {
    struct sigaction action {};
    if (on) {
        action.sa_sigaction = crashed;
        action.sa_flags = SA_SIGINFO | SA_NODEFER;
    } else {
        action.sa_handler = SIG_DFL;
    }
    sigemptyset(&action.sa_mask);
    for (const int each : signals) sigaction(each, &action, nullptr);
}

__attribute__((noinline)) bool step(const char* name, bool (*body)()) {
    char text[120];
    snprintf(text, sizeof text, "%s...", name);
    say(text);
    volatile bool good = false;
    if (__builtin_setjmp(wayBack) == 0) {
        inStep = 1;
        good = body();
    }
    inStep = 0;
    snprintf(text, sizeof text, "%s: %s", name, good ? "ok" : "FAILED");
    say(text);
    return good;
}

// ---- The steps ----

// The helper's note, once. 0: the app isn't in the starter.
uint64_t take_note() {
    char text[64] = "";
    const int file = open(notePath, O_RDONLY);
    if (file < 0) return 0;
    const ssize_t length = read(file, text, sizeof text - 1);
    close(file);
    unlink(notePath);
    if (length <= 0) return 0;
    text[length] = 0;
    return rb_read_note(text, getpid());
}

bool versions() {
    uint32_t ps4 = 0, ps5 = 0;
    const int first = sceKernelGetCompiledSdkVersion(&ps4), second = sceKernelGetProsperoCompiledSdkVersion(&ps5);
    char text[120];
    snprintf(text, sizeof text, "SDK of this process: %08x and %08x (answers 0x%x and 0x%x)", ps4, ps5, static_cast<unsigned>(first),
             static_cast<unsigned>(second));
    say(text);
    return true;
}

bool memory() {
    char* some = static_cast<char*>(malloc(1000));
    if (!some) return false;
    memset(some, 1, 1000);
    some = static_cast<char*>(realloc(some, 3 << 20));
    const bool good = some && some[999] == 1;
    free(some);
    return good && std::string(100'000, 'a').size() == 100'000;
}

// These need memory of libkernel's own.
bool locks() {
    pthread_mutex_t one;
    if (pthread_mutex_init(&one, nullptr) != 0 || pthread_mutex_lock(&one) != 0) return false;
    pthread_mutex_unlock(&one);
    pthread_mutex_destroy(&one);
    std::mutex mutex;
    std::condition_variable never;
    std::unique_lock lock(mutex);
    return never.wait_for(lock, std::chrono::milliseconds(20)) == std::cv_status::timeout;
}

// The crash of the first console run: this function, called by SDL.
bool keys() {
    pthread_key_t key;
    static int value;
    if (pthread_key_create(&key, nullptr) != 0 || pthread_getspecific(key)) return false;
    const bool good = pthread_setspecific(key, &value) == 0 && pthread_getspecific(key) == &value;
    return pthread_key_delete(key) == 0 && good;
}

bool files() {
    FILE* const file = fopen(logPath, "r");
    if (!file) return false;
    char text[8];
    const bool good = fread(text, 1, sizeof text, file) == sizeof text;
    return fclose(file) == 0 && good;
}

bool exceptions() {
    try {
        throw std::runtime_error("one");
    } catch (const std::exception& error) {
        return std::strcmp(error.what(), "one") == 0;
    }
}

std::string& own() {
    static thread_local std::string text = "new";
    return text;
}

bool threads() {
    own() = "first";
    bool good = false;
    std::thread([&] {
        good = own() == "new" && keys() && exceptions();
        own() = "second";
    }).join();
    return good && own() == "first";
}

bool sockets() {
    const int one = socket(AF_INET, SOCK_STREAM, 0);
    if (one < 0) return false;
    sockaddr_in address{};
    address.sin_len = sizeof address;
    address.sin_family = AF_INET;
    address.sin_port = htons(helloPort);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const bool good = fcntl(one, F_SETFL, O_NONBLOCK) == 0 && fcntl(one, F_SETFL, 0) == 0 &&
                      connect(one, reinterpret_cast<const sockaddr*>(&address), sizeof address) == 0;
    close(one);
    return good;
}

}  // namespace

void say(const char* text) noexcept {
    char line[200] = "app: ";
    size_t length = 5;
    while (*text && length < sizeof line - 1) line[length++] = *text++;
    line[length++] = '\n';
    const int file = open(logPath, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (file < 0) return;
    (void)!write(file, line, length);
    close(file);
}

bool first_steps() noexcept {
    say("started");
    stepsThread = pthread_self();
    catch_crashes(true);
    const uint64_t back = take_note();
    char text[120];
    snprintf(text, sizeof text, "process %d, %s", getpid(), back ? "in the starter" : "not in the starter");
    say(text);
    step("versions", versions);
    // Each of them tells something when "keys" fails, so all are tried then. The last three need keys.
    bool good = step("memory", memory);
    good &= step("locks", locks);
    set_starter_return(back);
    const bool working = step("keys", keys);
    good &= working;
    good &= step("files", files);
    good &= step("sockets", sockets);
    good = good && step("exceptions", exceptions) && step("threads", threads);
    catch_crashes(false);
    if (!good) say("ends here, because not everything works");
    return good;
}

}  // namespace rb::ps5
