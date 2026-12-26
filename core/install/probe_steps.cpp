// Plain BSD files and sockets, as in stream_server.cpp. What fails is said in fixed words, never with an address in them.
#include "rb/probe_steps.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <json-c/json.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <mutex>
#include <new>
#include <set>
#include <thread>
#include <utility>

#include "../source/text.hpp"
#include "rb/url.hpp"

namespace rb {
namespace {

using std::chrono::milliseconds;
using namespace std::chrono_literals;

// Reading steps.json

constexpr size_t mostJsonBytes = 1 << 20, mostTextBytes = 500, mostUrlBytes = 2000, mostNameBytes = 200;
constexpr int64_t mostSeconds = 24 * 60 * 60, mostMinutes = 24 * 60, mostSize = int64_t{1} << 40;

struct FreeJson {
    void operator()(json_object* value) const { json_object_put(value); }
    void operator()(json_tokener* tokener) const { json_tokener_free(tokener); }
};
using Json = std::unique_ptr<json_object, FreeJson>;

// Nothing unless the text is JSON and nothing else.
Json parse(std::string_view text) {
    const std::unique_ptr<json_tokener, FreeJson> tokener(json_tokener_new_ex(32));
    if (!tokener) throw std::bad_alloc();
    // Not with JSON_TOKENER_STRICT: then json-c takes no letter outside ASCII.
    Json value(json_tokener_parse_ex(tokener.get(), text.data(), static_cast<int>(text.size())));
    const json_tokener_error error = json_tokener_get_error(tokener.get());
    if (error == json_tokener_error_memory) throw std::bad_alloc();
    const size_t end = json_tokener_get_parse_end(tokener.get());
    const bool good = error == json_tokener_success && text.find_first_not_of(" \t\r\n", end) == text.npos;
    return good ? std::move(value) : nullptr;
}

json_object* member(json_object* object, const char* name) {
    json_object* value = nullptr;
    json_object_object_get_ex(object, name, &value);
    return value;
}
std::optional<std::string> text_of(json_object* value) {
    if (!json_object_is_type(value, json_type_string)) return {};
    return std::string(json_object_get_string(value), static_cast<size_t>(json_object_get_string_len(value)));
}
template <typename Number>
bool read_number(json_object* value, int64_t most, Number& number) {
    if (!json_object_is_type(value, json_type_int)) return false;
    const int64_t found = json_object_get_int64(value);  // the nearest one when it is too large
    number = static_cast<Number>(found);
    return found >= 1 && found <= most;
}

struct Form {
    const char* name;
    ProbeDo what;
    std::vector<std::string_view> needed, optional;
};
const std::vector<Form>& forms() {
    static const std::vector<Form> all = {{"note", ProbeDo::Note, {"text"}, {}},
                                          {"wait", ProbeDo::Wait, {"seconds"}, {}},
                                          {"stream", ProbeDo::Stream, {"url", "size"}, {}},
                                          {"save", ProbeDo::Save, {"url", "size"}, {}},
                                          {"install_saved", ProbeDo::InstallSaved, {"file"}, {}},
                                          {"status_until", ProbeDo::StatusUntil, {"phase", "minutes"}, {"content_id", "kind"}},
                                          {"start", ProbeDo::Start, {"title_id"}, {}},
                                          {"uninstall", ProbeDo::Uninstall, {"title_id"}, {}},
                                          {"running", ProbeDo::Running, {}, {}}};
    return all;
}
const char* name_of(ProbeDo what) {
    for (const Form& form : forms())
        if (form.what == what) return form.name;
    return "";
}

constexpr std::pair<const char*, InstallPhase> phases[] = {{"none", InstallPhase::None},
                                                           {"working", InstallPhase::Working},
                                                           {"paused", InstallPhase::Paused},
                                                           {"done", InstallPhase::Done},
                                                           {"failed", InstallPhase::Failed}};
constexpr std::pair<const char*, PackageKind> kinds[] = {{"game", PackageKind::Game},
                                                         {"update", PackageKind::Update},
                                                         {"add-on", PackageKind::AddOn}};
template <typename Value, size_t count>
const char* word_for(const std::pair<const char*, Value> (&words)[count], Value value) {
    for (const auto& [word, each] : words)
        if (each == value) return word;
    return "other";
}
template <typename Value, size_t count>
bool read_word(json_object* json, const std::pair<const char*, Value> (&words)[count], Value& value) {
    const std::optional<std::string> text = text_of(json);
    for (const auto& [word, each] : words) {
        if (text != word) continue;
        value = each;
        return true;
    }
    return false;
}

// A word from the file for a reason. Empty when it doesn't look like a mistyped word: it could be an address or the token.
std::string shown(std::string_view word) {
    constexpr size_t longestName = 14;  // of those there are
    const auto plain = [](char c) { return (c >= 'a' && c <= 'z') || c == '_'; };
    return !word.empty() && word.size() <= longestName && std::all_of(word.begin(), word.end(), plain) ? " \"" + std::string(word) + "\"" : "";
}

// The character at a place of a text, which can be percent-encoded or be written with one of JSON's backslashes, and how many bytes
// it takes there.
std::pair<char, size_t> character_at(std::string_view text, size_t at) {
    const auto hex = [&](size_t from, size_t digits) -> std::optional<unsigned> {
        if (text.size() < from + digits) return {};
        unsigned value = 0;
        const char* const first = text.data() + from;
        const auto [end, error] = std::from_chars(first, first + digits, value, 16);
        if (error != std::errc() || end != first + digits) return {};
        return value;
    };
    if (text[at] == '%') {
        if (const auto value = hex(at + 1, 2)) return {static_cast<char>(*value), 3};
    }
    if (text[at] == '\\' && at + 1 < text.size()) {
        const char next = text[at + 1];
        if (next == '/' || next == '\\' || next == '"') return {next, 2};
        if (next == 'u') {
            if (const auto value = hex(at + 2, 4); value && *value < 0x80) return {static_cast<char>(*value), 6};
        }
    }
    return {text[at], 1};
}

bool is_file_name(std::string_view name) {
    constexpr std::string_view ending = ".pkg";
    return name.size() > ending.size() && name.size() <= mostNameBytes && name.front() != '.' && name.ends_with(ending) &&
           name.find_first_of("/\\") == name.npos && safe_in_header(name);
}

// The last part of the address's path, as a name.
std::string file_of(std::string_view url) {
    url.remove_prefix(url.find("://") + 3);
    url = url.substr(0, url.find_first_of("?#"));
    const size_t slash = url.rfind('/');
    if (slash == url.npos) return {};
    url.remove_prefix(slash + 1);
    std::string name;
    for (size_t at = 0; at < url.size();) {
        const auto [c, length] = url[at] == '%' ? character_at(url, at) : std::pair(url[at], size_t{1});
        name += c;
        at += length;
    }
    return name;
}

bool read_url(json_object* value, std::string& url) {
    url = text_of(value).value_or("");
    if (url.size() > mostUrlBytes || origin_of(url).empty()) return false;
    // A name and password in it would be one more secret.
    const size_t host = url.find("://") + 3;
    return url.substr(host, url.find_first_of("/?#", host) - host).find('@') == url.npos;
}

// "https://romm.example.com:443". Empty unless it is an address with nothing behind the port and without a user.
std::string read_origin(json_object* value) {
    const std::string text = text_of(value).value_or("");
    const size_t mark = text.find("://");
    return mark == text.npos || text.find_first_of("/?#@", mark + 3) != text.npos ? "" : origin_of(text);
}

// What is wrong with the field, or nothing.
std::string read_field(std::string_view name, json_object* value, ProbeStep& step) {
    const auto whole = [](int64_t most) { return "has to be a whole number from 1 to " + std::to_string(most); };
    const char* const idForm = "has to be like \"CUSA00000\"";
    if (name == "text") {
        step.text = text_of(value).value_or("");
        if (step.text.empty() || step.text.size() > mostTextBytes)
            return "has to be a text of 1 to " + std::to_string(mostTextBytes) + " bytes";
    } else if (name == "seconds") {
        if (!read_number(value, mostSeconds, step.seconds)) return whole(mostSeconds);
    } else if (name == "minutes") {
        if (!read_number(value, mostMinutes, step.minutes)) return whole(mostMinutes);
    } else if (name == "size") {
        if (!read_number(value, mostSize, step.size)) return whole(mostSize);
    } else if (name == "url") {
        if (!read_url(value, step.url)) return "has to be a whole http or https address, percent-encoded and without a user";
        if (step.what == ProbeDo::Save && !is_file_name(step.file = file_of(step.url))) return "has to end with a file name with .pkg";
    } else if (name == "file") {
        step.file = text_of(value).value_or("");
        if (!is_file_name(step.file)) return "has to be a file name with .pkg, without a folder";
    } else if (name == "phase") {
        if (!read_word(value, phases, step.phase)) return "has to be none, working, paused, done or failed";
    } else if (name == "kind") {
        if (!read_word(value, kinds, step.kind)) return "has to be game, update or add-on";
    } else if (name == "content_id") {
        step.contentId = text_of(value).value_or("");
        if (!is_content_id(step.contentId) || step.contentId[6] != '-' || !is_title_id(step.contentId.substr(7, 9)))
            return "has to be like \"EP0000-CUSA00000_00-ALPHA00000000000\"";
    } else {
        step.titleId = text_of(value).value_or("");
        if (!is_title_id(step.titleId)) return idForm;
    }
    return {};
}

// What is wrong with the step, or nothing. before: those that were read already.
std::string read_step(json_object* json, const std::set<std::string>& allowed, const std::vector<ProbeStep>& before, ProbeStep& step) {
    if (!json_object_is_type(json, json_type_object)) return ": it has to be {...}";
    const std::optional<std::string> name = text_of(member(json, "do"));
    if (!name) return ": \"do\" is missing or isn't a text";
    const Form* form = nullptr;
    for (const Form& each : forms())
        if (*name == each.name) form = &each;
    if (!form) return shown(*name).empty() ? ": there is no such step" : ": there is no step" + shown(*name);
    step.what = form->what;

    const std::string start = " (" + *name + "): ";
    const auto in = [](const std::vector<std::string_view>& names, std::string_view one) {
        return std::find(names.begin(), names.end(), one) != names.end();
    };
    json_object_object_foreach(json, key, value) {
        const std::string_view field = key;
        if (field == "do") continue;
        if (!in(form->needed, field) && !in(form->optional, field))
            return start + (shown(field).empty() ? "there is a field that it doesn't have" : "there is no field" + shown(field));
        if (const std::string wrong = read_field(field, value, step); !wrong.empty())
            return start + "\"" + std::string(field) + "\" " + wrong;
    }
    for (const std::string_view each : form->needed)
        if (!json_object_object_get_ex(json, std::string(each).c_str(), nullptr))
            return start + "\"" + std::string(each) + "\" is missing";

    if (!step.titleId.empty() && allowed.count(step.titleId) == 0) return start + step.titleId + " isn't in \"allowed\"";
    if (step.what == ProbeDo::StatusUntil && step.contentId.empty()) {
        if (json_object_object_get_ex(json, "kind", nullptr)) return start + "\"kind\" needs a \"content_id\"";
        const bool installs = std::any_of(before.begin(), before.end(), [](const ProbeStep& each) {
            return each.what == ProbeDo::Stream || each.what == ProbeDo::InstallSaved;
        });
        if (!installs) return start + "no step before it installs a package, so it needs a \"content_id\"";
    }
    for (size_t i = 0; step.what == ProbeDo::Save && i < before.size(); ++i)
        if (before[i].what == ProbeDo::Save && before[i].file == step.file && before[i].url != step.url)
            return start + "step " + std::to_string(i + 1) + " saves another file with this name";
    return {};
}

// Files

// How many bytes were written: fewer after an error, which is in errno.
size_t write_all(int file, const char* data, size_t size) {
    size_t done = 0;
    while (done < size) {
        const ssize_t written = write(file, data + done, size - done);
        if (written > 0) {
            done += static_cast<size_t>(written);
        } else if (written == 0 || errno != EINTR) {
            if (written == 0) errno = ENOSPC;
            break;
        }
    }
    return done;
}

struct File {
    explicit File(int number) : number(number) {}
    ~File() {
        if (number >= 0) close(number);
    }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    int number;
};

std::optional<uint64_t> size_of(const std::string& path) {
    struct stat info {};
    if (stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) return {};
    return static_cast<uint64_t>(info.st_size);
}

// A download that can go on after a restart, also after one without a warning. Its bytes are in "<path>.part" until it is whole, and
// "<path>.part.txt" has three lines: the size of the whole file, how many bytes are surely on the disk, and the server's validator.
class PartFile {
public:
    PartFile(std::string path, uint64_t size) : path_(std::move(path)), size_(size) { waiting_.reserve(blockBytes); }

