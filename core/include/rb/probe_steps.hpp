// The steps of the test helper that shows how a console's installer behaves. The same on the PS4 and PS5.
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
#include "rb/probe_log.hpp"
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
    // StatusUntil: which package. Empty: the last one that this run installed, and none after its uninstall. An update has its game's
    // content id, so that alone doesn't say which of them it is.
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
// save doesn't ask for a file again that is in the folder with the same name and size, whatever is in it: delete it by hand first.
// phase: none, working, paused, done or failed. kind: game (when it isn't there), update or add-on.
// start and uninstall only take the title ids in "allowed". One bad step refuses the whole file. why: the reason, with the step's
// number, and never an address or another long text of the file.
std::optional<ProbePlan> read_steps(std::string_view json, std::string& why);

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
// True when all steps worked. A step that fails doesn't end the run, but what needs it is skipped: start only when the game itself
// wasn't installed. Once stop is set, no other step begins.
bool run_steps(const ProbePlan&, const ProbeTools&);

}  // namespace rb
