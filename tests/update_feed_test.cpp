// An update's feed and its file: what is taken, and everything that is refused. Both consoles.
#include "check.hpp"
#include "update_tools.hpp"

#include <vector>

using namespace rb::updates;

namespace {

const std::string content = std::string("\0PBP", 4) + std::string(5000, 'x');

Feed a_feed(const std::string& channel = "stable") {
    return {.base = "https://updates.example.invalid/rommbridge", .channel = channel, .key = Signer().key(), .current = "0.1"};
}
Check review(const Feed& feed, const std::string& envelope) {
    Offer offer{"left over", "", "", "", 1, ""};
    const Check check = review(feed, envelope, offer);
    if (check != Check::Available) CHECK(offer == Offer{});
    return check;
}
Check review(const Release& release) { return review(release.feed, release.envelope()); }
Check version_seen(const std::string& current, const std::string& next, const std::string& channel = "beta") {
    Feed feed = a_feed(channel);
    feed.current = current;
    return review(Release(feed, next, content));
}
Package package(std::string_view bytes) {
    Package result;
    for (size_t at = 0; at < bytes.size(); at += 700) result.add(bytes.data() + at, std::min<size_t>(700, bytes.size() - at));
    return result;
}

}  // namespace

TEST(a_newer_version_is_offered) {
    const Release release(a_feed(), "0.2.0", content);
    Offer offer;
    CHECK(review(release.feed, release.envelope(), offer) == Check::Available);
    CHECK(offer.version == "0.2.0" && offer.notes == "Games start faster." && offer.size == content.size());
    CHECK(offer.url == "https://updates.example.invalid/rommbridge/stable/0.2.0/RomMBridge-0.2.0-psp.pbp");
    CHECK(release.feed.endpoint() == "https://updates.example.invalid/rommbridge/stable/psp.json");
    CHECK(package(content).is(release.feed, offer));
}

TEST(versions_are_compared_by_their_numbers) {
    CHECK(version_seen("0.1", "0.1.0") == Check::Current);  // the app's own version has two parts
    CHECK(version_seen("0.1", "0.1.1") == Check::Available);
    CHECK(version_seen("0.9.0", "0.10.0") == Check::Available);
    CHECK(version_seen("0.2.0", "0.1.9") == Check::Current);
    CHECK(version_seen("0.2.0-beta.2", "0.2.0-beta.10") == Check::Available);
    CHECK(version_seen("0.2.0-beta.10", "0.2.0") == Check::Available);
    CHECK(version_seen("0.2.0", "0.2.0-beta.11") == Check::Current);
    for (const char* wrong : {"", "1", "0.2", "0.2.0.1", "0.02.0", "v0.2.0", "0.2.0-beta", "0.2.0-beta.", "0.2.0-rc.1", "0.2.0-beta.1.1", "0.2.0 ",
                              "1234567890.0.0", "-1.0.0", "0..2"})
        CHECK(version_seen("0.1", wrong) == Check::Invalid);
    CHECK(version_seen("", "0.2.0") == Check::Invalid && version_seen("one", "0.2.0") == Check::Invalid);
}

TEST(the_stable_channel_takes_no_beta) {
    CHECK(version_seen("0.1", "0.2.0-beta.1", "stable") == Check::Invalid);
    CHECK(version_seen("0.1", "0.2.0-beta.1", "beta") == Check::Available);
}