    std::string validator;

    uint64_t length() const { return written_ + waiting_.size(); }
    int error() const { return error_; }  // the system's number for the first call that failed, or 0

    // Goes on with what is there, or begins anew.
    bool open() {
        file_.number = ::open(part().c_str(), O_RDWR | O_CREAT, 0666);
        if (file_.number < 0) return failed();
        read_note();
        return written_ > 0 ? cut() : restart();
    }
    bool restart() {
        unlink(note().c_str());
        kept_ = written_ = 0;
        waiting_.clear();
        validator.clear();
        return cut();
    }
    bool add(const char* data, size_t size) {
        if (error_ != 0) return false;
        waiting_.append(data, size);
        return waiting_.size() < blockBytes || flush();
    }
    // What came so far stays, whatever happens next.
    bool keep() {
        if (kept_ == length() && error_ == 0) return true;
        if (!sync()) return false;
        const std::string text = std::to_string(size_) + "\n" + std::to_string(written_) + "\n" + validator + "\n";
        const std::string fresh = note() + ".new";
        {
            const File file(::open(fresh.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666));
            if (file.number < 0 || write_all(file.number, text.data(), text.size()) != text.size() || fsync(file.number) != 0)
                return failed();
        }
        if (rename(fresh.c_str(), note().c_str()) != 0) return failed();
        kept_ = written_;
        return true;
    }
    bool finish() {
        if (!sync()) return false;
        if (rename(part().c_str(), path_.c_str()) != 0) return failed();
        unlink(note().c_str());
        return true;
    }

private:
    static constexpr size_t blockBytes = 1 << 20;

