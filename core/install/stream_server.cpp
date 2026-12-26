// One thread accepts and watches the connections, and each connection has a thread of its own. Only plain BSD sockets: this is
// also for the PS4 and PS5, whose system comes from FreeBSD.
#include "rb/stream_server.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <list>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

#include "../source/text.hpp"

namespace rb {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr size_t mostConnections = 8, mostHeadBytes = 8192;
constexpr int mostFetches = 4;
constexpr int stepMilliseconds = 100;  // the longest time in which nobody looks at stop
constexpr auto longestDelay = 60s;
// How long a connection has at least without a request before it can be ended for a new client. The installer asks for its next
// range at once, so one that has been without for this long isn't in the middle of that.
constexpr auto idleTime = 500ms;
// How long nothing may be sent to a client that has ended its side, see look_at.
constexpr auto quietTime = 400ms;
// What the system may hold of a connection's bytes. Nothing else is buffered: a fetch waits until its bytes are sent.
constexpr int sendBuffer = 256 << 10;

// Without these, sending to a client that has gone would end the program with SIGPIPE. No flags for send and recv on consoles:
// OpenOrbis has Linux's values for them, and the PS4 takes its MSG_DONTWAIT for "wait for all".
#ifdef __FreeBSD__
constexpr int sendFlags = 0;
constexpr int noSignalOption = 0x0800;  // SO_NOSIGPIPE, which OpenOrbis doesn't have
#else
constexpr int sendFlags = MSG_NOSIGNAL;
#endif

bool prepare(int socket) {
    const int on = 1;
#ifdef __FreeBSD__
    if (setsockopt(socket, SOL_SOCKET, noSignalOption, &on, sizeof on) != 0) return false;
#endif
    // Otherwise the last bytes of an answer wait until the client has confirmed those before.
    setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
    setsockopt(socket, SOL_SOCKET, SO_SNDBUF, &sendBuffer, sizeof sendBuffer);
    return fcntl(socket, F_SETFL, O_NONBLOCK) == 0;
}

bool ready(int socket, short events, int milliseconds) {
    pollfd wait{socket, events, 0};
    return poll(&wait, 1, milliseconds) > 0;
}

bool really_wait(std::chrono::milliseconds time, const std::atomic<bool>& stop) {
    const auto end = Clock::now() + time;
    while (!stop) {
        const auto left = end - Clock::now();
        if (left <= 0ms) return true;
        std::this_thread::sleep_for(std::min<Clock::duration>(left, 50ms));
    }
    return false;
}

bool valid_name(std::string_view name) {
    return !name.empty() && std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= '0' && c <= '9') || (lower(c) >= 'a' && lower(c) <= 'z') || c == '-';
    });
}

// Another try can't help.
bool final(FetchEnd end) {
    return end == FetchEnd::Unauthorized || end == FetchEnd::Missing || end == FetchEnd::Changed || end == FetchEnd::Redirected ||
           end == FetchEnd::BadCertificate;
}

std::string_view trimmed(std::string_view text) {
    text.remove_prefix(std::min(text.find_first_not_of(" \t"), text.size()));
    return text.substr(0, text.find_last_not_of(" \t") + 1);
}

struct Question {
    std::string_view method, path;
    std::optional<std::string> range;
    bool close = false, body = false;
};
// text: the lines of the head, without the empty one. Nothing when it isn't HTTP/1.
std::optional<Question> parse_question(std::string_view text) {
    Question question;
    std::string_view line = text.substr(0, text.find("\r\n"));
    const auto [method, rest] = split(line, ' ');
    const auto [target, version] = split(rest.value_or(""), ' ');
    if (method.empty() || !target.starts_with('/') || (version != "HTTP/1.1" && version != "HTTP/1.0")) return {};
    question.method = method;
    question.path = split(target, '?').first;
    question.close = version == "HTTP/1.0";
    while (line.size() < text.size()) {
        text.remove_prefix(line.size() + 2);
        line = text.substr(0, text.find("\r\n"));
        const auto [name, content] = split(line, ':');
        if (!content) return {};
        const std::string key = lower(name);
        const std::string_view value = trimmed(*content);
        // Two lines are the same as one with a comma.
        if (key == "range") question.range = question.range ? *question.range + "," + std::string(value) : std::string(value);
        if (key == "connection" && lower(value).find("close") != std::string::npos) question.close = true;
        if ((key == "content-length" && value != "0") || key == "transfer-encoding") question.body = true;
    }
    return question;
}

