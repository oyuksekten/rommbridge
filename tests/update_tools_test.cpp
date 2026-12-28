// tools/update_config.sh and tools/update_feed.py, which a release is made with.
#include "check.hpp"
#include "update_tools.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace {

struct Folder {
    std::string path;
    Folder() {
        char name[] = "/tmp/update-XXXXXX";
        path = mkdtemp(name);
    }
    ~Folder() { std::filesystem::remove_all(path); }
    void put(const std::string& name, const std::string& text) const { std::ofstream(path + "/" + name, std::ios::binary) << text; }
    std::string get(const std::string& name) const {
        std::ifstream file(path + "/" + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), {}};
    }
    bool run(const std::string& command) const { return std::system(("(" + command + ") > " + path + "/out 2> " + path + "/errors").c_str()) == 0; }
};

// The file of a key, but its first line doesn't say TEST.
std::string without_test(std::string file) { return Signer::base64(file.erase(file.find("TEST "), 5)); }
// One whose number isn't that of the tests' keys either. It is made here too.
Signer a_release_signer() {
    Signer signer(7);
    signer.id = "release7";
    return signer;
}
std::string a_real_key() { return without_test(a_release_signer().pub()); }
std::string setting(const std::string& url, const std::string& channel, const std::string& key) {
    return "# made up\nRB_UPDATE_URL=" + url + "\n\nRB_UPDATE_CHANNEL=" + channel + "\nRB_UPDATE_KEY=" + key + "\n";
}

}  // namespace

TEST(the_builds_setting) {
    const Folder folder;
    const std::string url = "https://updates.example.invalid/rommbridge", tool = "sh tools/update_config.sh ";
    CHECK(folder.run(tool) && folder.get("out") == "#pragma once\n#define RB_UPDATE_URL \"\"\n#define RB_UPDATE_CHANNEL \"\"\n#define RB_UPDATE_KEY \"\"\n");
    const auto takes = [&](const std::string& text) {
        folder.put("setting", text);
        const bool ok = folder.run(tool + folder.path + "/setting");
        CHECK(ok == folder.get("errors").empty() && ok != folder.get("out").empty());
        return ok;
    };
    CHECK(takes(setting(url, "stable", a_real_key())));
    CHECK(folder.get("out") == "#pragma once\n#define RB_UPDATE_URL \"" + url + "\"\n#define RB_UPDATE_CHANNEL \"stable\"\n#define RB_UPDATE_KEY \"" + a_real_key() + "\"\n");
    CHECK(takes(setting(url + "/", "beta", a_real_key())) && folder.get("out").find("rommbridge\"\n") != std::string::npos);
    std::string windows;
    for (const char c : setting(url, "stable", a_real_key())) windows += c == '\n' ? std::string("\r\n") : std::string(1, c);
    CHECK(takes(windows));

    CHECK(!takes(setting(url, "stable", Signer().key())) && folder.get("errors").find("a key for tests") != std::string::npos);
    // The same key with another first line.
    CHECK(!takes(setting(url, "stable", without_test(Signer().pub()))) && folder.get("errors").find("a key for tests") != std::string::npos);
    for (const char* wrong : {"", "http://updates.example.invalid", "https://", "https://a.invalid/x?y", "https://me@a.invalid", "https://a.invalid/\"x"})
        CHECK(!takes(setting(wrong, "stable", a_real_key())));
    for (const char* wrong : {"", "Stable", "nightly", "stable;ls"}) CHECK(!takes(setting(url, wrong, a_real_key())));
    for (const std::string& wrong : {std::string(), std::string("abc"), Signer::base64("one line\n"), a_real_key() + "\"", Signer::base64(Signer(7).minisig("x", "1.0.0"))})
        CHECK(!takes(setting(url, "stable", wrong)));
    CHECK(!takes(""));
    CHECK(!takes(setting(url, "stable", a_real_key()) + "RB_UPDATE_URL=https://b.invalid\n"));
    CHECK(!takes(setting(url, "stable", a_real_key()) + "touch " + folder.path + "/ran\n") && !std::filesystem::exists(folder.path + "/ran"));
    CHECK(!folder.run(tool + folder.path + "/none"));
}