    std::string part() const { return path_ + ".part"; }
    std::string note() const { return path_ + ".part.txt"; }
    bool failed() {
        if (error_ == 0) error_ = errno;
        return false;
    }
    bool flush() {
        if (error_ != 0) return false;
        const size_t done = write_all(file_.number, waiting_.data(), waiting_.size());
        const bool good = done == waiting_.size();
        if (!good) failed();
        written_ += done;
        waiting_.erase(0, done);
        return good;
    }
    bool sync() { return flush() && (fsync(file_.number) == 0 || failed()); }
    // Only what is counted stays in the file.
    bool cut() {
        const off_t end = static_cast<off_t>(written_);
        return (ftruncate(file_.number, end) == 0 && lseek(file_.number, end, SEEK_SET) == end) || failed();
    }
    void read_note() {
        const File file(::open(note().c_str(), O_RDONLY));
        if (file.number < 0) return;
        char data[1024];
        const ssize_t got = read(file.number, data, sizeof data);
        std::string_view text(data, got > 0 ? static_cast<size_t>(got) : 0);
        std::string_view parts[3];
        for (std::string_view& each : parts) {
            const size_t end = text.find('\n');
            if (end == text.npos) return;
            each = text.substr(0, end);
            text.remove_prefix(end + 1);
        }
        const auto size = number<uint64_t>(parts[0]), kept = number<uint64_t>(parts[1]);
        const std::optional<uint64_t> there = size_of(part());
        // Without a validator nobody can say whether the server's file is still the same.
        if (size != size_ || !kept || !there || *kept > *there || *kept > size_ || parts[2].empty()) return;
        // A whole one lacks a byte, so that the server is asked: only its answer tells whether the file is still the same.
        written_ = std::min(*kept, size_ - 1);
        validator = parts[2];
    }

    const std::string path_;
    const uint64_t size_;
    File file_{-1};
    std::string waiting_;
    uint64_t written_ = 0, kept_ = 0;  // kept_: as the note says, 0 without one
    int error_ = 0;
};

// Http objects, which keep their connections. Each is used by one thread at a time.
class HttpPool {
public:
    explicit HttpPool(std::function<std::unique_ptr<Http>()> make) : make_(std::move(make)) {}