// [first, second) of a file. Nothing for a range that isn't in it, and for what isn't one range: the whole file in its place could
// be taken for the bytes that were asked for.
std::optional<std::pair<uint64_t, uint64_t>> parse_range(std::string_view text, uint64_t size) {
    const auto [unit, span] = split(text, '=');
    const auto [first, last] = split(span.value_or(""), '-');
    if (lower(unit) != "bytes" || !last) return {};
    const auto from = number<uint64_t>(first), end = number<uint64_t>(*last);
    if (first.empty()) {  // the last bytes
        if (!end || *end == 0 || size == 0) return {};
        return std::pair(size - std::min(*end, size), size);
    }
    if (!from || *from >= size || (!last->empty() && (!end || *end < *from))) return {};
    return std::pair(*from, end && *end < size ? *end + 1 : size);
}

struct Offer {
    const StreamSource source;
    StreamState state{};  // guarded by the mutex; waiting is kept with the connections
};

struct Connection {
    explicit Connection(int socket) : socket(socket) { unread.reserve(mostHeadBytes); }
    const int socket;
    std::thread thread;
    std::atomic<bool> stop = false;  // the client has gone, or nothing more is for it. Never unset
    std::atomic<bool> over = false;  // the thread's last act
    std::atomic<uint32_t> signs = 0;  // changes when bytes are sent, and while some can't be because the client reads slowly
    // Guarded by the mutex.
    std::shared_ptr<Offer> offer;
    bool answering = false;  // a whole request has come and isn't answered yet
    bool sending = false;  // a package, so the connection's thread doesn't see when the client goes
    bool waiting = false;
    Clock::time_point idleSince = Clock::now();  // when it isn't answering
    // What the client has sent and wasn't used yet, at most mostHeadBytes. While sending is set only the watching thread uses it,
    // with the mutex held, and otherwise only the connection's thread.
    std::string unread;
    // Only for the watching thread.
    std::optional<Clock::time_point> quietSince;
    uint32_t signsSeen = 0;
};

// How many bytes were sent: fewer when the client has gone or stop was set. Then stop is set.
size_t push(Connection& connection, const char* data, size_t size) {
    size_t done = 0;
    while (done < size && !connection.stop) {
        const ssize_t sent = send(connection.socket, data + done, size - done, sendFlags);
        if (sent > 0) {
            done += static_cast<size_t>(sent);
        } else if (sent < 0 && errno == EAGAIN) {
            ready(connection.socket, POLLOUT, stepMilliseconds);
        } else if (sent == 0 || errno != EINTR) {
            connection.stop = true;
        }
        ++connection.signs;
    }
    return done;
}
bool push(Connection& connection, const std::string& text) { return push(connection, text.data(), text.size()) == text.size(); }

// Sets stop when the client of a connection that sends has gone. With the mutex held.
// What the client sends meanwhile is read, because the end of its data only shows behind it. That is the next request, or a part;
// more than fits isn't an installer.
// A client that closed its socket looks the same as one that only won't ask anything more: both end their side, and only the next
// bytes sent tell which it is. So as long as bytes are sent such a client gets them, and an error tells when it has gone. When
// there is nothing to send because RomM is silent, it counts as gone. The installer uses its connections again and again, so it
// doesn't end its side before it is done.
void look_at(Connection& connection) {
    char piece[2048];
    ssize_t got;
    while ((got = recv(connection.socket, piece, sizeof piece, 0)) > 0) {
        if (static_cast<size_t>(got) > mostHeadBytes - connection.unread.size()) {
            connection.stop = true;
            return;
        }
        connection.unread.append(piece, static_cast<size_t>(got));  // needs no memory: it is reserved
    }
    if (got < 0) {
        if (errno != EAGAIN && errno != EINTR) connection.stop = true;
        return;
    }
    const uint32_t signs = connection.signs;
    const auto now = Clock::now();
    if (!connection.quietSince || signs != connection.signsSeen) connection.quietSince = now;
    connection.signsSeen = signs;
    if (now - *connection.quietSince >= quietTime) connection.stop = true;
}

}  // namespace

