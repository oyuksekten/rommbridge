// The speed test on the PS3 (speed.hpp). It takes the screen, the pads, the threads and the fonts from the app's main.cpp, so that
// they cost what they cost there, but no App and no Queue: nothing of the player's downloads is read or changed.
#include "main.cpp"

#include "speed.hpp"

#include <mbedtls/chachapoly.h>
#include <mbedtls/gcm.h>
#include <mbedtls/sha1.h>

namespace {

// The ciphers and mbedTLS's own SHA-1 in memory. Encrypting takes the same steps as decrypting.
class Ciphers {
public:
    Ciphers() {
        const unsigned char key[32] = {1};
        mbedtls_chachapoly_init(&chacha_);
        mbedtls_gcm_init(&aes128_);
        mbedtls_gcm_init(&aes256_);
        mbedtls_sha1_init(&sha1_);
        mbedtls_chachapoly_setkey(&chacha_, key);
        mbedtls_gcm_setkey(&aes128_, MBEDTLS_CIPHER_ID_AES, key, 128);
        mbedtls_gcm_setkey(&aes256_, MBEDTLS_CIPHER_ID_AES, key, 256);
        mbedtls_sha1_starts_ret(&sha1_);
    }
    ~Ciphers() {
        mbedtls_chachapoly_free(&chacha_);
        mbedtls_gcm_free(&aes128_);
        mbedtls_gcm_free(&aes256_);
        mbedtls_sha1_free(&sha1_);
    }
    Ciphers(const Ciphers&) = delete;
    Ciphers& operator=(const Ciphers&) = delete;

    std::vector<speed::MemoryJob> jobs() {
        const auto gcm = [this](mbedtls_gcm_context& context) {
            return [this, &context](char* data, size_t size) {
                unsigned char* const bytes = reinterpret_cast<unsigned char*>(data);
                mbedtls_gcm_crypt_and_tag(&context, MBEDTLS_GCM_ENCRYPT, size, nonce_, sizeof nonce_, nullptr, 0, bytes, bytes, 16, tag_);
            };
        };
        return {{"ChaCha20-Poly1305",
                 [this](char* data, size_t size) {
                     unsigned char* const bytes = reinterpret_cast<unsigned char*>(data);
                     mbedtls_chachapoly_encrypt_and_tag(&chacha_, size, nonce_, nullptr, 0, bytes, bytes, tag_);
                 }},
                {"AES-128-GCM", gcm(aes128_)},
                {"AES-256-GCM", gcm(aes256_)},
                {"SHA-1 of mbedTLS", [this](char* data, size_t size) {
                     mbedtls_sha1_update_ret(&sha1_, reinterpret_cast<unsigned char*>(data), size);
                 }}};
    }

private:
    mbedtls_chachapoly_context chacha_;
    mbedtls_gcm_context aes128_, aes256_;
    mbedtls_sha1_context sha1_;
    unsigned char nonce_[12] = {}, tag_[16] = {};
};

class SpeedProgram {
public:
    void run() {
        theLog = &unwritten_;
        if (!screen_.start()) return;
        sysModuleLoad(SYSMODULE_FS);
        netInitialize();
        netCtlInit();
        shell_.set_logo(small_file(logoPath));
        const std::string problem = !statusLock_.ready() || !decoder_.ready() ? "The PS3 has no room left for this test. Restart it and try again."
                                                                              : certificates_problem();
        if (!problem.empty()) {
            status_.end = problem;
        } else if (!thread_.start("rb downloads", 1050, work_)) {  // with the name and priority that it has in the app
            status_.end = "The PS3 has no room left for this test. Restart it and try again.";
        }
        while (!exitAsked) frame();
        quit();
        netCtlTerm();
        netDeinitialize();
        screen_.stop();
    }

private:
    // ---- On the download's thread

    void test() {
        try {
            Ciphers ciphers;
            const std::unique_ptr<rb::Http> http = rb::curl_http(rootsPath, &stopping_, &activity_);
            speed::Test({
                            .http = *http,
                            .files = [] { return std::make_unique<Ps3Files>(); },
                            .stop = stopping_,
                            .sleep =
                                [this](int milliseconds) {
                                    for (int slept = 0; slept < milliseconds && !stopping_; slept += 100) usleep(100000);
                                },
                            .seconds =
                                [] {
                                    u64 seconds = 0, nanoseconds = 0;
                                    sysGetCurrentTime(&seconds, &nanoseconds);
                                    return static_cast<uint64_t>(seconds);
                                },
                            .screen = [this](speed::Screen screen) { mode_ = screen; },
                            .frames =
                                [this] {
                                    return speed::Frames{drawn_.exchange(0), drawTime_.exchange(0), built_.exchange(0), buildTime_.exchange(0)};
                                },
                            .show =
                                [this](const speed::Status& status) {
                                    const std::lock_guard<rb::Lock> guard(statusLock_);
                                    status_ = status;
                                    statusChanged_ = true;
                                },
                            .curlCode = [this] { return static_cast<int>(activity_.ended().code); },
                            .menu = [this] { return menuSeen_.exchange(false); },
                            .freeKilobytes = [] { return free_kilobytes(); },
                            .memory = ciphers.jobs(),
                            .position = position_,
                        },
                        sizes_)
                .run();
        } catch (const std::exception&) {
            // The memory is short. status_ keeps what it said: a longer text could need more.
        }
    }