    FetchEnd fetch(const Fetch& request, const Sink& sink) {
        std::unique_ptr<Http> http;
        {
            const std::lock_guard guard(mutex_);
            if (!free_.empty()) {
                http = std::move(free_.back());
                free_.pop_back();
            }
        }
        if (!http) http = make_();
        const FetchEnd end = http->fetch(request, sink);
        const std::lock_guard guard(mutex_);
        free_.push_back(std::move(http));
        return end;
    }

private:
    const std::function<std::unique_ptr<Http>()> make_;
    std::mutex mutex_;
    std::vector<std::unique_ptr<Http>> free_;
};

const char* reason_for(FetchEnd end) {
    switch (end) {
        case FetchEnd::Complete: return "it is whole";
        case FetchEnd::BadCertificate: return "the server's certificate isn't trusted";
        case FetchEnd::Stopped: return "it was stopped";
        case FetchEnd::SinkFailed: return "there isn't enough memory";
        case FetchEnd::Unauthorized: return "the server refuses the token";
        case FetchEnd::Missing: return "the server doesn't have the file";
        case FetchEnd::ServerBusy: return "the server is busy";
        case FetchEnd::Changed: return "the file isn't the same any more, or it has another size";
        case FetchEnd::Redirected: return "the server sends elsewhere";
        case FetchEnd::Offline: break;
    }
    return "the server doesn't answer";
}

std::string code_text(int32_t code) {
    char text[24];
    std::snprintf(text, sizeof text, "code 0x%08x", static_cast<unsigned>(code));
    return text;
}

struct Outcome {
    enum { Ok, Failed, Skipped } end;
    std::string text;
    std::optional<uint64_t> bytes = {};
    std::optional<double> speed = {};
};
Outcome ok(std::string text) { return {Outcome::Ok, std::move(text)}; }
Outcome failed(std::string text) { return {Outcome::Failed, std::move(text)}; }
Outcome skipped(std::string text) { return {Outcome::Skipped, std::move(text)}; }

std::optional<double> speed_of(uint64_t from, uint64_t to, milliseconds time) {
    if (time <= 0ms || to < from) return {};
    return static_cast<double>(to - from) * 1000 / static_cast<double>(time.count());
}

class Run {
public:
    explicit Run(const ProbeTools& tools) : tools_(tools), https_(std::make_shared<HttpPool>(tools.http)) {}

    bool all(const ProbePlan& plan) {
        tokenServer_ = plan.tokenServer;
        tools_.log.hide(tools_.token);
        if (!tokenServer_.empty()) tools_.log.hide(tokenServer_);
        for (const ProbeStep& step : plan.steps)
            if (!step.url.empty()) tools_.log.hide(origin_of(step.url));
        bool good = true;
        for (size_t i = 0; i < plan.steps.size(); ++i) {
            name_ = std::to_string(i + 1) + " " + name_of(plan.steps[i].what);
            asked_.clear();
            Outcome outcome = failed("");
            try {
                outcome = one(plan.steps[i]);
            } catch (const std::exception& error) {
                outcome = failed(error.what());
            }
            if (tools_.stop) {
                log("stopped");
                return false;
            }
            good = good && outcome.end == Outcome::Ok;
            const char* const word = outcome.end == Outcome::Ok ? "ok: " : outcome.end == Outcome::Failed ? "failed: " : "skipped: ";
            log(word + outcome.text, outcome.bytes, outcome.speed);
        }
        return good;
    }

private:
    // A package that this run read, or that a step named.
    struct Known {
        PackageInfo info;
        bool read = false;        // else only its ids and kind are known
        bool failed = false;      // its last install, as far as this run saw
        bool unfinished = false;  // it wasn't done in time. It may be later
        std::string offer = {};   // its name on the server, when it was streamed last
    };

    // A line about every 10 seconds, with the speed since the one before.
    class Progress {
    public:
        Progress(Run& run, uint64_t bytes) : run_(run), at_(run.tools_.now()), bytes_(bytes) {}
        bool due() const { return run_.tools_.now() - at_ >= 10s; }
        void show(const std::string& text, uint64_t bytes) {
            const milliseconds now = run_.tools_.now();
            run_.log(text, bytes, speed_of(bytes_, bytes, now - at_));
            at_ = now;
            bytes_ = bytes;
        }

    private:
        Run& run_;
        milliseconds at_;
        uint64_t bytes_;
    };

    // Waits between tries, and gives up when no byte has come for too long.
    class Patience {
    public:
        Patience(const ProbeTools& tools, milliseconds most) : tools_(tools), most_(most), since_(tools.now()) {}
        // came: whether the last try brought bytes. False: no more tries.
        bool again(FetchEnd end, bool came) {
            if (end != FetchEnd::Offline && end != FetchEnd::ServerBusy) return false;
            if (came) {
                delay_ = 1s;
                since_ = tools_.now();
            }
            if (tools_.now() - since_ >= most_ || !tools_.wait(delay_, tools_.stop)) return false;
            delay_ = std::min<milliseconds>(delay_ * 2, 10s);
            return true;
        }

    private:
        const ProbeTools& tools_;
        const milliseconds most_;
        milliseconds since_, delay_ = 1s;
    };

    void log(const std::string& text, std::optional<uint64_t> bytes = {}, std::optional<double> speed = {}) {
        tools_.log.add({name_, text + asked_, bytes, speed});
    }

    // For the whole file of a step. Every request of the steps comes from here, so nowhere else is decided who gets the token.
    Fetch request_for(const ProbeStep& step) {
        Fetch request;
        request.url = step.url;
        request.expectedSize = step.size;
        // Http would leave out a token with control characters: then the log mustn't say that it was sent.
        const bool with = !tokenServer_.empty() && origin_of(step.url) == tokenServer_ && !tools_.token.empty() && safe_in_header(tools_.token);
        if (with) request.bearer = tools_.token;
        asked_ = with ? ", with token" : ", without token";
        return request;
    }

    Outcome one(const ProbeStep& step) {
        switch (step.what) {
            case ProbeDo::Note:
                tools_.installer.notify(tools_.log.hidden(step.text));
                return ok(step.text);
            case ProbeDo::Wait:
                tools_.wait(std::chrono::seconds(step.seconds), tools_.stop);
                return ok("waited " + std::to_string(step.seconds) + " s");
            case ProbeDo::Stream: return stream(step);
            case ProbeDo::Save: return save(step);
            case ProbeDo::InstallSaved: return install_saved(step);
            case ProbeDo::StatusUntil: return status_until(step);
            case ProbeDo::Start: return start(step);
            case ProbeDo::Uninstall: return uninstall(step);
            case ProbeDo::Running: break;
        }
        return running();
    }

    Known& known(const PackageInfo& info) {
        for (size_t i = 0; i < packages_.size(); ++i) {
            const PackageInfo& each = packages_[i].info;
            if (each.contentId != info.contentId || each.kind != info.kind || each.version != info.version) continue;
            // The one that was read last is the last one.
            const auto place = packages_.begin() + static_cast<ptrdiff_t>(i);
            std::rotate(place, place + 1, packages_.end());
            return packages_.back();
        }
        packages_.push_back({info});
        return packages_.back();
    }

