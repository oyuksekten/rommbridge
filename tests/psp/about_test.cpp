// "About" of a game: descriptions as plain text, what is asked of the server, and what is kept. All texts are made up.
#include "../../core/source/about.hpp"
#include "../../core/source/saved_lists.hpp"
#include "../../core/source/text.hpp"
#include "../check.hpp"
#include "../memory_files.hpp"
#include "../short_memory.hpp"

#include <cstdio>

using rb::Api;
using rb::plain_text;
using rb::RomAbout;
using rb::SavedLists;

namespace {

const std::string home = "https://romm.example.com:443", other = "https://other.example.com:443", folder = "/drive/lists";
const RomAbout full = {"1998", "Puzzle, Racing", "1-4", "Lantern Works", "One line.\n\nAnother."};

bool gives(std::string_view text, std::string_view expected) {
    const std::string found = plain_text(text);
    if (found != expected) std::printf("  \"%s\"\n", found.c_str());
    return found == expected;
}
bool is_valid(const std::string& text) {
    std::string lines = text;
    std::ranges::replace(lines, '\n', ' ');
    return rb::clean(lines) == lines;
}

struct Canned final : rb::Http {
    rb::Net net = rb::Net::Ok;
    rb::Reply reply;
    rb::Request asked;
    explicit Canned(std::string body, long status = 200) : reply{status, std::move(body)} {}
    rb::Net send(const rb::Request& request, rb::Reply& out) override {
        const ShortMemory::Enough enough;
        asked = request;
        out = reply;
        if (out.body.size() > request.maxBytes) return rb::Net::TooLarge;
        return net;
    }
    rb::FetchEnd fetch(const rb::Fetch&, const rb::Sink&) override { return rb::FetchEnd::Offline; }
};
rb::Rom a_game(int id, const std::string& file = "Game.iso", const std::string& console = "psp") {
    return {.id = id, .name = "", .platformSlug = console, .cover = "", .files = {}, .fsName = file};
}
struct Answer {
    Api api;
    bool gone = false;
    RomAbout about = {};
};
Answer ask(Canned& http, int id = 7) {
    Answer answer{};
    answer.api = rb::Romm(http, {home, "rmm_made-up", "device-7", std::string(32, 'a'), 41}).about(a_game(id), answer.about, answer.gone);
    return answer;
}
Answer ask(const std::string& body, int id = 7) {
    Canned http(body);
    return ask(http, id);
}
std::string game(const std::string& summary, const std::string& facts = "{}") {
    return R"({"items":[{"id":7,"platform_slug":"psp","summary":)" + summary + R"(,"metadatum":)" + facts + R"(}],"total":1})";
}

}  // namespace

