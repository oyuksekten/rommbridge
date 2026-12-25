// A server and a console in memory for the queue's tests. Nothing here sleeps: the clock moves when the queue waits.
#pragma once
#include "check.hpp"
#include "memory_files.hpp"
#include "rb/queue.hpp"
#include "rb/sha1.hpp"
#include "rb/url.hpp"

#include <algorithm>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using rb::FetchEnd;
using rb::Item;
using rb::Line;
using rb::State;

inline const std::string data(rb::data_folder());
inline const std::string queueFile = data + "/queue.tsv", leaseFile = data + "/queue.lease";
inline const std::string server = "http://romm.example:80", token = "made-up-token";
inline const std::string roms = "/dev_hdd0/ROMS/snes/";

inline std::string bytes(size_t size, int seed) {
    std::string text(size, '\0');
    for (size_t i = 0; i < size; ++i) text[i] = static_cast<char>((i * 7 + static_cast<size_t>(seed) * 31 + i / 251) % 251);
    return text;
}

// The text of queue.tsv after a change by a test, with the check numbers that make each record valid again.
inline std::string with_checks(const std::string& text) {
    std::string result;
    for (size_t at = 0; at < text.size();) {
        const auto line_end = [&](size_t from) { return std::min(text.find('\n', from), text.size() - 1) + 1; };
        size_t end = line_end(at);
        if (!text.substr(at).starts_with("item\t")) {
            result += text.substr(at, end - at);
            at = end;
            continue;
        }
        const std::string line = text.substr(at, end - at), item = line.substr(0, line.rfind('\t'));
        const size_t files = end;
        while (text.substr(end, 5) == "file\t") end = line_end(end);
        uint64_t check = 14695981039346656037ull;
        for (const char c : item + text.substr(files, end - files)) check = (check ^ static_cast<uint8_t>(c)) * 1099511628211;
        result += item + "\t" + std::to_string(check) + "\n" + text.substr(files, end - files);
        at = end;
    }
    return result;
}

class FakeHttp final : public rb::Http {
public:
    struct Served {
        std::string content;
        std::string validator = "\"v1\"";
    };
    std::map<std::string, Served> served;  // by address
    std::map<std::string, FetchEnd> refuses;  // these addresses always end this way
    std::deque<FetchEnd> next;  // how the next fetches end, before the server works again
    size_t chunk = 40;
    uint64_t dropAfter = 0;  // when not 0, each connection drops after this many bytes
    std::function<void()> onFetch;
    std::function<void(size_t sent)> onChunk;  // before each chunk, before keepGoing is asked
    std::function<void(size_t sent)> beforeSink;  // before each chunk, after it
    std::function<void()> onRefusal;  // after the sink said no. It may throw, and then fetch does

    std::vector<rb::Fetch> fetches;  // without their pointers and functions
    std::function<rb::Net(const rb::Request&, rb::Reply&)> onSend;  // answers send. Without it nothing answers

    // What the real one does all the time while nothing arrives. Only during a fetch.
    void idle() {
        if (asked_ && asked_->keepGoing) (void)asked_->keepGoing();
    }

    rb::Net send(const rb::Request& request, rb::Reply& reply) override {
        return onSend ? onSend(request, reply) : rb::Net::Offline;
    }

    FetchEnd fetch(const rb::Fetch& request, const rb::Sink& sink) override {
        rb::Fetch noted;
        noted.url = request.url;
        noted.bearer = request.bearer;
        noted.offset = request.offset;
        noted.expectedSize = request.expectedSize;
        fetches.push_back(noted);
        if (request.offset == request.expectedSize) return FetchEnd::Complete;
        const Asking asking(asked_, request);
        if (onFetch) onFetch();
        if (stopped(request)) return FetchEnd::Stopped;
        if (!next.empty()) {
            const FetchEnd end = next.front();
            next.pop_front();
            return end;
        }
        if (const auto refusal = refuses.find(request.url); refusal != refuses.end()) return refusal->second;
        const auto found = served.find(request.url);
        if (found == served.end()) return FetchEnd::Missing;
        const Served file = found->second;
        if (file.content.size() != request.expectedSize) return FetchEnd::Changed;
        if (request.offset > 0 && request.validator && !request.validator->empty() && *request.validator != file.validator)
            return FetchEnd::Changed;
        if (request.offset == 0 && request.validator) *request.validator = file.validator;
        for (size_t at = request.offset; at < file.content.size(); at += chunk) {
            const size_t sent = at - request.offset;
            if (dropAfter > 0 && sent >= dropAfter) return FetchEnd::Offline;
            if (onChunk) onChunk(sent);
            if (stopped(request)) return FetchEnd::Stopped;
            const std::string_view part = std::string_view(file.content).substr(at, chunk);
            if (beforeSink) beforeSink(sent);
            bool more = false;
            try {
                more = sink(part.data(), part.size());
            } catch (const std::exception&) {
                return FetchEnd::SinkFailed;  // as the real one: nothing may throw through curl
            }
            if (!more) {
                if (onRefusal) onRefusal();
                return FetchEnd::SinkFailed;
            }
            // The real one asks again before it waits for more.
            if (at + chunk < file.content.size() && stopped(request)) return FetchEnd::Stopped;
        }
        return FetchEnd::Complete;
    }

private:
    struct Asking {
        const rb::Fetch*& asked;
        Asking(const rb::Fetch*& a, const rb::Fetch& request) : asked(a) { asked = &request; }
        ~Asking() { asked = nullptr; }
    };
    const rb::Fetch* asked_ = nullptr;

    static bool stopped(const rb::Fetch& request) {
        return (request.stop && *request.stop) || (request.keepGoing && !request.keepGoing());
    }
};