struct StreamServer::Impl {
    Impl(uint16_t port, Wait wait) : port(port), wait(wait ? std::move(wait) : really_wait) {}

    uint16_t port;
    const Wait wait;
    int listener = -1;
    std::thread watcher;
    std::atomic<bool> ending = false;

    mutable std::mutex mutex;
    std::map<std::string, std::shared_ptr<Offer>, std::less<>> offers;
    std::list<Connection> connections;  // only the watcher adds and removes
    int fetches = 0;
    std::condition_variable turn;

    // With the mutex held.
    void stop_connections_of(const std::shared_ptr<Offer>& offer) {
        for (Connection& each : connections)
            if (each.offer == offer) each.stop = true;
    }

    bool take_turn(const std::atomic<bool>& stop) {
        std::unique_lock lock(mutex);
        while (!stop && fetches == mostFetches) turn.wait_for(lock, std::chrono::milliseconds(stepMilliseconds));
        if (stop) return false;
        ++fetches;
        return true;
    }
    void end_turn() {
        {
            const std::lock_guard guard(mutex);
            --fetches;
        }
        turn.notify_all();  // one alone could be a connection that has just been stopped
    }

    // Sends bytes [position, to), however long RomM is away. False when the connection has to end.
    bool send_bytes(Connection& connection, Offer& offer, uint64_t position, const uint64_t to) {
        const Sink sink = [&](const char* data, size_t size) {
            if (connection.stop) return false;
            const size_t wanted = static_cast<size_t>(std::min<uint64_t>(size, to - position));
            const size_t sent = push(connection, data, wanted);
            position += sent;
            const std::lock_guard guard(mutex);
            if (sent > 0) connection.waiting = false;
            offer.state.sent += sent;
            offer.state.furthest = std::max(offer.state.furthest, position);
            return sent == size;
        };
        for (std::chrono::seconds delay = 1s; position < to; delay = std::min<std::chrono::seconds>(delay * 2, longestDelay)) {
            const uint64_t before = position;
            if (!take_turn(connection.stop)) return false;
            FetchEnd end = FetchEnd::Offline;
            try {
                end = offer.source.fetch(position, to, sink, connection.stop);
            } catch (...) {
                // For example no memory: tried again, too.
            }
            end_turn();
            if (final(end)) {
                const std::lock_guard guard(mutex);
                if (!offer.state.ended) offer.state.ended = end;
                stop_connections_of(connection.offer);
                return false;
            }
            // Any other end with bytes missing, also Complete, is as good as Offline.
            if (position == to) break;
            if (connection.stop) return false;
            if (position > before) delay = 1s;
            {
                const std::lock_guard guard(mutex);
                connection.waiting = true;
            }
            if (!wait(delay, connection.stop)) return false;
        }
        return true;
    }

