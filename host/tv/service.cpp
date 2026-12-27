// Unprivileged host service. Its launcher selects the profile and private
// working directory. A client cannot name another profile, path or URL.
#include "channel.hpp"
#include "lists_db.hpp"
#include "transfers.hpp"
#ifdef RB_TV_TEST_SOURCE
#include "tv_fixture_source.hpp"
#endif
#include "shared/ui/ps/address_store.hpp"
#include <charconv>
#include <csignal>
#include <poll.h>
#include <sys/file.h>
#include <string>

using namespace rb::host;
namespace {
volatile std::sig_atomic_t done;
void stop(int) { done = 1; }

std::string handle(rb::tv::AddressStore& store, std::string_view input) {
    if (input == "RB1 GET") {
        if (!store.readable()) return "RB1 ERROR";
        return std::string("RB1 HOST ") + store.saved().host;
    }
    if (input == "RB1 TEST") return store.test() ? "RB1 OK" : "RB1 ERROR";
    rb::preview::ServerAddress address{};
    if (input.starts_with("RB1 PUT ")) {
        input.remove_prefix(8);
        if (!address.valid(input)) return "RB1 INVALID";
        std::memcpy(address.host, input.data(), input.size());
    } else if (input != "RB1 FORGET") return "RB1 INVALID";
    return store.remember(address) ? "RB1 OK" : "RB1 ERROR";
}
}

int main(int argc, char** argv) {
    if (argc != 2 || !privateDirectory()) return 2;
    int profile = 0;
    const char* end = argv[1] + std::strlen(argv[1]);
    auto parsed = std::from_chars(argv[1], end, profile);
    if (parsed.ec != std::errc{} || parsed.ptr != end || profile <= 0) return 2;
    umask(0077);
    // Hold the session lock through socket cleanup, including on startup failure.
    Socket directory(open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (directory.fd < 0 || flock(directory.fd, LOCK_EX | LOCK_NB)) return 3;
    struct stat old{};
    if (!lstat(endpoint, &old)) {
        if (!S_ISSOCK(old.st_mode) || old.st_uid != geteuid() || unlink(endpoint)) return 3;
    } else if (errno != ENOENT) return 3;
    Socket listener(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    auto addr = address();
    if (listener.fd < 0 || bind(listener.fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr)) return 3;
    struct Cleanup { ~Cleanup() { unlink(endpoint); } } cleanup;
    if (listen(listener.fd, 4)) return 3;
    std::signal(SIGTERM, stop);
    std::signal(SIGINT, stop);
    const auto prefix = std::to_string(profile) + " ";
    rb::tv::AddressStore store(".", profile);
    ListDatabase db;
    const bool available = db.open(profile);
    Transfers transfers;
    Transfers::Resolve resolve;
#ifdef RB_TV_TEST_SOURCE
    resolve = fixture_source;
#endif
    std::puts("ready");
    std::fflush(stdout);
    while (!done) {
        pollfd p{listener.fd, POLLIN, 0};
        const int result = poll(&p, 1, 100);
        if (result < 0 && errno != EINTR) return 4;
        if (result <= 0) continue;
        Socket client(accept(listener.fd, nullptr, nullptr));
        if (!client.ready()) continue;
        char buffer[limit];
        auto packet = client.get(buffer);
        if (!packet.starts_with(prefix)) {
            client.put("RB1 INVALID");
            continue;
        }
        packet.remove_prefix(prefix.size());
        if (packet.starts_with("RB3 ")) {
            packet.remove_prefix(4);
            const std::string host = store.saved().host;
            if (!resolve || !available || !store.readable() || host.empty() ||
                !packet.starts_with(host + " ")) {
                client.put("RB3 ERROR");
                continue;
            }
            packet.remove_prefix(host.size() + 1);
            if (packet == "STATUS" && !transfers.busy() && transfers.control(host, packet) == "RB3 ERROR")
                client.put("RB3 IDLE 0 0 0 0");
            else if (packet.starts_with("PREPARE ")) {
                const auto snapshot = db.request(host.c_str(), "RB2 GET " + host);
                rb::tv::LocalLists batch;
                const bool ok = snapshot.starts_with("RB2 LISTS ") &&
                    decode(std::string_view(snapshot).substr(10), batch) &&
                    packet == "PREPARE " + std::to_string(batch.revision) &&
                    transfers.prepare(host, batch, resolve);
                client.put(ok ? "RB3 OK" : "RB3 ERROR");
            } else client.put(transfers.control(host, packet));
        } else if (transfers.busy() && (packet.starts_with("RB2 SET ") ||
                   packet.starts_with("RB1 PUT ") || packet == "RB1 FORGET")) {
            client.put("RB3 BUSY");
        } else if (packet.starts_with("RB2 ")) {
            if (!available || !store.readable() || !*store.saved().host) client.put("RB2 ERROR");
            else client.put(db.request(store.saved().host, packet));
        } else client.put(handle(store, packet));
    }
}
