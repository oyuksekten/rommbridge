#include "../core/source/blocks.hpp"
#include "check.hpp"
#include "memory_files.hpp"
#include "rb/check.hpp"
#include "rb/sha1.hpp"
#include "short_memory.hpp"

#include <bit>
#include <cstring>
#include <random>
#include <string>
#include <vector>

using rb::Check;
using rb::Sha1;
using rb::Verdict;

namespace {

const std::string path = "/dev_hdd0/game.part";
const Check everyCheck[] = {Check::Package, Check::RomHash, Check::SizeOnly};

template <typename Bytes>
std::string hex(const Bytes& bytes) {
    std::string text;
    for (const uint8_t byte : bytes) {
        text += "0123456789abcdef"[byte >> 4];
        text += "0123456789abcdef"[byte & 15];
    }
    return text;
}
Sha1 hashed(std::string_view data) {
    Sha1 hash;
    hash.add(data.data(), data.size());
    return hash;
}
std::string sha1(std::string_view data) { return hex(hashed(data).done()); }
std::string raw_sha1(std::string_view data) {
    const auto hash = hashed(data).done();
    return {hash.begin(), hash.end()};
}
std::string pattern(size_t size) {
    std::string data(size, '\0');
    for (size_t i = 0; i < size; ++i) data[i] = static_cast<char>(i * 7 + i / 251);
    return data;
}
std::string flipped(std::string data, size_t at) {
    data[at] ^= 1;
    return data;
}
std::string with_checksum(std::string text) { return text + sha1(text).substr(0, 8); }

// "\x7fPKG", a revision, the type (1 is PS3), the size of the whole package at 24 and otherwise anything.
std::string package_body(size_t size, char type = 1, uint64_t stated = 0) {
    std::string body = pattern(size);
    body.replace(0, 8, std::string("\x7fPKG\x80\0\0", 7) + type);
    if (stated == 0) stated = size + 32;
    for (int i = 0; i < 8; ++i) body[24 + i] = static_cast<char>(stated >> (56 - 8 * i));
    return body;
}
std::string package(size_t size, char type = 1, uint64_t stated = 0) {
    const std::string body = package_body(size - 32, type, stated);
    return body + raw_sha1(body) + std::string(12, '\0');
}

// What one check of `onDisk` finds, when `arrived` is what the server sent.
struct Download {
    MemoryFiles files;
    rb::RomFile file{};
    Sha1 received;
    std::atomic<bool> stop{false};
    std::vector<uint64_t> progress;

    explicit Download(const std::string& arrived) : Download(arrived, arrived) {}
    Download(const std::string& arrived, const std::string& onDisk) : received(hashed(arrived)) {
        file.size = arrived.size();
        files.files[path].data = onDisk;
    }
    Verdict check(Check how) {
        return rb::check_file(files, path, file, how, received, &stop,
                              [&](uint64_t bytes) { progress.push_back(bytes); });
    }
};
Verdict checked(const std::string& data, Check how) { return Download(data).check(how); }

struct Known {
    size_t size;
    const char *sha1, *md5;
};
// Of pattern(size), from Python's hashlib.
const Known known[] = {
    {0, "da39a3ee5e6b4b0d3255bfef95601890afd80709", "d41d8cd98f00b204e9800998ecf8427e"},
    {1, "5ba93c9db0cff93f52b521d7420e43f6eda2784f", "93b885adfe0da089cdf634904fd59f71"},
    {55, "aecd1643c9903b9bae8cb94f53c50f8a4e18605b", "8d24280288a696559fd8d5aa1b6d8c6e"},
    {56, "f5d65c621c02cc8e785159feff8088e3072da1bc", "ef2c72b7254c92459e498eddd4ace573"},
    {57, "a69640f450b01dd44b096a2a697b52e3f2aeb117", "5e319059f1ba9373988437b589fb9f21"},
    {63, "4952f0fe097e4d6410ae9eab4855aa836caf3bff", "c4c8c6d513f4e1604eb18508a1769364"},
    {64, "1e17ae1fc093e5daca033553c97a5192ca164486", "a2fcb39a253b9b785b1f97518fa37683"},
    {65, "ac44f5dbe3e9b5d2733fc9537fcad715c3c20bc3", "e49fe82d0bb12967a196c85de313e446"},
    {119, "b4a4e69060d0b1e7e8ebbf7041a4211c63438b57", "1640deea49ebb258ec6ede18d4b2d2d7"},
    {120, "b651390c2996406336a3f6647e4b590c18cdd6f8", "05f879f7b542a7ebf0605adff67d4423"},
    {127, "374f47c1c8d4700fc2588e71f6d1e861b431b5c3", "c774d99f2281f28edc4257944c8871d1"},
    {128, "516846cd40bd1fe431119c3b0a0f362957992ee8", "fe942895e9aae953f3e246e5fd00739d"},
    {1000, "6c6beb6df1e44df7e38305e59f32c9de671140d4", "137d21fabb27e840e228579962bc2cdc"},
    {100000, "e2302d6d30c391ab6cbab1bc008e1e4add094d77", "d4daff469aac4cf8a8f2c0e812ced852"},
};

}  // namespace