    // For what isn't understood: where the next request begins isn't known, so the connection ends. False, always.
    bool refuse(Connection& connection, const char* status) {
        push(connection, std::string("HTTP/1.1 ") + status + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        // Closed with bytes unread, the client would get an error in place of the answer.
        shutdown(connection.socket, SHUT_WR);
        char rest[4096];
        for (const auto end = Clock::now() + 1s; !connection.stop && Clock::now() < end;) {
            if (!ready(connection.socket, POLLIN, stepMilliseconds)) continue;
            const ssize_t got = recv(connection.socket, rest, sizeof rest, 0);
            if (got == 0 || (got < 0 && errno != EAGAIN && errno != EINTR)) break;
        }
        return false;
    }

    // From here on the connection isn't ended for a new client. False when it was already.
    bool start_answer(Connection& connection) {
        const std::lock_guard guard(mutex);
        connection.answering = !connection.stop;
        return connection.answering;
    }

    // Reads one request and answers it. False when the connection has to end.
    bool answer(Connection& connection) {
        std::string& buffer = connection.unread;
        size_t end;
        while ((end = buffer.find("\r\n\r\n")) == buffer.npos) {
            if (buffer.size() == mostHeadBytes) return start_answer(connection) && refuse(connection, "400 Bad Request");
            if (connection.stop) return false;
            if (!ready(connection.socket, POLLIN, stepMilliseconds)) continue;
            char piece[2048];
            const ssize_t got = recv(connection.socket, piece, std::min(sizeof piece, mostHeadBytes - buffer.size()), 0);
            if (got == 0 || (got < 0 && errno != EAGAIN && errno != EINTR)) return false;
            if (got > 0) buffer.append(piece, static_cast<size_t>(got));
        }
        if (!start_answer(connection)) return false;
        const std::string text = buffer.substr(0, end);
        buffer.erase(0, end + 4);

        const std::optional<Question> question = parse_question(text);
        const bool get = question && question->method == "GET";
        if (question && !get && question->method != "HEAD") return refuse(connection, "405 Method Not Allowed\r\nAllow: GET, HEAD");
        if (!question || question->body) return refuse(connection, "400 Bad Request");

        const std::shared_ptr<Offer> offer = begin(connection, question->path);
        const std::string last = std::string("Connection: ") + (question->close ? "close" : "keep-alive") + "\r\n\r\n";
        if (!offer) {
            const bool good = push(connection, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n" + last);
            finish(connection);
            return good && !question->close;
        }

        const uint64_t size = offer->source.size;
        const std::string total = "/" + std::to_string(size) + "\r\n";
        std::pair<uint64_t, uint64_t> range{0, size};
        std::string head = "HTTP/1.1 200 OK\r\n";
        if (question->range) {
            const auto asked = parse_range(*question->range, size);
            if (asked) {
                range = *asked;
                head = "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " + std::to_string(range.first) + "-" +
                       std::to_string(range.second - 1) + total;
            } else {
                range = {0, 0};
                head = "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes *" + total;
            }
        }
        head += "Content-Type: application/octet-stream\r\nAccept-Ranges: bytes\r\nContent-Length: " +
                std::to_string(range.second - range.first) + "\r\n" + last;
        const bool good = push(connection, head) && (!get || send_bytes(connection, *offer, range.first, range.second));
        finish(connection);
        return good && !question->close;
    }

    // The offer for a path, which the connection then belongs to until finish. Nothing: not found.
    std::shared_ptr<Offer> begin(Connection& connection, std::string_view path) {
        constexpr std::string_view ending = ".pkg";
        if (!path.ends_with(ending)) return nullptr;
        path = path.substr(1, path.size() - 1 - ending.size());
        const std::lock_guard guard(mutex);
        const auto at = offers.find(path);
        if (at == offers.end() || at->second->state.ended) return nullptr;
        connection.offer = at->second;
        connection.sending = true;
        return at->second;
    }
    void finish(Connection& connection) {
        std::shared_ptr<Offer> last;  // let go after the lock
        const std::lock_guard guard(mutex);
        connection.answering = connection.sending = connection.waiting = false;
        // One that has been ended keeps its time: see end_longest_idle.
        if (!connection.stop) connection.idleSince = Clock::now();
        last.swap(connection.offer);
    }

    void talk(Connection& connection) {
        try {
            while (!connection.stop && answer(connection)) {}
        } catch (...) {
            // No memory: the installer asks again.
        }
        finish(connection);
        // The client sees the end now. The watcher closes the socket, so that it never looks at one that is another's by now.
        shutdown(connection.socket, SHUT_RDWR);
        connection.over = true;
    }

    void accept_one() {
        const int socket = accept(listener, nullptr, nullptr);
        if (socket < 0) {
            // For example too many open files: not again at once.
            std::this_thread::sleep_for(std::chrono::milliseconds(stepMilliseconds));
            return;
        }
        if (!prepare(socket)) {
            close(socket);
            return;
        }
        const std::lock_guard guard(mutex);
        try {
            Connection& connection = connections.emplace_back(socket);
            try {
                connection.thread = std::thread([this, &connection] { talk(connection); });
            } catch (...) {
                connections.pop_back();
                throw;
            }
        } catch (...) {
            close(socket);  // no memory for it, or no thread
        }
    }

    // Without this, clients that ask nothing could keep the installer out. The one that has been idle longest stays that until it
    // is removed, so only one goes at a time.
    void end_longest_idle() {
        const std::lock_guard guard(mutex);
        Connection* longest = nullptr;
        for (Connection& each : connections)
            if (!each.answering && (!longest || each.idleSince < longest->idleSince)) longest = &each;
        if (longest && Clock::now() - longest->idleSince >= idleTime) longest->stop = true;
    }

    // Waits for the connection's thread.
    std::list<Connection>::iterator remove(std::list<Connection>::iterator at) {
        at->thread.join();
        close(at->socket);
        const std::lock_guard guard(mutex);
        return connections.erase(at);
    }

    void watch() {
        while (!ending) {
            // With all places taken, a new client waits in the system's queue. poll leaves a socket of -1 out.
            const bool full = connections.size() == mostConnections;
            if (ready(full ? -1 : listener, POLLIN, stepMilliseconds))
                accept_one();
            else if (full && ready(listener, POLLIN, 0))
                end_longest_idle();
            for (auto at = connections.begin(); at != connections.end();) {
                {
                    const std::lock_guard guard(mutex);
                    if (at->sending && !at->stop) look_at(*at);
                }
                at = at->over ? remove(at) : std::next(at);
            }
        }
        for (Connection& each : connections) each.stop = true;
        turn.notify_all();
        for (auto at = connections.begin(); at != connections.end();) at = remove(at);
    }
};

StreamServer::StreamServer(uint16_t port, Wait wait) : impl_(new Impl(port, std::move(wait))) {}

StreamServer::~StreamServer() {
    impl_->ending = true;
    if (impl_->watcher.joinable()) impl_->watcher.join();
    if (impl_->listener >= 0) close(impl_->listener);
    // Let go while everything else is still there: a source may hold something that uses the server.
    decltype(impl_->offers) offers;
    const std::lock_guard guard(impl_->mutex);
    offers.swap(impl_->offers);
}

bool StreamServer::start() {
    if (impl_->listener >= 0) return true;
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) return false;
    // Only for the connections of a server before this one, which the system remembers for a while: a port in use stays taken.
    const int on = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(impl_->port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof address;
    // Not blocking: a client may be gone again between poll and accept.
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), size) != 0 || listen(listener, 16) != 0 ||
        getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) != 0 || fcntl(listener, F_SETFL, O_NONBLOCK) != 0) {
        close(listener);
        return false;
    }
    impl_->listener = listener;
    try {
        impl_->watcher = std::thread([impl = impl_.get()] { impl->watch(); });
    } catch (...) {
        impl_->listener = -1;
        close(listener);
        return false;
    }
    impl_->port = ntohs(address.sin_port);
    return true;
}