TEST(plain_text_stays) {
    for (const char* text : {"", "A game.", "One.\nTwo.", "One.\n\nTwo.", "2 * 3 * 4 = 24", "snake_case_name and __init", "I <3 cats & dogs", "a < b > c", "Tom & Jerry;",
                             "C# and F#", "#1 in 1998", "[sic] (really)", "5 ~ 6", "Güneş Işığı – “Çığ”", "- one\n- two", "1. one\n2. two", "*", "**", "a * b*", "\\o/", "<Name> asks",
                             "It costs 5* or 6*"})
        CHECK(gives(text, text));
}
TEST(spaces_and_lines) {
    CHECK(gives("\r\n\n  One  two\t three \r\n\r\n\r\n\n Four.\rFive.\n\n", "One two three\n\nFour.\nFive."));
    CHECK(gives("a\xc2\xa0" "b\xe2\x80\x8b" "c\xef\xbb\xbf" "d\xe2\x80\xae" "e\xc2\xad" "f\xe3\x80\x80g", "a bcdef g"));
    CHECK(gives(std::string_view("a\0b\x1b[c", 6), "a b [c"));
}
TEST(markdown) {
    CHECK(gives("# Title #\nText\n\n## Part two\n***\nMore", "Title\nText\n\nPart two\n\nMore"));
    CHECK(gives("**Bold**, *thin*, __bold__, _thin_, ***both***, ~~gone~~ and `code`.", "Bold, thin, bold, thin, both, gone and code."));
    CHECK(gives("**bold *and* more**", "bold and more"));
    CHECK(gives("See [the page](https://example.com/a_(b)) and ![a picture](x.png).", "See the page and a picture."));
    CHECK(gives("[*thin*](x)", "thin"));
    CHECK(gives("* one\n+ two\n- three\n  * four", "- one\n- two\n- three\n- four"));
    CHECK(gives("> said\n> > again\n>", "said\nagain"));
    CHECK(gives("```cpp\nint a;\n```", "int a;"));
    CHECK(gives("\\*not thin\\* and \\# and \\_", "*not thin* and # and _"));
    CHECK(gives("[open", "[open"));
    CHECK(gives("[open](never", "[open](never"));
    CHECK(gives("[a [b](x) c", "[a b c") && gives("[a [b](x) c](y (z)) d", "a b c d") && gives(") [a](x) ]", ") a ]") && gives("[a](x [b](y)", "[a](x b"));
    CHECK(gives("[a\\]](x)", "a]") && gives("[[[[a](b)", "[[[a"));
}
TEST(html) {
    CHECK(gives("<p>One.</p><p>Two<br>three<br/>four.</p>", "One.\n\nTwo\nthree\nfour."));
    CHECK(gives("<b>Bold</b> <I class=\"x\">thin</I> <a href='https://example.com'>link</a>", "Bold thin link"));
    CHECK(gives("Text<ul><li>one</li><li>two</li></ul>end", "Text\n\n- one\n- two\n\nend"));
    CHECK(gives("a<!-- hidden -->b<script>alert('x')</script>c<style>p{}</style>d", "abcd"));
    CHECK(gives("Tom &amp; Jerry &lt;3 &quot;x&quot; &#39;y&#39; &#x2014; &eacute; &nbsp;z", "Tom & Jerry <3 \"x\" 'y' — é z"));
    CHECK(gives("&unknown; &#0; &#xD800; &#1114112; &#; &#x; &;", "&unknown; &#0; &#xD800; &#1114112; &#; &#x; &;"));
    CHECK(gives("<b", "<b"));
    CHECK(gives("<!-- never closed", "<!-- never closed"));
    // What comes out of a reference is no tag.
    CHECK(gives("&lt;b&gt;", "<b>"));
    // Quotes, also with their end missing.
    CHECK(gives("<a title=\"1 > 0\">Play</a> <a title = '>' href='x'>on</a>", "Play on"));
    CHECK(gives("<a title=\"1>Play</a>", "Play") && gives("<b it's>Play</b>", "Play") && gives("<a x=>Play", "Play"));
}
TEST(bad_letters) {
    const std::string found = plain_text("a\xff" "b\xc3");
    CHECK(is_valid(found) && found.starts_with("a") && found.contains('b'));
    CHECK(gives("日本 🎮", "日本 🎮"));
}

