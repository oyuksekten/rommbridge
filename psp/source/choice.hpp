// The connection that the player has chosen in the PSP's own Wi-Fi window, kept for the next start. The console's calls come from
// main, so that the PC tests cover it.
#pragma once
#include "rb/files.hpp"
#include "wifi.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

class Choice {
public:
    struct Console {
        std::function<std::vector<Connection>()> saved;  // on the PSP now
        std::function<Connection()> joined;              // now, with id 0
        std::function<void(const char* what, long long value)> log;
    };
    Choice(rb::Files& files, std::string path, Console console) : files_(files), path_(std::move(path)), console_(std::move(console)) {}

    // At the start: the one of the last time, when it is still saved on the PSP.
    void find();
    // After the PSP's window. joined: it joined one, and that is the choice from now on.
    void choose(bool joined);
    // Keeps it for the next start, which asks again without that. Never throws: a failure only goes into the log.
    void save() noexcept;

    int id() const { return id_; }                           // 0: none
    const std::string& network() const { return network_; }  // its name, only for the screen

private:
    void use(int id);

    rb::Files& files_;
    const std::string path_;
    const Console console_;
    int id_ = 0;
    int inFile_ = 0;
    std::string network_;
};
