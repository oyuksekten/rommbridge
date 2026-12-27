// Both signatures are minisign's, of its kind that signs the BLAKE2b hash. Monocypher checks them.
#include "feed.hpp"

#include "../../core/source/json.hpp"
#include "monocypher/monocypher-ed25519.h"

#include <algorithm>
#include <climits>
#include <cstddef>
#include <optional>
#include <vector>

namespace rb::updates {
namespace {

const uint8_t* bytes_of(std::string_view text) { return reinterpret_cast<const uint8_t*>(text.data()); }

// Empty when it isn't base64 to the last letter.
std::string from_base64(std::string_view text) {
    constexpr std::string_view letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (text.size() % 4 != 0) return {};
    std::string result;
    uint32_t bits = 0;
    int count = 0;
    for (int i = 0; i < 2 && text.ends_with('='); ++i) text.remove_suffix(1);
    for (const char c : text) {
        const size_t value = letters.find(c);
        if (value == letters.npos) return {};
        bits = bits << 6 | static_cast<uint32_t>(value);
        count += 6;
        if (count < 8) continue;
        count -= 8;
        result += static_cast<char>(bits >> count & 0xff);
    }
    return (bits & ((1u << count) - 1)) == 0 ? result : "";
}

// The lines of a file of minisign, each of which must end.
std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        if (end == text.npos) return {};
        lines.push_back(text.substr(0, end));
        text.remove_prefix(end + 1);
    }
    return lines;
}

bool authentic(const Feed& feed, std::string_view signature, const Digest& digest, const std::string& version) {
    const std::string keyFile = from_base64(feed.key), signatureFile = from_base64(signature);
    const std::vector<std::string_view> keyLines = lines_of(keyFile), lines = lines_of(signatureFile);
    if (keyLines.size() != 2 || lines.size() != 4) return false;
    const std::string key = from_base64(keyLines[1]), record = from_base64(lines[1]), whole = from_base64(lines[3]);
    std::string_view comment = lines[2];
    constexpr std::string_view before = "trusted comment: ";
    // "ED" is a signature of the hash. The eight bytes after it are the key's name.
    if (key.size() != 42 || !key.starts_with("Ed") || record.size() != 74 || !record.starts_with("ED") || key.compare(2, 8, record, 2, 8) != 0 ||
        whole.size() != 64 || !comment.starts_with(before) || !comment.ends_with("\tversion:" + version))
        return false;
    comment.remove_prefix(before.size());
    const std::string both = record.substr(10) + std::string(comment);
    return crypto_ed25519_check(bytes_of(record) + 10, bytes_of(key) + 10, digest.data(), digest.size()) == 0 &&
           crypto_ed25519_check(bytes_of(whole), bytes_of(key) + 10, bytes_of(both), both.size()) == 0;
}

// x.y.z or x.y.z-beta.n, and that without a beta comes after all of its betas. The app's own can be x.y, which is x.y.0.
using Version = std::array<int64_t, 4>;
std::optional<Version> parse_version(std::string_view text) {
    Version version{0, 0, 0, INT64_MAX};
    for (size_t i = 0; i < version.size(); ++i) {
        const std::string_view part = text.substr(0, text.find_first_not_of("0123456789"));
        if (part.empty() || part.size() > 9 || (part.size() > 1 && part.front() == '0')) return {};
        version[i] = 0;
        for (const char c : part) version[i] = version[i] * 10 + (c - '0');
        text.remove_prefix(part.size());
        if (i >= 2 && text.empty()) return version;
        const std::string_view separator = i < 2 ? "." : "-beta.";
        if (i == 3 || !text.starts_with(separator)) return {};
        text.remove_prefix(separator.size());
    }
    return {};
}
std::optional<Version> parse_own_version(const std::string& text) {
    return parse_version(std::ranges::count(text, '.') == 1 ? text + ".0" : text);
}

// Text with a zero in it isn't what anybody meant.
std::string field(json_object* object, const char* name) {
    const std::string_view text = raw_text(object, name);
    return text.find('\0') == text.npos ? std::string(text) : "";
}

// "00.09", as in a PS3's PARAM.SFO.
bool is_package_version(const std::string& text) {
    return text.size() == 5 && text.find_first_not_of("0123456789") == 2 && text[2] == '.' && text.find_first_not_of("0123456789", 3) == text.npos;
}

}  // namespace

Package::Package() { crypto_blake2b_init(&hash_, Digest().size()); }
void Package::add(const void* data, size_t bytes) {
    crypto_blake2b_update(&hash_, static_cast<const uint8_t*>(data), bytes);
    size_ += bytes;
}
Digest Package::digest() const {
    crypto_blake2b_ctx copy = hash_;
    Digest digest;
    crypto_blake2b_final(&copy, digest.data());
    return digest;
}
bool Package::is(const Feed& feed, const Offer& offer) const {
    return size_ == offer.size && authentic(feed, offer.signature, digest(), offer.version);
}

Check review(const Feed& feed, const std::string& envelope, Offer& offer) {
    offer = {};
    if (envelope.size() > maxFeedBytes || !feed.base.starts_with("https://") || feed.base.find_first_of("?#@\\") != std::string::npos ||
        (feed.channel != "beta" && feed.channel != "stable"))
        return Check::Invalid;
    const Json outer = parse_json(envelope);
    const std::string text = field(outer.get(), "signed");
    if (text.empty()) return Check::Invalid;
    // What the text says counts only once it is known who wrote it, except for its version, which the signature names too.
    const Json parsed = parse_json(text);
    json_object* const body = parsed.get();
    const std::string version = field(body, "version");
    const std::optional<Version> current = parse_own_version(feed.current), next = parse_version(version);
    Package signedText;
    signedText.add(text.data(), text.size());
    if (!current || !next || !authentic(feed, field(outer.get(), "signature"), signedText.digest(), version)) return Check::Invalid;

    if (field(body, "product") != "rommbridge" || field(body, "channel") != feed.channel || field(body, "target") != feed.platform() ||
        (feed.channel == "stable" && version.find('-') != version.npos))
        return Check::Invalid;
    Offer found{.version = version, .notes = field(body, "notes"), .url = field(body, "url"), .signature = field(body, "signature")};
    json_object* const size = member(body, "size", json_type_int);
    if (found.url != feed.base + "/" + feed.channel + "/" + version + "/" + feed.filename(version) || found.notes.empty() ||
        found.notes.size() > maxNotesBytes || found.signature.empty() || !size || json_object_get_int64(size) <= 0 ||
        json_object_get_int64(size) > static_cast<int64_t>(max_package(feed.target)))
        return Check::Invalid;
    found.size = static_cast<uint64_t>(json_object_get_int64(size));
    if (feed.target == Target::Psp) {
        // The file is the new EBOOT.PBP and nothing else. An update that needs more has another layout, and has to be copied by hand.
        if (field(body, "layout") != "psp-eboot-1") return Check::Invalid;
    } else {
        found.packageVersion = field(body, "packageVersion");
        if (field(body, "titleId") != "RMBR00001" || !is_package_version(found.packageVersion) || !is_package_version(feed.installedPackage) ||
            (*next > *current && found.packageVersion <= feed.installedPackage))
            return Check::Invalid;
    }
    if (*next <= *current) return Check::Current;
    offer = std::move(found);
    return Check::Available;
}

}  // namespace rb::updates