TEST(sha1_published_vectors) {
    CHECK(sha1("") == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    CHECK(sha1("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(sha1("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
    CHECK(sha1(std::string(1000000, 'a')) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
}

TEST(sha1_around_block_edges) {
    for (const Known& one : known) CHECK(sha1(pattern(one.size)) == one.sha1);
}

TEST(sha1_in_parts_and_after_done) {
    const std::string data = pattern(150);
    const std::string whole = sha1(data);
    for (size_t at = 0; at <= data.size(); ++at) {
        Sha1 hash = hashed(data.substr(0, at));
        CHECK(hex(hash.done()) == sha1(data.substr(0, at)));
        hash.add(data.data() + at, data.size() - at);
        CHECK(hex(hash.done()) == whole);
    }
    Sha1 hash;
    for (const char& c : data) hash.add(&c, 1);
    hash.add(nullptr, 0);
    CHECK(hex(hash.done()) == whole);
}

TEST(sha1_saved_and_loaded_at_every_position) {
    const std::string data = pattern(150);
    const std::string whole = sha1(data);
    for (size_t at = 0; at <= data.size(); ++at) {  // 77 included
        const std::string text = hashed(data.substr(0, at)).save();
        CHECK(text.size() <= Sha1::maxSaved);
        CHECK(text.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyz:") == text.npos);
        std::optional<Sha1> hash = Sha1::load(text);
        CHECK(hash.has_value());
        if (!hash) continue;
        CHECK(hash->save() == text);
        CHECK(hash->length() == at);
        hash->add(data.data() + at, data.size() - at);
        CHECK(hex(hash->done()) == whole);
    }
    CHECK(hashed(pattern(63)).save().size() == Sha1::maxSaved);
}

// queue.tsv holds this text, so another version of the app has to read it and write the same.
TEST(sha1_saves_the_same_text_as_ever) {
    const std::pair<size_t, const char*> saved[] = {
        {0, "1:67452301efcdab8998badcfe10325476c3d2e1f00000000000000000295bc5e5"},
        {63, "1:67452301efcdab8998badcfe10325476c3d2e1f0000000000000003f00070e151c232a31383f464d545b626970777e858c939aa1a8afb6"
             "bdc4cbd2d9e0e7eef5fc030a11181f262d343b424950575e656c737a81888f969da4abb23c83c295"},
        {77, "1:45ad012a3b283a107251a29bb3eed86141a4fd48000000000000004dc0c7ced5dce3eaf1f8ff060d148c3edc8b"},
        {128, "1:b7b0342a24f1b9fde232a4fa7c99e65c7194326f0000000000000080a739e1a3"},
    };
    for (const auto& [size, text] : saved) CHECK(hashed(pattern(size)).save() == text);
}

// The app's own is written for speed.
TEST(sha1_agrees_with_a_plain_one_for_random_bytes_anywhere_in_memory) {
    const auto plain = [](std::string data) {
        const uint64_t bits = data.size() * 8;
        data += '\x80';
        while (data.size() % 64 != 56) data += '\0';
        for (int i = 56; i >= 0; i -= 8) data += static_cast<char>(bits >> i);
        uint32_t state[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
        for (size_t at = 0; at < data.size(); at += 64) {
            uint32_t w[80] = {}, v[5];
            for (size_t i = 0; i < 64; ++i) w[i / 4] = w[i / 4] << 8 | static_cast<uint8_t>(data[at + i]);
            for (int i = 16; i < 80; ++i) w[i] = std::rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
            std::memcpy(v, state, sizeof v);
            for (int i = 0; i < 80; ++i) {
                const uint32_t b = v[1], c = v[2], d = v[3];
                const uint32_t mixed = i < 20   ? ((b & c) | (~b & d)) + 0x5a827999
                                       : i < 40 ? (b ^ c ^ d) + 0x6ed9eba1
                                       : i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8f1bbcdc
                                                : (b ^ c ^ d) + 0xca62c1d6;
                const uint32_t first = std::rotl(v[0], 5) + mixed + v[4] + w[i];
                v[4] = d, v[3] = c, v[2] = std::rotl(b, 30), v[1] = v[0], v[0] = first;
            }
            for (int i = 0; i < 5; ++i) state[i] += v[i];
        }
        std::string text;
        for (const uint32_t word : state)
            for (int i = 28; i >= 0; i -= 4) text += "0123456789abcdef"[word >> i & 15];
        return text;
    };
    std::mt19937 random(1);
    std::string memory(1000, '\0');
    for (int round = 0; round < 5000; ++round) {
        for (int i = 0; i < 20; ++i) memory[random() % memory.size()] = static_cast<char>(random());
        const size_t at = random() % 16, size = random() % 300, first = random() % (size + 1);
        const std::string_view data = std::string_view(memory).substr(at, size);
        Sha1 hash = hashed(data.substr(0, first));
        hash.add(data.data() + first, size - first);
        CHECK(hex(hash.done()) == plain(std::string(data)));
    }
}

TEST(sha1_refuses_a_damaged_state) {
    const std::string text = hashed(pattern(77)).save();
    CHECK(Sha1::load(text).has_value());
    for (size_t size = 0; size < text.size(); ++size) CHECK(!Sha1::load(text.substr(0, size)));
    for (size_t at = 0; at < text.size(); ++at) {
        CHECK(!Sha1::load(text.substr(0, at) + text.substr(at + 1)));
        for (const char c : std::string("0f:gA \t\n\0\xff", 10)) {
            std::string other = text;
            other[at] = c;
            if (other != text) CHECK(!Sha1::load(other));
        }
    }
    CHECK(!Sha1::load(text + "0"));
    CHECK(!Sha1::load(text + "\n"));
    CHECK(!Sha1::load(" " + text));
    CHECK(!Sha1::load(std::string(100000, '0')));
}

TEST(sha1_refuses_another_form_with_a_right_checksum) {
    const std::string text = hashed(pattern(77)).save();
    const std::string body = text.substr(0, text.size() - 8);
    CHECK(with_checksum(body) == text);
    CHECK(body.starts_with("1:"));
    CHECK(!Sha1::load(with_checksum("2" + body.substr(1))));
    CHECK(!Sha1::load(with_checksum(body + "00")));
    CHECK(!Sha1::load(with_checksum(body.substr(0, body.size() - 2))));
    CHECK(!Sha1::load(with_checksum(body.substr(0, body.size() - 1) + "g")));
    CHECK(!Sha1::load(with_checksum("1:")));
}

// The state after 4 GiB of zeros and "0123456789", saved once by this code. The expected hashes are from Python's
// hashlib over the same bytes, so the state, the length and the saved form are all checked without hashing 4 GiB here.
TEST(sha1_counts_beyond_4_gib) {
    std::optional<Sha1> hash = Sha1::load(
        "1:d6d0ccd0737c474d3119ccc0d168df143d2453be000000010000000a30313233343536373839d77058d1");
    CHECK(hash.has_value());
    if (!hash) return;
    CHECK(hex(hash->done()) == "eefbcb3989b1c28c2bd6139c30f4fc99a18763fb");
    hash->add("abc", 3);
    CHECK(hash->length() == (1ull << 32) + 13);
    CHECK(hex(hash->done()) == "00d8a53cb8822202e98a62269f66510fc71ec411");
}

TEST(padding_holds_lengths_beyond_4_gib) {
    const auto end = [](std::endian order) {
        const rb::Padding last = rb::padding((1ull << 32) + 10, order);
        return hex(std::string(last.bytes.begin(), last.bytes.begin() + last.size).substr(46));
    };
    CHECK(end(std::endian::big) == "0000000800000050");
    CHECK(end(std::endian::little) == "5000000008000000");
}

TEST(md5_vectors_and_block_edges) {
    const auto matches = [](const std::string& data, const char* md5) {
        Download one(data);
        one.file.md5 = md5;
        return one.check(Check::RomHash) == Verdict::Verified;
    };
    CHECK(matches("", "d41d8cd98f00b204e9800998ecf8427e"));
    CHECK(matches("a", "0cc175b9c0f1b6a831c399e269772661"));
    CHECK(matches("abc", "900150983cd24fb0d6963f7d28e17f72"));
    CHECK(matches("message digest", "f96b697d7cb7938d525a2f31aaf161d0"));
    CHECK(matches("abcdefghijklmnopqrstuvwxyz", "c3fcd3d76192e4007dfb496cca67e13b"));
    CHECK(matches("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "d174ab98d277d9f5a5611c2c9f419d9f"));
    CHECK(matches("12345678901234567890123456789012345678901234567890123456789012345678901234567890",
                  "57edf4a22be3c955ac49da2e2107b67a"));
    for (const Known& one : known) CHECK(matches(pattern(one.size), one.md5));
}

TEST(the_drive_must_hold_what_arrived) {
    const std::string data = package(200000);
    for (const Check how : everyCheck) {
        for (const size_t at : {size_t{0}, size_t{5}, size_t{100000}, data.size() - 30, data.size() - 1}) {
            Download one(data, flipped(data, at));
            one.file.sha1 = sha1(flipped(data, at));
            CHECK(one.check(how) == Verdict::Damaged);
        }
    }
}

TEST(a_wrong_size_is_damaged) {
    const std::string data = package(1000);
    for (const Check how : everyCheck) {
        for (const std::string& onDisk : {data.substr(0, 999), data + '\0', std::string()}) {
            Download one(data, onDisk);
            one.received = hashed(onDisk);
            CHECK(one.check(how) == Verdict::Damaged);
            CHECK(one.progress.empty());
        }
    }
}

TEST(rom_hashes) {
    const std::string data = "abc";
    const std::string rightSha1 = "a9993e364706816aba3e25717850c26c9cd0d89d";
    const std::string rightMd5 = "900150983cd24fb0d6963f7d28e17f72";
    const auto verdict = [&](const std::string& sha1, const std::string& md5, Check how = Check::RomHash) {
        Download one(data);
        one.file.sha1 = sha1;
        one.file.md5 = md5;
        return one.check(how);
    };
    CHECK(verdict(rightSha1, "") == Verdict::Verified);
    CHECK(verdict(flipped(rightSha1, 39), "") == Verdict::Damaged);
    CHECK(verdict("", rightMd5) == Verdict::Verified);
    CHECK(verdict("", flipped(rightMd5, 0)) == Verdict::Damaged);
    CHECK(verdict("", "") == Verdict::SizeOnly);
    // MD5 only counts without a SHA-1.
    CHECK(verdict(rightSha1, flipped(rightMd5, 0)) == Verdict::Verified);
    CHECK(verdict(flipped(rightSha1, 0), rightMd5) == Verdict::Damaged);
    // RomM's hash of an archive is of a file inside it, so it doesn't count there.
    CHECK(verdict(flipped(rightSha1, 0), flipped(rightMd5, 0), Check::SizeOnly) == Verdict::SizeOnly);
}

TEST(packages_with_a_hash_from_romm) {
    const std::string good = package(1000), badFooter = flipped(good, 970);
    const std::string noFooter = package_body(968) + std::string(32, '\0');
    const auto verdict = [](const std::string& data, bool right) {
        Download one(data);
        one.file.sha1 = flipped(sha1(data), 0);
        if (right) one.file.sha1 = sha1(data);
        return one.check(Check::Package);
    };
    CHECK(verdict(good, true) == Verdict::Verified);
    CHECK(verdict(good, false) == Verdict::Damaged);
    CHECK(verdict(badFooter, true) == Verdict::Damaged);
    CHECK(verdict(noFooter, true) == Verdict::Verified);
    CHECK(verdict(noFooter, false) == Verdict::Damaged);
    CHECK(verdict(pattern(1000), true) == Verdict::Verified);
    CHECK(verdict(pattern(1000), false) == Verdict::Damaged);

    Download one("abc");
    one.file.md5 = "900150983cd24fb0d6963f7d28e17f72";
    CHECK(one.check(Check::Package) == Verdict::Verified);
    one.file.md5[0] = '8';
    CHECK(one.check(Check::Package) == Verdict::Damaged);
}

TEST(size_only_never_says_verified) {
    CHECK(checked(pattern(200000), Check::SizeOnly) == Verdict::SizeOnly);
    CHECK(checked(package(200000), Check::SizeOnly) == Verdict::SizeOnly);
    CHECK(checked("", Check::SizeOnly) == Verdict::SizeOnly);
}

TEST(package_footers) {
    const std::string good = package(1000);
    CHECK(checked(good, Check::Package) == Verdict::Verified);
    // Damaged before it was sent, so it matches what arrived.
    for (const size_t at : {size_t{8}, size_t{500}, size_t{967}, size_t{968}, size_t{987}})
        CHECK(checked(flipped(good, at), Check::Package) == Verdict::Damaged);
    // The last 12 bytes aren't zero: another layout.
    CHECK(checked(flipped(good, 988), Check::Package) == Verdict::SizeOnly);
    CHECK(checked(flipped(good, 999), Check::Package) == Verdict::SizeOnly);
    // Some homebrew tools leave the whole footer empty.
    CHECK(checked(package_body(968) + std::string(32, '\0'), Check::Package) == Verdict::SizeOnly);
}

// Cut before it was sent, so it matches what arrived.
TEST(a_package_shorter_than_it_states) {
    const std::string empty = package_body(200000 - 32) + std::string(32, '\0');
    for (const std::string& whole : {package(200000), empty}) {
        for (const size_t size : {size_t{8}, size_t{24}, size_t{31}, size_t{32}, size_t{159}, size_t{160}, size_t{161},
                                  size_t{65536}, size_t{131072}, whole.size() - 32, whole.size() - 1})
            CHECK(checked(whole.substr(0, size), Check::Package) == Verdict::Damaged);
        CHECK(checked(whole.substr(0, 7), Check::Package) == Verdict::SizeOnly);
        CHECK(checked(whole.substr(0, 100000), Check::SizeOnly) == Verdict::SizeOnly);
    }
    // Also when everything else is right.
    CHECK(checked(package(1000, 1, 1001), Check::Package) == Verdict::Damaged);
    CHECK(checked(package(1000, 1, 1ull << 32), Check::Package) == Verdict::Damaged);
    CHECK(checked(package(1000, 1, UINT64_MAX), Check::Package) == Verdict::Damaged);
}

TEST(a_package_longer_than_it_states) {
    CHECK(checked(package(1000) + pattern(50), Check::Package) == Verdict::SizeOnly);
    CHECK(checked(package(1000) + std::string(48, '\0'), Check::Package) == Verdict::SizeOnly);
    // The footer at the end of the file still decides.
    CHECK(checked(package(1000, 1, 1), Check::Package) == Verdict::Verified);
    CHECK(checked(flipped(package(1000, 1, 999), 500), Check::Package) == Verdict::Damaged);
}

TEST(files_that_are_not_ps3_packages) {
    CHECK(checked(flipped(package(1000), 0), Check::Package) == Verdict::SizeOnly);
    CHECK(checked(flipped(package(1000), 3), Check::Package) == Verdict::SizeOnly);
    CHECK(checked(package(1000, 2), Check::Package) == Verdict::SizeOnly);
    CHECK(checked(pattern(1000), Check::Package) == Verdict::SizeOnly);
    for (size_t size = 0; size < 200; ++size) CHECK(checked(pattern(size), Check::Package) == Verdict::SizeOnly);
}

// Every way the footer can lie across an edge of the usual buffer sizes.
TEST(package_footers_across_reads) {
    for (const size_t edge : {4096u, 65536u, 131072u, 196608u}) {
        for (size_t size = edge - 1; size <= edge + 34; ++size) {
            const std::string good = package(size);
            CHECK(checked(good, Check::Package) == Verdict::Verified);
            CHECK(checked(flipped(good, size - 32), Check::Package) == Verdict::Damaged);
            CHECK(checked(flipped(good, size - 1), Check::Package) == Verdict::SizeOnly);
        }
    }
}

TEST(unreadable_files) {
    const std::string data = pattern(300000);
    for (const Check how : everyCheck) {
        Download fine(data);
        CHECK(fine.check(how) == Verdict::SizeOnly);
        CHECK(fine.files.calls > 3);
        for (int call = 1; call <= fine.files.calls; ++call) {
            Download one(data);
            one.files.failAt = call;
            CHECK(one.check(how) == Verdict::Unreadable);
        }
        Download gone(data);
        gone.files.files.clear();
        CHECK(gone.check(how) == Verdict::Unreadable);
    }
}

TEST(a_file_cut_or_taken_away_while_it_is_read) {
    Download cut(pattern(300000));
    CHECK(rb::check_file(cut.files, path, cut.file, Check::SizeOnly, cut.received, nullptr, [&](uint64_t bytes) {
              cut.files.files[path].data.resize(bytes);
          }) == Verdict::Damaged);
    // The buffer still holds zeros after an empty read, so the hash alone wouldn't notice.
    Download zeros(std::string(300000, '\0'));
    CHECK(rb::check_file(zeros.files, path, zeros.file, Check::SizeOnly, zeros.received, nullptr, [&](uint64_t bytes) {
              zeros.files.files[path].data.resize(bytes);
          }) == Verdict::Damaged);
    Download gone(pattern(300000));
    CHECK(rb::check_file(gone.files, path, gone.file, Check::SizeOnly, gone.received, nullptr, [&](uint64_t) {
              gone.files.files.clear();
          }) == Verdict::Unreadable);
}

TEST(short_memory_says_nothing_about_the_file) {
    Download one(pattern(300000));
    bool threw = false;
    try {
        const ShortMemory memory(0, 60'000);
        one.check(Check::SizeOnly);
    } catch (const std::bad_alloc&) {
        threw = true;
    }
    CHECK(threw && one.check(Check::SizeOnly) == Verdict::SizeOnly);
}

TEST(stops_between_reads) {
    Download one(pattern(300000));
    one.stop = true;
    CHECK(one.check(Check::SizeOnly) == Verdict::Stopped);
    CHECK(one.progress.empty());

    int reads = 0;
    one.stop = false;
    CHECK(rb::check_file(one.files, path, one.file, Check::SizeOnly, one.received, &one.stop, [&](uint64_t) {
              one.stop = ++reads == 2;
          }) == Verdict::Stopped);
    CHECK(reads == 2);
}

TEST(progress_goes_up_to_the_size) {
    Download one(pattern(300000));
    CHECK(one.check(Check::SizeOnly) == Verdict::SizeOnly);
    CHECK(one.progress.size() > 1 && one.progress.size() <= 300000 / 4096 + 1 && one.progress.back() == 300000);
    CHECK(std::ranges::adjacent_find(one.progress, std::greater_equal()) == one.progress.end());
    CHECK(rb::check_file(one.files, path, one.file, Check::SizeOnly, one.received, nullptr, {}) == Verdict::SizeOnly);
}

TEST_MAIN
