// What an update server says, and whether it may be believed: both signatures, and all that must fit this app. Nothing here uses the
// network, a disk or a console, so the PSP and the PS3 share it. See docs/updates.md.
#pragma once
#include "monocypher/monocypher.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace rb::updates {

enum class Target { Psp, Ps3 };

// Where this app gets its updates, and what it is itself. Without a key there are none.
struct Feed {
    std::string base = {}, channel = {}, key = {};  // from the build (tools/update_config.sh)
    std::string current = {};                       // the version of this app
    Target target = Target::Psp;
    std::string installedPackage = {};  // only of a PS3: the version in its package

    bool on() const { return !key.empty(); }
    const char* platform() const { return target == Target::Psp ? "psp" : "ps3"; }
    std::string endpoint() const { return base + "/" + channel + "/" + platform() + ".json"; }
    std::string filename(const std::string& version) const {
        return "RomMBridge-" + version + (target == Target::Psp ? "-psp.pbp" : "-ps3.pkg");
    }
};

struct Offer {
    std::string version, notes, url, signature;
    uint64_t size = 0;
    std::string packageVersion = {};  // only for a PS3
    bool operator==(const Offer&) const = default;
};

// The largest feed, notes and file that are taken.
inline constexpr size_t maxFeedBytes = 65536, maxNotesBytes = 8192;
constexpr uint64_t max_package(Target target) { return target == Target::Psp ? 16ull << 20 : 128ull << 20; }

enum class Check { Invalid, Current, Available };
// `offer` is filled only for Available.
Check review(const Feed& feed, const std::string& envelope, Offer& offer);

using Digest = std::array<uint8_t, 64>;
// Counts and hashes a file while it goes by, so that nobody has to hold it.
class Package {
public:
    Package();
    void add(const void* data, size_t bytes);
    uint64_t size() const { return size_; }
    Digest digest() const;  // of what was added so far
    // Whether it is, to the last byte, the file that was signed for this offer.
    bool is(const Feed& feed, const Offer& offer) const;

private:
    crypto_blake2b_ctx hash_;
    uint64_t size_ = 0;
};

}  // namespace rb::updates