TEST(only_what_the_right_key_signed_counts) {
    const Release release(a_feed(), "0.2.0", content);
    const std::string body = release.body();
    CHECK(review(Release(a_feed(), "0.2.0", content, Signer(2))) == Check::Invalid);
    // The right key's name on another key's signature.
    Signer liar(2);
    liar.id = release.signer.id;
    CHECK(review(Release(a_feed(), "0.2.0", content, liar)) == Check::Invalid);
    // Another text than the signed one.
    CHECK(review(release.feed, release.envelope(body, release.signer.minisig(body + " ", "0.2.0"))) == Check::Invalid);
    // Right signatures, but made for another version.
    CHECK(review(release.feed, release.envelope(body, release.signer.minisig(body, "0.3.0"))) == Check::Invalid);
    // A changed comment: only the second signature covers it.
    std::string minisig = release.signer.minisig(body, "0.2.0");
    minisig.replace(minisig.find("timestamp:1"), 11, "timestamp:2");
    CHECK(review(release.feed, release.envelope(body, minisig)) == Check::Invalid);
    CHECK(review(release.feed, release.envelope(body, "")) == Check::Invalid);
    CHECK(review(release.feed, release.envelope(body, release.signer.minisig(body, "0.2.0") + "more\n")) == Check::Invalid);
    Feed feed = a_feed();
    for (const std::string& key : {std::string(), std::string("not a key"), Signer::base64("one line"), Signer(3).key(), feed.key.substr(0, feed.key.size() - 4)}) {
        feed.key = key;
        CHECK(review(feed, release.envelope()) == Check::Invalid);
    }
}

TEST(a_signature_of_the_whole_file_is_needed) {
    // "Ed" is minisign's older kind, which signs the file itself and not its hash.
    const Release release(a_feed(), "0.2.0", content);
    const std::string body = release.body(), comment = "timestamp:1\tversion:0.2.0", signature = release.signer.sign(body);
    const std::string old = "untrusted comment: a test\n" + Signer::base64("Ed" + release.signer.id + signature) + "\ntrusted comment: " + comment + "\n" +
                            Signer::base64(release.signer.sign(signature + comment)) + "\n";
    CHECK(review(release.feed, release.envelope(body, old)) == Check::Invalid);
}

TEST(a_signed_feed_for_something_else_is_refused) {
    const auto with = [](const char* field, const std::string& json) { return review(Release(a_feed(), "0.2.0", content).with(field, json)); };
    CHECK(with("notes", in_quotes("Other notes.")) == Check::Available);
    for (const std::string& wrong : {in_quotes("savebridge"), in_quotes(""), std::string(), std::string("1")}) CHECK(with("product", wrong) == Check::Invalid);
    for (const std::string& wrong : {in_quotes("beta"), in_quotes("Stable"), std::string()}) CHECK(with("channel", wrong) == Check::Invalid);
    for (const std::string& wrong : {in_quotes("ps3"), in_quotes("vita"), std::string()}) CHECK(with("target", wrong) == Check::Invalid);
    for (const std::string& wrong : {in_quotes("psp-eboot-2"), in_quotes("psp-store-1"), std::string()}) CHECK(with("layout", wrong) == Check::Invalid);
    for (const std::string& wrong : {in_quotes(""), in_quotes(std::string(maxNotesBytes + 1, 'n')), std::string(), std::string("[]")})
        CHECK(with("notes", wrong) == Check::Invalid);
    for (const char* wrong : {"0", "-1", "\"5004\"", "5004.5", "16777217", "99999999999999999999", ""}) CHECK(with("size", wrong) == Check::Invalid);
    CHECK(with("signature", in_quotes("")) == Check::Invalid && with("signature", "") == Check::Invalid);
    CHECK(with("version", in_quotes("0.2.1")) == Check::Invalid);  // not that of the signature and the address
    for (const char* wrong : {"https://other.example.invalid/rommbridge/stable/0.2.0/RomMBridge-0.2.0-psp.pbp",
                              "http://updates.example.invalid/rommbridge/stable/0.2.0/RomMBridge-0.2.0-psp.pbp",
                              "https://updates.example.invalid/rommbridge/stable/0.2.0/other.pbp", ""})
        CHECK(with("url", in_quotes(wrong)) == Check::Invalid);
}