    // Until install is called with the same source, the step has failed, and nobody knows for which title.
    void begin_install(const std::string& source) {
        last_.reset();
        unread_.insert(source);
    }
    // address: what the console gets. offer: the package's name on the server, or empty.
    Outcome install(const std::string& source, const PackageInfo& info, const std::string& address, uint64_t size,
                    const std::string& offer) {
        unread_.erase(source);
        last_ = info;
        Known& package = known(info);
        package.read = package.failed = true;
        package.info = info;
        package.offer = offer;
        package.unfinished = false;
        // A task from before a restart: with a second one, the console would have the package twice.
        const InstallPhase phase = tools_.installer.status(info).phase;
        const bool there = phase == InstallPhase::Working || phase == InstallPhase::Paused;
        const int32_t code = there ? tools_.installer.resume(info) : tools_.installer.install(address, info, size);
        // One that works already may not like to be told so.
        package.failed = code != 0 && phase != InstallPhase::Working;
        const std::string version = info.version.empty() ? "" : " " + info.version;
        std::string text = info.contentId + ", " + word_for(kinds, info.kind) + version + ", " + info.title;
        if (package.failed) return failed(code_text(code) + (there ? " for going on with " : " for installing ") + text);
        if (code != 0) text += ", " + code_text(code);
        return ok((there ? "goes on: " : "installing ") + text);
    }

    // The same after a restart, because the console's installer keeps the address. The size is in it so that two makes of one
    // version don't take each other's place.
    static std::string offer_name(const PackageInfo& info, uint64_t size) {
        std::string name = info.contentId + "-" + (info.kind == PackageKind::AddOn ? "addon" : word_for(kinds, info.kind)) + "-" +
                           info.version + "-" + std::to_string(size);
        for (char& c : name)
            if (!((c >= '0' && c <= '9') || (lower(c) >= 'a' && lower(c) <= 'z'))) c = '-';
        return name;
    }

    Outcome stream(const ProbeStep& step) {
        begin_install(step.url);
        const Fetch request = request_for(step);

        std::string validator, why;
        FetchEnd end = FetchEnd::Complete;
        const ReadAt read = [&](uint64_t offset, char* buffer, size_t length) {
            Fetch part = request;
            part.offset = offset;
            part.end = offset + length;
            part.stop = &tools_.stop;
            part.validator = &validator;
            Patience patience(tools_, 2min);
            for (bool came = false;; came = false) {
                end = https_->fetch(part, [&](const char* data, size_t size) {
                    std::copy(data, data + size, buffer + (part.offset - offset));
                    part.offset += size;
                    return came = true;
                });
                if (part.offset == part.end) return true;
                if (!patience.again(end, came)) return false;
            }
        };
        const std::optional<PackageInfo> info = read_package(step.size, read, why);
        if (!info) return failed(end == FetchEnd::Complete ? why : why + ": " + reason_for(end));

        const std::string name = offer_name(*info, step.size);
        // The server can call this when the run is over, so it holds all that it uses.
        tools_.server.offer(name, {step.size, [https = https_, request, validator](uint64_t from, uint64_t to, const Sink& sink,
                                                                                    const std::atomic<bool>& stop) {
                                       Fetch part = request;
                                       std::string own = validator;
                                       part.offset = from;
                                       part.end = to;
                                       part.stop = &stop;
                                       part.validator = &own;
                                       return https->fetch(part, sink);
                                   }});
        const std::string address = "http://127.0.0.1:" + std::to_string(tools_.server.port()) + "/" + name + ".pkg";
        return install(step.url, *info, address, step.size, name);
    }

    std::string path_of(const std::string& file) const { return tools_.folder + "/" + file; }

    Outcome save(const ProbeStep& step) {
        const std::string path = path_of(step.file);
        unsaved_.insert(step.file);
        const auto saved = [&](std::string text) {
            unsaved_.erase(step.file);
            Outcome outcome = ok(std::move(text));
            outcome.bytes = step.size;
            return outcome;
        };
        if (size_of(path) == step.size) return saved("it was there already, so nothing was asked");

        mkdir(tools_.folder.c_str(), 0777);
        PartFile part(path, step.size);
        const auto cannot_write = [&] { return failed("couldn't write the file, error " + std::to_string(part.error())); };
        if (!part.open()) return cannot_write();
        const milliseconds began = tools_.now();
        uint64_t received = 0, wentOn = part.length();
        Progress progress(*this, wentOn);
        const std::string of = "saving of " + std::to_string(step.size);
        std::string doing = of;
        const auto look = [&] {
            if (!progress.due()) return true;
            const bool good = part.keep();
            progress.show(doing, part.length());
            return good;
        };

        Fetch request = request_for(step);
        request.stop = &tools_.stop;
        request.validator = &part.validator;
        request.keepGoing = look;
        Patience patience(tools_, 60min);
        for (int changes = 0;;) {
            const uint64_t before = request.offset = part.length();
            const FetchEnd end = https_->fetch(request, [&](const char* data, size_t size) {
                doing = of;
                received += size;
                return part.add(data, size);
            });
            if (part.error() != 0) return cannot_write();
            if (end == FetchEnd::Complete) {
                if (!part.finish()) return cannot_write();
                Outcome outcome = saved(wentOn > 0 ? "saved, went on from " + std::to_string(wentOn) : "saved");
                outcome.speed = speed_of(0, received, tools_.now() - began);
                return outcome;
            }
            // Another version of the file: from its start. One that is new each time would never be whole.
            if (end == FetchEnd::Changed && before > 0 && ++changes <= 3) {
                wentOn = 0;
                if (!part.restart()) return cannot_write();
                progress.show("the file is another one now, starting over", 0);
                continue;
            }
            // For the next run, and because the program may be ended during the wait.
            if (!part.keep()) return cannot_write();
            doing = std::string(reason_for(end)) + ", trying again";
            if (!patience.again(end, part.length() > before)) return failed(reason_for(end));
            if (!look()) return cannot_write();
        }
    }

