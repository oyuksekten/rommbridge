// The test helper that shows how a console's installer behaves: the steps in its file, its log, and its answer to the test app.
// The same on the PS4 and PS5.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rb/http.hpp"
#include "rb/installer.hpp"
#include "rb/package.hpp"
#include "rb/stream_server.hpp"

namespace rb {

enum class ProbeDo { Note, Wait, Stream, Save, InstallSaved, StatusUntil, Start, Uninstall, Running };
// Each kind of step uses only its own fields.
struct ProbeStep {
    ProbeDo what = ProbeDo::Note;
    std::string text = {};                    // Note
    int seconds = 0;                          // Wait
    std::string url = {};                     // Stream, Save: the file's address
    uint64_t size = 0;                        // Stream, Save
    std::string file = {};                    // Save: the last part of the address. InstallSaved: the name of a file that Save made
    InstallPhase phase = InstallPhase::None;  // StatusUntil
    int minutes = 0;                          // StatusUntil: the longest wait
    // StatusUntil: which package. Empty: the last one that this run installed. An update has its game's content id, so that alone
    // doesn't say which of them it is.
    std::string contentId = {};
    PackageKind kind = PackageKind::Game;
    std::string titleId = {};  // Start, Uninstall
};
struct ProbePlan {
    std::vector<ProbeStep> steps;
    std::string tokenServer = {};  // the only one that gets the token, in origin_of's form. Empty: none does
};
// Reads all of steps.json:
//   {"allowed": ["CUSA00000"], "token_server": "https://romm.example.com", "steps": [
//     {"do": "note", "text": "..."}, {"do": "wait", "seconds": 60},
//     {"do": "stream", "url": "https://...", "size": 1000}, {"do": "save", "url": "https://.../name.pkg", "size": 1000},
//     {"do": "install_saved", "file": "name.pkg"}, {"do": "status_until", "phase": "done", "minutes": 30},
//     {"do": "status_until", "phase": "none", "minutes": 1, "content_id": "...", "kind": "update"},
//     {"do": "start", "title_id": "CUSA00000"}, {"do": "uninstall", "title_id": "CUSA00000"}, {"do": "running"}]}
// Only addresses with the scheme, host and port of token_server are asked with the token. Without that field none is.
// phase: none, working, paused, done or failed. kind: game (when it isn't there), update or add-on.
// start and uninstall only take the title ids in "allowed". One bad step refuses the whole file. why: the reason, with the step's
// number, and never an address or another long text of the file.
std::optional<ProbePlan> read_steps(std::string_view json, std::string& why);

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
    // The line is on the disk when this returns. False when the disk refused it: then it comes before the next one.
    bool add(const Line&);

private:
    const std::string path_;
    const Clock now_;
    const std::function<uint64_t()> freeMemory_;
    std::vector<std::string> secrets_;  // in small letters
    std::string waiting_;
    int file_ = -1;
};

struct ProbeTools {
    Installer& installer;
    ProbeLog& log;
    StreamServer& server;  // started. What is offered on it stays when the steps are over
    std::string token;     // RomM's. It goes only into the header of requests to the plan's tokenServer
    std::string folder;    // for saved packages. Made when it isn't there, but not the one above it
    // Kept by the server's sources, so what they capture must outlive the server. http is called by several threads.
    std::function<std::unique_ptr<Http>()> http;
    ProbeLog::Clock now;
    StreamServer::Wait wait;
    const std::atomic<bool>& stop;  // the program ends
};
// True when all steps worked. A step that fails doesn't end the run, but what needs it is skipped.
bool run_steps(const ProbePlan&, const ProbeTools&);

// Answers GET /hello?key=<key> on 127.0.0.1 with two lines: the version, and the seconds since the helper's start. 403 without the
// right key.
class HelloServer {
public:
    // port 0: any free one. With an empty key it refuses everybody.
    HelloServer(uint16_t port, std::string key, std::string version, ProbeLog::Clock);
    ~HelloServer();  // within about 0.1 seconds
    HelloServer(const HelloServer&) = delete;
    HelloServer& operator=(const HelloServer&) = delete;

    bool start();  // false when the port is taken
    uint16_t port() const;

private:
    struct Impl;
    const std::unique_ptr<Impl> impl_;
};

}  // namespace rb