TEST(a_cut_is_between_characters) {
    CHECK(rb::cut("abc", 3) == "abc" && rb::cut("abc", 2) == "ab" && rb::cut("aé", 2) == "a" && rb::cut("é", 1).empty() && rb::cut("a🎮", 4) == "a");
}
TEST(long_descriptions) {
    std::string words;
    while (words.size() < 100'000) words += "Çığ yolu – 日本 🎮 word ";
    for (size_t more = 0; more < 8; ++more) {
        const std::string found = plain_text(std::string(more, 'x') + words);
        CHECK(is_valid(found) && found.ends_with("…") && found.size() <= rb::mostAboutText + 3 && found.size() > rb::mostAboutText - 60);
    }
    // One word, and one that ends exactly at the limit.
    const std::string one = plain_text(std::string(100'000, 'x'));
    CHECK(one.size() == rb::mostAboutText + 3);
    CHECK(gives(std::string(rb::mostAboutText, 'x'), std::string(rb::mostAboutText, 'x')));
    // Only markup within what is looked at, so the rest is only told of.
    CHECK(plain_text(std::string(100'000, ' ') + "x").empty());
}
// Nothing that somebody writes there takes long.
TEST(hostile_texts_end_soon) {
    for (const char* piece : {"<", "<!--", "<b ", "&", "&#", "[", "[](", "![", "*", "* a", "*a ", "**a ", "_a", "`", "`a ", "\\", "~~a ", "#", "> ", "<script>", "\n", "[a]("}) {
        std::string text;
        while (text.size() < 100'000) text += piece;
        CHECK(is_valid(plain_text(text)));
    }
}

TEST(years) {
    CHECK(rb::year_text(0).empty());
    CHECK(rb::year_text(915148800000) == "1999" && rb::year_text(915148799999) == "1998");
    CHECK(rb::year_text(-1) == "1969" && rb::year_text(-86400001) == "1969" && rb::year_text(1) == "1970");
    for (const int64_t wrong : {INT64_MAX, INT64_MIN, int64_t{99999999999999}, int64_t{-99999999999999}}) CHECK(rb::year_text(wrong).empty());
}
TEST(names) {
    CHECK(rb::names_text({}).empty() && rb::names_text({"", " "}).empty());
    CHECK(rb::names_text({"Puzzle", " Racing ", "Puzzle", "<b>x</b>"}).starts_with("Puzzle, Racing, "));
    CHECK(rb::names_text({std::string(5000, 'x'), "Puzzle"}) == "Puzzle");
    CHECK(rb::names_text({"<b>Lantern</b> &amp; Sons", "One<br>Two", "Lantern & Sons"}) == "Lantern & Sons, One Two");
    const std::string sixty(60, 'a'), more(60, 'b'), third(60, 'c'), fourth(60, 'd');
    CHECK(rb::names_text({sixty, more, third, fourth}) == sixty + ", " + more + ", " + third);
}

TEST(what_the_server_is_asked) {
    Canned http(game(R"("A **fine** game.")", R"({"genres":["Puzzle","Racing"],"companies":["Lantern Works"],"player_count":"1-4","first_release_date":915148800000})"));
    const Answer answer = ask(http);
    CHECK(answer.api == Api::Ok && !answer.gone && answer.about == RomAbout({"1999", "Puzzle, Racing", "1-4", "Lantern Works", "A fine game."}));
    CHECK(http.asked.url.starts_with(home + "/api/roms?") && http.asked.url.ends_with("&rom_ids=7") && http.asked.url.contains("with_files=false"));
    CHECK(http.asked.maxBytes <= 512 << 10);
}
TEST(games_without_metadata) {
    for (const std::string& body : {game("null", "null"), game("null"), game("\"\"", R"({"genres":[],"companies":null,"player_count":null,"first_release_date":null})"),
                                    game("5", R"({"genres":"x","companies":[1,null,{}],"player_count":4,"first_release_date":"x"})"),
                                    std::string(R"({"items":[{"id":7,"platform_slug":"psp"}]})")}) {
        const Answer answer = ask(body);
        CHECK(answer.api == Api::Ok && !answer.gone && !answer.about.any());
    }
}
TEST(other_answers) {
    CHECK(ask(R"({"items":[]})").gone && ask(R"({"items":[]})").api == Api::Ok);
    for (const char* body : {"", "x", "[]", "{}", R"({"items":5})", R"({"items":[{"id":8,"platform_slug":"psp"}]})", R"({"items":[{"id":7}]})", R"({"items":[{"id":7,"platform_slug":"snes"}]})",
                             R"({"items":[{"id":7,"platform_slug":"psp"},{"id":7,"platform_slug":"psp"}]})", R"({"items":[5]})", "<html>"}) {
        const Answer answer = ask(body);
        CHECK(answer.api == Api::BadReply && !answer.gone && !answer.about.any());
    }
    Canned out("", 401), busy("", 503), away("");
    away.net = rb::Net::Offline;
    CHECK(ask(out).api == Api::SignedOut && ask(busy).api == Api::Busy && ask(away).api == Api::Offline);
}
TEST(a_description_of_100_kb) {
    const Answer answer = ask(game("\"" + std::string(100'000, 'x') + "\""));
    CHECK(answer.api == Api::Ok && answer.about.text.size() == rb::mostAboutText + 3);
    CHECK(ask(game("\"" + std::string(600'000, 'x') + "\"")).api == Api::BadReply);
}
TEST(short_of_memory_for_an_answer) {
    Canned http(game("\"" + std::string(100'000, 'x') + "\"", R"({"genres":["A genre with a long name"]})"));
    for (int good = 0;; ++good) {
        CHECK(good < 500);
        Answer answer{};
        const rb::Rom rom = a_game(7);
        rb::Romm romm(http, {home, "rmm_made-up", "device-7", std::string(32, 'a'), 41});
        {
            const ShortMemory memory(good);
            answer.api = romm.about(rom, answer.about, answer.gone);
        }
        if (!ShortMemory::failed()) {
            CHECK(answer.api == Api::Ok && answer.about.any());
            break;
        }
        // All or nothing: only making the finished text's memory smaller can fail without a loss.
        CHECK(answer.api == Api::Ok ? answer.about.text.size() == rb::mostAboutText + 3 && !answer.about.genres.empty() : !answer.about.any());
    }
}

TEST(records) {
    const rb::Rom seven = a_game(7);
    CHECK(rb::unpack_about(seven, rb::pack_about(seven, full)) == full && rb::unpack_about(seven, rb::pack_about(seven, {})) == RomAbout{});
    const std::string data = rb::pack_about(seven, full);
    for (size_t size = 0; size < data.size(); ++size) CHECK(!rb::unpack_about(seven, data.substr(0, size)));
    CHECK(!rb::unpack_about(seven, data + "x") && !rb::unpack_about(seven, "\x01" + data.substr(1)));
    RomAbout most = full;
    most.text = plain_text(std::string(100'000, 'x'));
    CHECK(rb::unpack_about(seven, rb::pack_about(seven, most)) == most);
}

namespace {
struct Kept {
    MemoryFiles files;
    uint64_t clock = 1000;
    std::unique_ptr<SavedLists> lists;
    int written = 0;
    Kept() {
        files.before = [this](std::string_view call, const std::string&) { written += call == "write_atomic" || call == "append"; };
        start();
    }
    void start() { lists = std::make_unique<SavedLists>(files, folder, [this] { return clock; }); }
    std::optional<RomAbout> about(int game, const std::string& origin = home) {
        RomAbout found;
        return lists->about(origin, a_game(game), found) ? std::optional(found) : std::nullopt;
    }
};
}  // namespace

TEST(what_is_kept_comes_back) {
    Kept kept;
    CHECK(!kept.about(7));
    CHECK(kept.lists->save_about(home, a_game(7), full) == SavedLists::Result::Ok);
    RomAbout second = full;
    second.text = "Other.";
    CHECK(kept.lists->save_about(home, a_game(8), second) == SavedLists::Result::Ok);
    CHECK(kept.lists->save_about(home, a_game(7), second) == SavedLists::Result::Ok);
    kept.start();
    CHECK(kept.about(7) == second && kept.about(8) == second && !kept.about(9) && !kept.about(7, other));
    for (const auto& [path, content] : kept.files.files) CHECK(!path.contains("example") && !content.data.contains("example"));
    CHECK(kept.lists->remove_server(home, [] { return true; }) && !kept.about(7));
}
// A server can give a number again.
TEST(a_copy_is_of_one_game) {
    Kept kept;
    CHECK(kept.lists->save_about(home, a_game(7), full) == SavedLists::Result::Ok);
    RomAbout found;
    CHECK(!kept.lists->about(home, a_game(7, "Other.iso"), found) && !kept.lists->about(home, a_game(7, "Game.iso", "snes"), found) && found == RomAbout{});
    CHECK(kept.lists->save_about(home, a_game(7, "Other.iso"), {.year = "2001"}) == SavedLists::Result::Ok);
    CHECK(!kept.about(7) && kept.lists->about(home, a_game(7, "Other.iso"), found) && found.year == "2001");
}
TEST(nothing_is_written_for_nothing) {
    Kept kept;
    const int before = kept.written;
    CHECK(kept.lists->save_about(home, a_game(7), {}) == SavedLists::Result::Ok && kept.written == before && kept.files.files.empty());
    CHECK(kept.lists->save_about(home, a_game(7), full) == SavedLists::Result::Ok);
    const int once = kept.written;
    CHECK(kept.lists->save_about(home, a_game(7), full) == SavedLists::Result::Ok && kept.written == once);
    // The player took it out of RomM.
    CHECK(kept.lists->save_about(home, a_game(7), {}) == SavedLists::Result::Ok);
    kept.start();
    CHECK(kept.about(7) == RomAbout{});
}
TEST(a_damaged_record_is_none) {
    Kept kept;
    CHECK(kept.lists->save_about(home, a_game(7), full) == SavedLists::Result::Ok);
    const auto saved = kept.files.files;
    for (const auto& [path, content] : saved)
        for (size_t at = 0; at < content.data.size(); at += 7) {
            kept.files.files = saved;
            kept.files.files[path].data[at] ^= 0x55;
            kept.start();
            const std::optional<RomAbout> found = kept.about(7);
            CHECK(!found || *found == full);
        }
}

TEST_MAIN