    Outcome install_saved(const ProbeStep& step) {
        const std::string path = path_of(step.file);
        begin_install(path);
        if (unsaved_.count(step.file) != 0) return skipped("the file wasn't saved");
        const File file(open(path.c_str(), O_RDONLY));
        const std::optional<uint64_t> size = size_of(path);
        if (file.number < 0 || !size) return failed("there is no saved file with this name");
        std::string why;
        const ReadAt read = [&](uint64_t offset, char* buffer, size_t length) {
            for (size_t done = 0; done < length;) {
                const ssize_t got = pread(file.number, buffer + done, length - done, static_cast<off_t>(offset + done));
                if (got > 0) done += static_cast<size_t>(got);
                else if (got == 0 || errno != EINTR) return false;
            }
            return true;
        };
        const std::optional<PackageInfo> info = read_package(*size, read, why);
        if (!info) return failed(why);
        return install(path, *info, path, *size, "");
    }

    static PackageInfo only_title(const std::string& titleId) {
        PackageInfo info{};
        info.console = titleId.compare(0, 4, "PPSA") == 0 ? PackageFor::Ps5 : PackageFor::Ps4;
        info.kind = PackageKind::Game;
        info.titleId = titleId;
        return info;
    }

    // Of a step that names a package: the one that was read last, or else what its content id says.
    Known& named(const ProbeStep& step) {
        for (size_t i = packages_.size(); i-- > 0;)
            if (packages_[i].info.contentId == step.contentId && packages_[i].info.kind == step.kind) return packages_[i];
        PackageInfo info = only_title(step.contentId.substr(7, 9));
        info.contentId = step.contentId;
        info.kind = step.kind;
        return known(info);
    }

    Outcome status_until(const ProbeStep& step) {
        if (step.contentId.empty() && !last_) return skipped("the package before it wasn't installed");
        Known& package = step.contentId.empty() ? known(*last_) : named(step);
        if (package.failed) return skipped("the package wasn't installed");

        const milliseconds began = tools_.now(), end = began + std::chrono::minutes(step.minutes);
        InstallStatus status = tools_.installer.status(package.info);
        const uint64_t before = status.done;
        const auto text = [&] {
            std::string all = word_for(phases, status.phase);
            if (status.total > 0) all += " of " + std::to_string(status.total);
            if (status.code != 0) all += ", " + code_text(status.code);
            if (const auto state = tools_.server.state(package.offer)) {
                if (state->waiting) all += ", " + std::string(reason_for(FetchEnd::Offline));
                if (state->ended) all += ", " + std::string(reason_for(*state->ended));
            }
            return all;
        };
        // What comes after these without another step. After Done, the package can still be on its way out: then None comes.
        const auto over = [&] {
            if (step.phase == InstallPhase::None) return false;
            return status.phase == InstallPhase::Failed || status.phase == InstallPhase::Done;
        };
        Progress progress(*this, before);
        while (status.phase != step.phase && !over() && tools_.now() < end) {
            if (!tools_.wait(std::min<milliseconds>(1s, end - tools_.now()), tools_.stop)) break;
            status = tools_.installer.status(package.info);
            if (status.phase != step.phase && progress.due()) progress.show(text(), status.done);
        }
        const bool reached = status.phase == step.phase;
        package.failed = status.phase == InstallPhase::Failed;
        package.unfinished = step.phase == InstallPhase::Done && !reached;
        Outcome outcome = reached ? ok(text()) : failed(text() + ", and not " + word_for(phases, step.phase));
        outcome.bytes = status.done;
        outcome.speed = speed_of(before, status.done, tools_.now() - began);
        return outcome;
    }

    Outcome start(const ProbeStep& step) {
        bool good = false;
        for (const Known& each : packages_) {
            // The game runs without an add-on.
            if (each.info.titleId != step.titleId || each.info.kind == PackageKind::AddOn) continue;
            if (each.failed || each.unfinished) return skipped("its package wasn't installed");
            good = true;
        }
        if (!good && !unread_.empty()) return skipped("a package before it couldn't be read, and it may be this one's");
        return done(tools_.installer.start(step.titleId), "started " + step.titleId);
    }

    Outcome uninstall(const ProbeStep& step) {
        PackageInfo info = only_title(step.titleId);
        // The game when it was read, because with it the whole title goes. Else the last one.
        for (const Known& each : packages_) {
            if (!each.read || each.info.titleId != step.titleId) continue;
            if (info.contentId.empty() || info.kind != PackageKind::Game || each.info.kind == PackageKind::Game) info = each.info;
        }
        return done(tools_.installer.uninstall(info), std::string("uninstalled ") + word_for(kinds, info.kind) + " " + step.titleId);
    }

    Outcome running() {
        std::string titleId;
        const Running open = tools_.installer.game_open(titleId);
        if (open == Running::Unknown) return ok("the console doesn't say");
        return ok(open == Running::Yes ? titleId + " is open" : "no game is open");
    }

    static Outcome done(int32_t code, const std::string& text) { return code == 0 ? ok(text) : failed(code_text(code) + ", not " + text); }

    const ProbeTools& tools_;
    const std::shared_ptr<HttpPool> https_;
    std::string tokenServer_;
    std::string name_, asked_;  // of the step: what its lines begin with, and whether its requests have the token
    std::vector<Known> packages_;
    std::optional<PackageInfo> last_;  // of the last install step. Nothing when that one failed before its package was read
    std::set<std::string> unread_;     // addresses and paths of install steps whose package couldn't be read
    std::set<std::string> unsaved_;    // files whose save step failed
};

}  // namespace

std::optional<ProbePlan> read_steps(std::string_view text, std::string& why) {
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);  // some editors begin with it
    why = "steps.json is too large";
    if (text.size() > mostJsonBytes) return {};
    why = "steps.json isn't valid JSON";
    const Json json = parse(text);
    if (!json) return {};
    why = "steps.json has to be {\"allowed\": [...], \"steps\": [...]}";
    if (!json_object_is_type(json.get(), json_type_object)) return {};
    why = "There is a field beside \"allowed\", \"token_server\" and \"steps\"";
    json_object_object_foreach(json.get(), key, value) {
        static_cast<void>(value);
        const std::string_view name = key;
        if (name != "allowed" && name != "token_server" && name != "steps") return {};
    }