TEST(damaged_and_cut_feeds_are_refused) {
    const Release release(a_feed(), "0.2.0", content);
    const std::string whole = release.envelope();
    CHECK(review(release.feed, whole + "\n") == Check::Available);
    for (size_t end = 0; end < whole.size(); end += 13) CHECK(review(release.feed, whole.substr(0, end)) == Check::Invalid);
    for (size_t at = 0; at < whole.size(); at += 29) {
        std::string changed = whole;
        changed[at] = changed[at] == 'A' ? 'B' : 'A';
        // Only minisign's first line isn't signed, and nothing reads it.
        Offer offer, right;
        review(release.feed, whole, right);
        CHECK(review(release.feed, changed, offer) == Check::Invalid || offer == right);
    }
    for (const char* wrong : {"[]", "null", "{}", "<html></html>", "{\"signed\":{},\"signature\":\"\"}"}) CHECK(review(release.feed, wrong) == Check::Invalid);
    CHECK(review(release.feed, whole + std::string(maxFeedBytes, ' ')) == Check::Invalid);
}

TEST(a_wrong_setting_takes_nothing) {
    const auto with = [](auto change) {
        Feed feed = a_feed();
        change(feed);
        return review(Release(feed, "0.2.0", content));
    };
    CHECK(with([](Feed&) {}) == Check::Available);
    CHECK(with([](Feed& feed) { feed.base = "http://updates.example.invalid"; }) == Check::Invalid);
    CHECK(with([](Feed& feed) { feed.base += "?a"; }) == Check::Invalid);
    CHECK(with([](Feed& feed) { feed.base = "https://name@updates.example.invalid"; }) == Check::Invalid);
    CHECK(with([](Feed& feed) { feed.channel = "nightly"; }) == Check::Invalid);
    CHECK(!Feed{}.on() && a_feed().on());
}

TEST(a_changed_or_cut_file_is_refused) {
    const Release release(a_feed(), "0.2.0", content);
    Offer offer;
    CHECK(review(release.feed, release.envelope(), offer) == Check::Available);
    CHECK(package(content).is(release.feed, offer) && package(content).size() == content.size());
    CHECK(!package(content.substr(1)).is(release.feed, offer) && !package(content.substr(0, content.size() - 1)).is(release.feed, offer));
    CHECK(!package(content + "x").is(release.feed, offer) && !package("").is(release.feed, offer));
    std::string changed = content;
    changed[2000] ^= 1;
    CHECK(!package(changed).is(release.feed, offer) && package(changed).digest() != package(content).digest());
    // The file of another version, which the same key signed.
    offer.signature = Signer::base64(release.signer.minisig(content, "0.1.9"));
    CHECK(!package(content).is(release.feed, offer));
    // Asking changes nothing.
    Package twice = package(content.substr(0, 1000));
    (void)twice.digest();
    twice.add(content.data() + 1000, content.size() - 1000);
    CHECK(twice.digest() == package(content).digest());
}

TEST(a_ps3_needs_its_package) {
    Feed feed = a_feed();
    feed.target = Target::Ps3;
    feed.installedPackage = "00.01";
    const auto with = [&](const char* field, const std::string& json) { return review(Release(feed, "0.2.0", content).with(field, json)); };
    CHECK(with("layout", "") == Check::Available);
    CHECK(Release(feed, "0.2.0", content).body().find("RomMBridge-0.2.0-ps3.pkg") != std::string::npos);
    CHECK(with("titleId", in_quotes("RMBR00002")) == Check::Invalid && with("titleId", "") == Check::Invalid);
    // The console takes only a package with a higher version.
    for (const char* wrong : {"00.01", "00.00", "0.02", "aa.bb", ""}) CHECK(with("packageVersion", in_quotes(wrong)) == Check::Invalid);
    CHECK(with("size", "134217729") == Check::Invalid && with("size", "134217728") == Check::Available);
    feed.installedPackage = "";
    CHECK(with("layout", "") == Check::Invalid);
}

TEST_MAIN