struct Made {
    std::string name, content;
};
inline std::string address(int rom, int file, const std::string& name) {
    return rb::file_address(server, rom, file, name);
}
inline std::string address(const Item& item, size_t file = 0) {
    const auto& wanted = item.place.files[file].first;
    return address(item.rom.id, wanted.id, wanted.name);
}
// A game on the server with the files given, and the item that downloads it.
inline Item game(FakeHttp& http, int id, const std::vector<Made>& files, const std::string& folder = roms) {
    Item item;
    item.id = std::to_string(id);
    item.rom.id = id;
    item.rom.name = "Game " + item.id;
    item.rom.platformSlug = "snes";
    for (const Made& made : files) {
        rb::RomFile file{};
        file.id = id * 10 + static_cast<int>(item.place.files.size());
        file.name = made.name;
        file.size = made.content.size();
        rb::Sha1 sha1;
        sha1.add(made.content.data(), made.content.size());
        for (const uint8_t byte : sha1.done()) {
            file.sha1 += "0123456789abcdef"[byte >> 4];
            file.sha1 += "0123456789abcdef"[byte & 15];
        }
        item.rom.files.push_back(file);
        item.place.files.push_back({file, {folder.substr(0, folder.size() - 1), made.name, rb::Check::RomHash}});
        http.served[address(id, file.id, made.name)] = {made.content};
    }
    item.place.whenReady = "Open it from your emulator";
    return item;
}
inline Item game(FakeHttp& http, int id, size_t size = 1000) {
    return game(http, id, {{"game" + std::to_string(id) + ".sfc", bytes(size, id)}});
}

// A PS3 game with a licence and a package. Everything about it is made up.
inline const std::string licencePath = "/dev_hdd0/exdata/UP0001-ABCD12345_00-ABCDEFGHIJKLMNOP.rap";
inline const std::string licenceKey = "SIXTEEN-BYTE-KEY", foreignKey = "SOMEBODYS-OLDKEY";
inline Item store_game(FakeHttp& http, int id = 1, size_t size = 300) {
    const std::string package = "game" + std::to_string(id) + ".pkg";
    Item item = game(http, id, {{licencePath.substr(licencePath.rfind('/') + 1), licenceKey}, {package, bytes(size, id)}},
                     "/dev_hdd0/packages/");
    item.rom.platformSlug = "ps3";
    item.place.files[0].second.folder = rb::licenceFolder;
    item.place.files[1].second.check = rb::Check::Package;
    return item;
}
inline Item only_licence(Item item) {
    item.id = rb::item_id(item.rom.id, true);
    item.place.files.resize(1);
    return item;
}

struct Console {
    rb::Files& files;
    FakeHttp& http;
    uint64_t& clock;
    int clockAsked = 0;
    rb::Account account;
    std::atomic<bool> stop = false;
    std::vector<int> waits;  // the seconds waited before each fetch, without the zeros
    std::function<void()> onWait;
    int waited = 0;
    size_t seen = 0;
    rb::Lease lease;
    rb::Queue queue;

    Console(rb::Files& theFiles, FakeHttp& theHttp, uint64_t& theClock, uint64_t saveEvery = 100,
            const std::string& owner = "app", rb::Unpacking unpacking = {})
        : files(theFiles), http(theHttp), clock(theClock), account(signed_in()),
          lease(files, owner, [this] {
              ++clockAsked;
              return clock;
          }),
          queue(files, http, lease, [this] { return account; }, [this](int seconds) { wait(seconds); }, saveEvery,
                std::move(unpacking)) {}

    static rb::Account signed_in() {
        rb::Account account;
        account.origin = server;
        account.token = token;
        return account;
    }
    void wait(int seconds) {
        CHECK(seconds == 1);
        clock += static_cast<uint64_t>(seconds);
        if (waits.empty() || seen != http.fetches.size()) waits.push_back(0);
        seen = http.fetches.size();
        waits.back() += seconds;
        ++waited;
        if (waited > 100000) stop = true;  // a test that would never end
        if (onWait) onWait();
    }
    void run() { queue.run(stop); }

    Item item(const std::string& id) const {
        for (Item& item : queue.items())
            if (item.id == id) return item;
        return {};
    }
    State state(const std::string& id) const { return item(id).state; }
    std::string reason(const std::string& id) const { return item(id).reason; }
    bool all_ready() const {
        for (const Item& item : queue.items())
            if (item.state != State::Ready || item.done != item.total) return false;
        return !queue.items().empty();
    }
};

// One console from an empty disk.
struct World {
    MemoryFiles files;
    FakeHttp http;
    uint64_t clock = 1000;
    std::unique_ptr<Console> console;

    explicit World(uint64_t saveEvery = 100) {
#ifdef RB_PSP
        put(data + "/install-id.txt", std::string(32, 'a'));  // the app has made it before the queue is there
#endif
        start(saveEvery);
    }
    Console& start(uint64_t saveEvery = 100) {
        console.reset();
        console = std::make_unique<Console>(files, http, clock, saveEvery);
        return *console;
    }
    Console* operator->() { return console.get(); }

    std::string content(const std::string& path) const {
        const auto file = files.files.find(path);
        return file == files.files.end() ? "nothing there" : file->second.data;
    }
    bool has(const std::string& path) const { return files.files.contains(path); }
    void put(const std::string& path, const std::string& content) { files.files[path] = {content, content.size(), true}; }
    // Whether every file of the game has exactly its bytes, and its .part and .old are gone.
    bool complete(const Item& item) const {
        for (size_t i = 0; i < item.place.files.size(); ++i) {
            const auto& [file, place] = item.place.files[i];
            const std::string path = place.folder + "/" + place.name;
            if (content(path) != http.served.at(address(item, i)).content || has(path + ".part") || has(path + ".old"))
                return false;
        }
        return true;
    }
};