    why = "\"allowed\" is missing or isn't a list of title ids";
    json_object* const ids = member(json.get(), "allowed");
    if (!json_object_is_type(ids, json_type_array)) return {};
    std::set<std::string> allowed;
    for (size_t i = 0; i < json_object_array_length(ids); ++i) {
        const std::string id = text_of(json_object_array_get_idx(ids, i)).value_or("");
        if (!is_title_id(id)) return {};
        allowed.insert(id);
    }

    ProbePlan plan;
    why = "\"token_server\" has to be like \"https://romm.server:8080\", with nothing behind it and without a user";
    if (json_object_object_get_ex(json.get(), "token_server", nullptr)) {
        plan.tokenServer = read_origin(member(json.get(), "token_server"));
        if (plan.tokenServer.empty()) return {};
    }

    why = "\"steps\" is missing or isn't a list";
    json_object* const steps = member(json.get(), "steps");
    if (!json_object_is_type(steps, json_type_array)) return {};
    why = "There are no steps";
    if (json_object_array_length(steps) == 0) return {};
    for (size_t i = 0; i < json_object_array_length(steps); ++i) {
        ProbeStep step;
        const std::string wrong = read_step(json_object_array_get_idx(steps, i), allowed, plan.steps, step);
        why = "Step " + std::to_string(i + 1) + wrong;
        if (!wrong.empty()) return {};
        plan.steps.push_back(std::move(step));
    }
    why.clear();
    return plan;
}

bool run_steps(const ProbePlan& plan, const ProbeTools& tools) { return Run(tools).all(plan); }

ProbeLog::ProbeLog(std::string path, const std::vector<std::string>& secrets, Clock now, std::function<uint64_t()> freeMemory)
    : path_(std::move(path)), now_(std::move(now)), freeMemory_(std::move(freeMemory)) {
    for (const std::string& each : secrets) hide(each);
}

ProbeLog::~ProbeLog() {
    if (file_ >= 0) close(file_);
}

void ProbeLog::hide(std::string_view secret) {
    const auto add = [this](std::string text) {
        if (!text.empty() && std::find(secrets_.begin(), secrets_.end(), text) == secrets_.end()) secrets_.push_back(std::move(text));
    };
    // A file typed by hand ends with a line end.
    secret.remove_prefix(std::min(secret.find_first_not_of(" \t\r\n"), secret.size()));
    secret = secret.substr(0, secret.find_last_not_of(" \t\r\n") + 1);
    const bool address = secret.find("://") != secret.npos;
    if (address || secret.find_first_of("/?#@") == secret.npos) {
        // "https://romm.example.com:443", of which only the name is secret.
        const std::string origin = origin_of(address ? std::string(secret) : "http://" + std::string(secret));
        if (!origin.empty()) {
            const size_t start = origin.find("://") + 3;
            std::string host = origin.substr(start, origin.rfind(':') - start);
            if (host.front() == '[') host = host.substr(1, host.size() - 2);
            add(std::move(host));
            if (address) return;
        }
    }
    add(lower(secret));
}

std::string ProbeLog::hidden(std::string_view text) const {
    constexpr size_t shortestPart = 8;
    std::vector<bool> secret(text.size());
    // Looked at as it is, and then decoded again and again. from: where each character of it begins in the text, and the end.
    std::string layer = lower(text);
    std::vector<size_t> from(text.size() + 1);
    for (size_t i = 0; i < from.size(); ++i) from[i] = i;
    for (int depth = 0; depth < 4; ++depth) {
        for (const std::string& each : secrets_) {
            const size_t least = std::min(shortestPart, each.size());
            for (size_t at = 0; at + least <= layer.size(); ++at) {
                size_t longest = 0;
                for (size_t part = 0; part + least <= each.size(); ++part) {
                    size_t same = 0;
                    while (part + same < each.size() && at + same < layer.size() && each[part + same] == layer[at + same]) ++same;
                    longest = std::max(longest, same);
                }
                if (longest < least) continue;
                size_t end = at + longest;
                // A port belongs to the address before it.
                const auto digit = [&](size_t place) { return place < layer.size() && layer[place] >= '0' && layer[place] <= '9'; };
                if (end < layer.size() && layer[end] == ':' && digit(end + 1))
                    for (++end; digit(end);) ++end;
                std::fill(secret.begin() + static_cast<ptrdiff_t>(from[at]), secret.begin() + static_cast<ptrdiff_t>(from[end]), true);
            }
        }
        std::string next;
        std::vector<size_t> nextFrom;
        for (size_t at = 0; at < layer.size();) {
            const auto [c, length] = character_at(layer, at);
            next += lower(c);
            nextFrom.push_back(from[at]);
            at += length;
        }
        if (next.size() == layer.size()) break;
        nextFrom.push_back(text.size());
        layer = std::move(next);
        from = std::move(nextFrom);
    }

    std::string result;
    for (size_t at = 0; at < text.size(); ++at) {
        if (!secret[at]) result += text[at];
        else if (at == 0 || !secret[at - 1]) result += "[hidden]";
    }
    return result;
}