TEST(a_release_that_the_app_takes) {
    const Folder folder;
    const Signer signer = a_release_signer();
    const std::string base = "https://updates.example.invalid/rommbridge", out = folder.path + "/release";
    const auto mark = [](const std::string& version, const std::string& url, const std::string& channel, const std::string& key) {
        return "RomMBridge-update-mark\n" + version + "\n" + url + "\n" + channel + "\n" + key + "\n";
    };
    const auto a_file = [](const std::string& text) { return std::string("\0PBP", 4) + std::string(3000, 'p') + text + std::string("\0end", 4); };
    folder.put("notes.txt", "Games start faster.\n\"Quoted\", and \xc3\xb6.\n");
    folder.put("setting", setting(base + "/", "stable", a_real_key()));
    const auto body = [&](const std::string& version) {
        return folder.run("python3 -B tools/update_feed.py body --config " + folder.path + "/setting --version " + version + " --notes " + folder.path +
                          "/notes.txt --package " + folder.path + "/EBOOT.PBP --out " + out);
    };
    const auto refuses = [&](const std::string& version, const std::string& why) {
        const bool refused = !body(version) && folder.get("errors").find(why) != std::string::npos && !std::filesystem::exists(out);
        if (!refused) std::printf("  %s\n", folder.get("errors").c_str());
        return refused;
    };
    const auto put = [&](const std::string& program, const std::string& version, const Signer& by) {
        folder.put("EBOOT.PBP", program);
        folder.put("EBOOT.PBP.minisig", by.minisig(program, version));
    };
    const std::string program = a_file(mark("0.2.0", base, "stable", a_real_key()));

    folder.put("EBOOT.PBP", program);
    CHECK(refuses("0.2.0", "sign"));
    put(program, "0.2.1", signer);
    CHECK(refuses("0.2.0", "version:0.2.0"));
    put(program, "0.2.0", Signer(2));
    CHECK(refuses("0.2.0", "another key"));
    put(program, "0.2.0", signer);
    CHECK(refuses("0.2", "0.2.0 or") && refuses("v0.2.0", "0.2.0 or"));

    // A build that would never update again, or that would offer the same update for ever.
    const auto built = [&](const std::string& marked, const std::string& why) {
        put(a_file(marked), "0.2.0", signer);
        return refuses("0.2.0", why);
    };
    CHECK(built("", "no mark"));
    CHECK(built(mark("0.2.0", "", "", ""), "without RB_UPDATE_CONFIG"));
    CHECK(built(mark("0.2.0", "https://other.example.invalid", "stable", a_real_key()), "address"));
    CHECK(built(mark("0.2.0", base, "beta", a_real_key()), "channel"));
    CHECK(built(mark("0.2.0", base, "stable", without_test(Signer(3).pub())), "key"));
    CHECK(built(mark("0.1", base, "stable", a_real_key()), "version 0.1"));

    put(program, "0.2.0", signer);
    CHECK(body("0.2.0") && folder.get("release/0.2.0/RomMBridge-0.2.0-psp.pbp") == program);
    const std::string feedStep = "python3 -B tools/update_feed.py feed --out " + out;
    CHECK(!folder.run(feedStep));
    folder.put("release/body.json.minisig", signer.minisig(folder.get("release/body.json"), "0.2.0"));
    CHECK(folder.run(feedStep));

    const rb::updates::Feed feed{.base = base, .channel = "stable", .key = a_real_key(), .current = "0.1"};
    rb::updates::Offer offer;
    CHECK(review(feed, folder.get("release/psp.json"), offer) == rb::updates::Check::Available);
    CHECK(offer.version == "0.2.0" && offer.notes == "Games start faster.\n\"Quoted\", and \xc3\xb6." && offer.size == program.size());
    rb::updates::Package package;
    package.add(program.data(), program.size());
    CHECK(package.is(feed, offer));

    // A beta isn't for the channel stable.
    const std::string beta = a_file(mark("0.2.0-beta.1", base, "beta", a_real_key()));
    put(beta, "0.2.0-beta.1", signer);
    CHECK(!body("0.2.0-beta.1"));
    folder.put("setting", setting(base, "beta", a_real_key()));
    CHECK(body("0.2.0-beta.1"));
}

TEST_MAIN
