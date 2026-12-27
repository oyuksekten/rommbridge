// Makes signed updates for the tests, as minisign and tools/update_feed.py would. Its keys are made here, are of no use for anything
// else, and say TEST, which tools/update_config.sh refuses.
#pragma once
#include "updates/monocypher/monocypher-ed25519.h"
#include "updates/feed.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>

struct Signer {
    std::array<uint8_t, 64> secret = {};
    std::array<uint8_t, 32> open = {};
    std::string id;

    // Each number is another key.
    explicit Signer(uint8_t number = 1) : id(std::string("testkey") + static_cast<char>('0' + number)) {
        std::array<uint8_t, 32> seed = {};
        seed.fill(number);
        crypto_ed25519_key_pair(secret.data(), open.data(), seed.data());
    }
    static std::string base64(std::string_view bytes) {
        constexpr char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string text;
        for (size_t i = 0; i < bytes.size(); i += 3) {
            const auto at = [&](size_t n) { return i + n < bytes.size() ? static_cast<uint8_t>(bytes[i + n]) : 0u; };
            const uint32_t three = at(0) << 16 | at(1) << 8 | at(2);
            for (size_t n = 0; n < 4; ++n) text += i + n <= bytes.size() ? letters[three >> (18 - 6 * n) & 63] : '=';
        }
        return text;
    }
    std::string sign(std::string_view text) const {
        std::array<uint8_t, 64> signature = {};
        crypto_ed25519_sign(signature.data(), secret.data(), reinterpret_cast<const uint8_t*>(text.data()), text.size());
        return {reinterpret_cast<const char*>(signature.data()), signature.size()};
    }
    // The two texts are files of minisign.
    std::string pub() const {
        return "untrusted comment: RomMBridge TEST minisign public key\n" +
               base64("Ed" + id + std::string(reinterpret_cast<const char*>(open.data()), open.size())) + "\n";
    }
    std::string key() const { return base64(pub()); }
    std::string minisig(std::string_view content, const std::string& version) const {
        std::array<uint8_t, 64> digest = {};
        crypto_blake2b(digest.data(), digest.size(), reinterpret_cast<const uint8_t*>(content.data()), content.size());
        const std::string signature = sign({reinterpret_cast<const char*>(digest.data()), digest.size()});
        const std::string comment = "timestamp:1\tversion:" + version;
        return "untrusted comment: a test\n" + base64("ED" + id + signature) + "\ntrusted comment: " + comment + "\n" +
               base64(sign(signature + comment)) + "\n";
    }
};

inline std::string in_quotes(const std::string& text) {
    std::string result = "\"";
    for (const char c : text) {
        if (c == '\n') result += "\\n";
        else if (c == '\t') result += "\\t";
        else if (c == '"' || c == '\\') result += std::string("\\") + c;
        else result += c;
    }
    return result + "\"";
}

struct Release {
    rb::updates::Feed feed;
    std::string version, file;
    Signer signer;
    std::map<std::string, std::string> fields = {};  // each already as JSON

    Release(rb::updates::Feed from, std::string ofVersion, std::string content, Signer by = Signer())
        : feed(std::move(from)), version(std::move(ofVersion)), file(std::move(content)), signer(by) {
        fields = {{"product", in_quotes("rommbridge")}, {"channel", in_quotes(feed.channel)}, {"target", in_quotes(feed.platform())},
                  {"version", in_quotes(version)}, {"notes", in_quotes("Games start faster.")},
                  {"url", in_quotes(feed.base + "/" + feed.channel + "/" + version + "/" + feed.filename(version))},
                  {"size", std::to_string(file.size())}, {"signature", in_quotes(Signer::base64(signer.minisig(file, version)))},
                  {"layout", in_quotes("psp-eboot-1")}};
        if (feed.target == rb::updates::Target::Ps3) fields["titleId"] = in_quotes("RMBR00001"), fields["packageVersion"] = in_quotes("00.09");
    }
    Release& with(const std::string& field, const std::string& json) {
        if (json.empty()) fields.erase(field);
        else fields[field] = json;
        return *this;
    }
    std::string body() const {
        std::string text = "{";
        for (const auto& [name, value] : fields) text += (text.size() > 1 ? "," : "") + in_quotes(name) + ":" + value;
        return text + "}";
    }
    std::string envelope(const std::string& body, const std::string& minisig) const {
        return "{\"signed\":" + in_quotes(body) + ",\"signature\":" + in_quotes(Signer::base64(minisig)) + "}";
    }
    std::string envelope() const { return envelope(body(), signer.minisig(body(), version)); }
};
