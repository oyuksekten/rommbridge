// The log of the console test helper.
#pragma once
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// A line for each result: seconds since the start, step, result, bytes, MB/s, free memory. Only for one thread.
class ProbeLog {
public:
    // Milliseconds since the helper's start. Must not go back.
    using Clock = std::function<std::chrono::milliseconds()>;
    // Writes behind what is in the file. secrets: as for hide.
    ProbeLog(std::string path, const std::vector<std::string>& secrets, Clock, std::function<uint64_t()> freeMemory);
    ~ProbeLog();
    ProbeLog(const ProbeLog&) = delete;
    ProbeLog& operator=(const ProbeLog&) = delete;

    // From now on each line has [hidden] in place of this: a token, a key, a server's address or only its host. Also in place of a
    // part of 8 letters or more, whatever the case, and percent-encoded or with JSON's backslashes.
    void hide(std::string_view secret);
    std::string hidden(std::string_view text) const;

    struct Line {
        std::string step, result;
        std::optional<uint64_t> bytes = {};
        std::optional<double> speed = {};  // bytes a second
    };
    // True: the line is on the disk. False: the disk took nothing more, and the line comes before the next one, or it is written but
    // the system couldn't say that it is on the disk. More than 64 KB don't wait: later lines are left out, and counted in a line
    // of their own once the disk takes lines again.
    bool add(const Line&);

private:
    std::string written(const Line&) const;
    bool write_waiting();

    const std::string path_;
    const Clock now_;
    const std::function<uint64_t()> freeMemory_;
    std::vector<std::string> secrets_;  // in small letters
    std::string waiting_;  // not written yet
    size_t leftOut_ = 0;   // lines after those
    int file_ = -1;
};

}  // namespace rb