uint16_t StreamServer::port() const { return impl_->port; }

void StreamServer::offer(std::string name, StreamSource source) {
    if (!valid_name(name)) return;
    // After the swap the old one, which is let go after the lock: it may hold something that uses the server.
    auto offer = std::make_shared<Offer>(Offer{std::move(source)});
    const std::lock_guard guard(impl_->mutex);
    std::shared_ptr<Offer>& place = impl_->offers[std::move(name)];
    if (place) impl_->stop_connections_of(place);
    place.swap(offer);
}

void StreamServer::withdraw(std::string_view name) {
    std::shared_ptr<Offer> old;  // let go after the lock, as in offer
    const std::lock_guard guard(impl_->mutex);
    const auto at = impl_->offers.find(name);
    if (at == impl_->offers.end()) return;
    impl_->stop_connections_of(at->second);
    old.swap(at->second);
    impl_->offers.erase(at);
}

std::optional<StreamState> StreamServer::state(std::string_view name) const {
    const std::lock_guard guard(impl_->mutex);
    const auto at = impl_->offers.find(name);
    if (at == impl_->offers.end()) return {};
    StreamState state = at->second->state;
    for (const Connection& each : impl_->connections) state.waiting |= each.waiting && each.offer == at->second;
    return state;
}

}  // namespace rb