    // ---- On the main thread

    void frame() {
        const int64_t time = now();
        sysUtilCheckCallback();
        menuSeen_ = menuSeen_ || overlay.renews(time);
        // Not the press that started the program, where Circle does that.
        const bool circle = read_pads().held & PadCircle;
        if (circle && circleWasUp_ && !overlay.open()) end_test();
        circleWasUp_ = circleWasUp_ || (!circle && time - begun_ > 1000);
        try {
            update(time);
        } catch (const std::exception&) {
            changed_ = true;
            screen_.show_again(time);
        }
    }

    // stopLookups ends only a lookup that goes on, as when quitting. No request follows it.
    void end_test() {
        stopping_ = true;
        stopLookups = true;
    }

    // As in main.cpp: with Screen::Today it goes round once for each picture of the TV.
    void update(int64_t time) {
        const speed::Screen mode = mode_;
        const int64_t pause = mode == speed::Screen::Still ? 10000 : 1000;
        // What is on the page changes once a second, as Downloads does.
        const bool due = time >= nextLook_ || statusChanged_.exchange(false);
        if (due) {
            nextLook_ = time + pause;
            look(time);
        }
        const bool build = due || mode == speed::Screen::Today || mode == speed::Screen::Drawing;
        if (build) {
            const u64 start = sysGetSystemTime();
            changed_ |= shell_.update(view(), "", time);
            buildTime_ += sysGetSystemTime() - start;
            ++built_;
        }
        if ((changed_ || mode == speed::Screen::Drawing) && overlay.may_draw(time, false)) {
            const u64 start = sysGetSystemTime();
            screen_.drawing();
            shell_.draw();
            changed_ = false;
            drawTime_ += sysGetSystemTime() - start;
            ++drawn_;
            screen_.show(time);
        } else if (build || overlay.renews(time)) {
            screen_.show_again(time);
        } else {
            usleep(mode == speed::Screen::Still ? 50000 : 16000);
        }
    }
    void look(int64_t time) {
        const uint64_t position = position_;
        bytesPerSecond_ = position > shownPosition_ && time > shownAt_
                              ? (position - shownPosition_) * 1000 / static_cast<uint64_t>(time - shownAt_)
                              : 0;
        shownPosition_ = position;
        shownAt_ = time;
    }
    // App::view takes its lock and copies its texts, too.
    rb::View view() {
        if (!statusLock_.ready()) return speed::page(status_, 0, 0, 0);
        const std::lock_guard<rb::Lock> guard(statusLock_);
        return speed::page(status_, shownPosition_, bytesPerSecond_, sizes_.fetch);
    }

    void quit() {
        const int64_t start = now();
        end_test();
        while (!thread_.ended() && now() - start < quitMilliseconds) {
            sysUtilCheckCallback();
            if (screen_.flip_is_late()) usleep(10000);
            else screen_.show_again(now());
        }
        if (!thread_.ended()) {
            screen_.stop();
            sysProcessExit(0);
        }
        thread_.join();
        shell_.forget_pictures();
    }

    const speed::Sizes sizes_;
    Log unwritten_;  // the app's log belongs to the app: nothing calls its write
    Screen screen_{unwritten_};
    rb::Activity activity_;
    CoverDecoder decoder_{[](const Cover&) { return std::string(); }};
    Shell shell_{decoder_, circle_is_ok()};
    std::atomic<bool> stopping_{false}, menuSeen_{false}, statusChanged_{false};
    std::atomic<speed::Screen> mode_{speed::Screen::Still};
    std::atomic<uint64_t> position_{0}, drawn_{0}, drawTime_{0}, built_{0}, buildTime_{0};
    rb::Lock statusLock_;
    speed::Status status_{"Starting", "", 20};  // under statusLock_
    uint64_t shownPosition_ = 0, bytesPerSecond_ = 0;
    int64_t shownAt_ = 0, nextLook_ = 0;
    bool changed_ = true, circleWasUp_ = false;
    const int64_t begun_ = now();
    const std::function<void()> work_ = [this] { test(); };
    Thread thread_;
};

}  // namespace

int main() {
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, system_event, nullptr);
    ioPadInit(7);
    disk::make_folder(std::string(rb::data_folder()));
    SpeedProgram().run();
    return 0;
}