bool ProbeLog::add(const Line& line) {
    constexpr size_t mostWaiting = 64 << 10;
    char number[48];
    const long long now = now_().count();
    std::snprintf(number, sizeof number, "%5lld.%03lld | ", now / 1000, now % 1000);
    std::string text = number + hidden(clean(line.step + " | " + line.result)) + " | ";
    text += line.bytes ? std::to_string(*line.bytes) + " bytes | " : "- | ";
    std::snprintf(number, sizeof number, "%.1f MB/s | ", line.speed.value_or(0) / 1e6);
    text += line.speed ? number : "- | ";
    text += std::to_string(freeMemory_() / 1'000'000) + " MB free\n";
    if (waiting_.size() + text.size() <= mostWaiting) waiting_ += text;

    if (file_ < 0) file_ = open(path_.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (file_ < 0) return false;
    waiting_.erase(0, write_all(file_, waiting_.data(), waiting_.size()));
    return waiting_.empty() && fsync(file_) == 0;
}

// /hello. One client after the other, each for a second at most.

struct HelloServer::Impl {
    Impl(uint16_t port, std::string key, std::string version, ProbeLog::Clock now)
        : port(port), key(std::move(key)), version(std::move(version)), now(std::move(now)) {}

    uint16_t port;
    const std::string key, version;
    const ProbeLog::Clock now;
    int listener = -1;
    std::thread thread;
    std::atomic<bool> ending = false;

    static constexpr int stepMilliseconds = 100;
    static bool ready(int socket, short events) {
        pollfd wait{socket, events, 0};
        return poll(&wait, 1, stepMilliseconds) > 0;
    }

    // How long it takes says nothing about where the first wrong letter is.
    bool right_key(std::string_view given) const {
        unsigned different = given.size() != key.size() || key.empty();
        for (size_t i = 0; i < key.size(); ++i)
            different |= static_cast<unsigned char>(key[i]) ^ static_cast<unsigned char>(i < given.size() ? given[i] : 0);
        return different == 0;
    }

    std::string answer(std::string_view question) const {
        const auto [method, rest] = split(question.substr(0, question.find("\r\n")), ' ');
        const auto [target, protocol] = split(rest.value_or(""), ' ');
        const auto [path, query] = split(target, '?');
        const std::string_view given = query.value_or("");
        constexpr std::string_view name = "key=";
        std::string status = "200 OK", body;
        if (!protocol || protocol->substr(0, 7) != "HTTP/1.") status = "400 Bad Request";
        else if (method != "GET") status = "405 Method Not Allowed\r\nAllow: GET";
        else if (path != "/hello") status = "404 Not Found";
        else if (given.substr(0, name.size()) != name || !right_key(given.substr(name.size()))) status = "403 Forbidden";
        else body = version + "\n" + std::to_string(now().count() / 1000) + "\n";
        return "HTTP/1.1 " + status + "\r\nContent-Type: text/plain\r\nContent-Length: " + std::to_string(body.size()) +
               "\r\nConnection: close\r\n\r\n" + body;
    }

    void talk(int socket) const {
        // As in stream_server.cpp: sending to a client that has gone mustn't end the program.
#ifdef __FreeBSD__
        const int on = 1, flags = 0, noSignalOption = 0x0800;
        if (setsockopt(socket, SOL_SOCKET, noSignalOption, &on, sizeof on) != 0) return;
#else
        const int flags = MSG_NOSIGNAL;
#endif
        if (fcntl(socket, F_SETFL, O_NONBLOCK) != 0) return;
        const auto end = std::chrono::steady_clock::now() + 1s;
        const auto going = [&] { return !ending && std::chrono::steady_clock::now() < end; };
        const auto may_work = [] { return errno == EAGAIN || errno == EINTR; };

        std::string question;
        while (question.find("\r\n\r\n") == question.npos) {
            if (!going() || question.size() > 2048) return;
            if (!ready(socket, POLLIN)) continue;
            char piece[1024];
            const ssize_t got = recv(socket, piece, sizeof piece, 0);
            if (got == 0 || (got < 0 && !may_work())) return;
            if (got > 0) question.append(piece, static_cast<size_t>(got));
        }
        const std::string text = answer(question);
        for (size_t done = 0; done < text.size() && going();) {
            const ssize_t sent = send(socket, text.data() + done, text.size() - done, flags);
            if (sent > 0) done += static_cast<size_t>(sent);
            else if (sent < 0 && may_work()) ready(socket, POLLOUT);
            else return;
        }
    }

    void serve() {
        while (!ending) {
            if (!ready(listener, POLLIN)) continue;
            const int socket = accept(listener, nullptr, nullptr);
            if (socket < 0) {
                // For example too many open files: not again at once.
                std::this_thread::sleep_for(milliseconds(stepMilliseconds));
                continue;
            }
            try {
                talk(socket);
            } catch (...) {
                // No memory: the app asks again.
            }
            close(socket);
        }
    }
};

HelloServer::HelloServer(uint16_t port, std::string key, std::string version, ProbeLog::Clock now)
    : impl_(new Impl(port, std::move(key), std::move(version), std::move(now))) {}

HelloServer::~HelloServer() {
    impl_->ending = true;
    if (impl_->thread.joinable()) impl_->thread.join();
    if (impl_->listener >= 0) close(impl_->listener);
}

bool HelloServer::start() {
    if (impl_->listener >= 0) return true;
    File listener(socket(AF_INET, SOCK_STREAM, 0));
    if (listener.number < 0) return false;
    // Only for the connections of a server before this one: a port in use stays taken.
    const int on = 1;
    setsockopt(listener.number, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(impl_->port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof address;
    // Not blocking: a client may be gone again between poll and accept.
    if (bind(listener.number, reinterpret_cast<sockaddr*>(&address), size) != 0 || listen(listener.number, 8) != 0 ||
        getsockname(listener.number, reinterpret_cast<sockaddr*>(&address), &size) != 0 ||
        fcntl(listener.number, F_SETFL, O_NONBLOCK) != 0)
        return false;
    impl_->listener = listener.number;
    try {
        impl_->thread = std::thread([impl = impl_.get()] { impl->serve(); });
    } catch (...) {
        impl_->listener = -1;
        return false;
    }
    listener.number = -1;  // the thread's now
    impl_->port = ntohs(address.sin_port);
    return true;
}

uint16_t HelloServer::port() const { return impl_->port; }

}  // namespace rb
