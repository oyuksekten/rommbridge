#pragma once
#include "rb/console.hpp"
#include "rb/cover_counts.hpp"
#include "rb/files.hpp"
#include "rb/http.hpp"
#include "rb/play.hpp"
#include "rb/play_ps3.hpp"
#include "rb/updates.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rb {

// Select is Square, Search is Triangle, Downloads is Start, Previous and Next (a page, or 5 rows of a list) are L1 and R1,
// PreviousLetter and NextLetter are L2 and R2, ChangeView is the Select button, Sort is R3. View::keys says what each one
// does now. Without a menu, so on a PSP: L and R are PreviousTab and NextTab where View::keys has NextTab, else Previous and
// Next. Left and Right go to another letter in a library.
enum class Key { Up, Down, Left, Right, Ok, Back, Select, Search, Downloads, Previous, Next, PreviousLetter, NextLetter,
                 ChangeView, Sort, PreviousTab, NextTab };

enum class Tick { None, Off, On };
// The cursor is never on a Heading or Fact. Tile: a small button, only on a game's page on a PSP, where all of them stand beside each
// other. Left and Right go from one to the next.
enum class RowKind { Plain, Heading, Fact, Button, Tile };
enum class RowIcon { None, Play, Download, Delete, List, Star, Info, Stack };  // of a Button or Tile, only on a PSP
enum class Tone { Plain, Good, Warning };  // for the colour of a row's text; of its note or `before` when it has one
// One file of a download, such as "Main.pkg" and "7.8 GB, checking, 45%".
struct FileLine {
    std::string name, detail;
    bool operator==(const FileLine&) const = default;
};
// What a download is doing now, such as "Downloading, file 1 of 2" and "2.9 of 7.0 GB, 7.9 MB/s".
struct JobStep {
    std::string text = {}, detail = {};
    int percent = -1;
    std::string file = {}, then = {};  // then: such as "Then: 1 more file, check"; empty in the last step
    bool operator==(const JobStep&) const = default;
};
struct Row {
    std::string text, detail = {};  // detail: such as a size, or "43%, 7.5 MB/s, 12 min left"
    std::string before = {};        // goes in front of the detail; only this is shortened when they don't fit on one line
    bool steady = false;            // the detail changes all the time, so it always has one line
    std::string note = {};          // a second line, such as how to start a finished game
    RowKind kind = RowKind::Plain;
    Tick tick = Tick::None;  // a box in front of it
    int percent = -1;        // for a progress bar; -1 without one
    std::string cover = {};  // as in Cell; only in Downloads
    bool coverReady = false;
    std::vector<FileLine> files = {};  // only of the chosen download, when it has several
    Tone tone = Tone::Plain;           // only on a PSP, and in what asks before files are deleted
    bool opens = false;                // it has an arrow at its right, as it opens a page. Only on a PSP
    RowIcon icon = RowIcon::None;
    // Only of a download on its way, and only on the PS3: percent is then of all of it, with its bar above the step's, and
    // detail is the time that is left, or empty. Its text is empty for all others, which have at most one bar.
    JobStep step = {};
    bool operator==(const Row&) const = default;
};
inline bool takes_cursor(const Row& row) { return row.kind != RowKind::Heading && row.kind != RowKind::Fact; }
#ifdef RB_PSP
inline constexpr char notInRommText[] = "Not in RomM";  // Cell::state of such a game
inline constexpr int surpriseId = INT32_MIN;            // Cell::id of the row "Surprise me", which is no game
#endif
struct Cell {
    int id = 0;  // the game's id in RomM
    std::string name = {}, size = {};
    std::string cover = {};   // for App::cover; empty when the game has none. Another picture has another one
    bool coverReady = false;  // App::cover has it now
    bool onThisPs3 = false;
    bool selected = false;  // chosen for the next batch
    std::string console = {};  // only in a search over all consoles
    std::string state = {};    // only in a list: item_state of its download, "On this PS3", or that it can't be downloaded
    bool inDownloads = false;  // state is that of its download
    bool loaded = true;        // false: the game isn't known yet, and all else here is empty
    std::string time = {};     // how long the download takes, such as "about 25 min"; only on a PSP
    bool favourite = false;    // of the player on this PSP; only there
    bool operator==(const Cell&) const = default;
};
struct Tile {
    std::string name, detail;  // detail: such as "2 games"
    std::string icon = {};     // for App::icon; empty when there is none to wait for
    bool iconReady = false;    // App::icon has it now
    bool usable = true;        // false: the app can't download for this console
    RowIcon symbol = RowIcon::None;  // of a tile that isn't a console's, only on a PSP
    std::string cover = {};          // the same: for App::cover, in place of the symbol once that is there
    bool coverReady = false;
    std::string program = {};  // that plays its games, such as "RetroArch"; empty when the console does it itself. Only on the PS3
    bool operator==(const Tile&) const = default;
};
struct MenuItem {
    std::string text;
    int badge = 0;  // no badge for 0
    bool operator==(const MenuItem&) const = default;
};
struct Keyboard {
    std::string title, text;  // text: what is already filled in
    bool operator==(const Keyboard&) const = default;
};
// How the page is laid out. Card: a panel over the page in View::under, with a title, rows and keys. Room: the games or files
// that may be deleted to make room. Text: lines to read, only on a PSP. A row with a detail is a fact, and there is no cursor.
enum class Kind { Rows, Pairing, Home, Library, Game, Downloads, Card, Room, Text };
// How much is ticked of what a download still needs, such as "6.1 GB ticked" and "Enough space". enough: that is certain. With
// 100 percent and without enough, the sizes are only estimated.
struct SpaceBar {
    std::string ticked, state;
    int percent = 0;
    bool enough = false;
    bool operator==(const SpaceBar&) const = default;
};
// Whether the player's server answered the last request.
enum class Connection { Unknown, Good, Lost };

// All there is to draw. It holds only what fits on the screen, and never the token or the device code. Only a game's page on a PSP can
// have more rows: the shell draws those around the cursor that fit.
struct View {
    Kind kind = Kind::Rows;
    std::vector<MenuItem> menu;  // empty: no menu, and the page has the whole width
    int place = -1;              // the menu's current item
    bool inMenu = false;         // the arrows move in the menu, so draw no cursor in the page
    std::string who;             // below the menu
    Connection connection = Connection::Unknown;  // for the dot beside it; only on the PS3
    std::string title;
    std::string detail;  // at the right end of the title's line, such as "48 games"
    // A list, a grid of games or consoles, or on a game's own page a list and one cell, that game.
    std::vector<Row> rows;
    std::vector<Cell> cells;
    std::vector<Tile> tiles;
    std::vector<Tile> shelf;   // buttons above the consoles, only on the PS3
    int shelfCursor = -1;      // the chosen one of them; then no tile is
    bool asList = false;       // the games are to be drawn as a list
    int cursor = -1;           // index in rows, or without rows in cells or tiles; -1 without any
    int first = 0, total = 0;  // the place of rows[0], cells[0] or tiles[0] in the whole list, and the length of that
    std::string letters;       // those that have games, such as "#ABDZ"; empty: draw none
    char letter = 0;           // the cursor's
    bool fromZ = false;        // the games go from Z to A, and so do all letters beside them
    std::string message;       // may be long
    bool waiting = false;      // the message says what this screen is waiting for, so show that it goes on
    std::string bar;           // the line at the bottom
    std::string qr;            // the text for a QR code; empty without one
    int answers = 0;           // so many of the last rows are a question's answers, to be shown together; only on the PS3
    std::optional<SpaceBar> space;  // below the rows of the page Room, only on the PS3
    // What they do now, except the arrows. Next and NextLetter stand for the way back too.
    std::vector<std::pair<Key, std::string>> keys;
    // While it is there, show the on-screen keyboard. Answer with App::text or App::cancel_text.
    std::optional<Keyboard> keyboard;
    std::vector<View> under;  // only of a Card, and always one: the page below it, whose keys do nothing now
    bool warns = false;        // the message is about something that keeps the app from going on; only on a PSP
    bool working = false;      // there is something to download that isn't paused, on any page; only on a PSP
    bool asks = false;         // a question: its message, what it is about, and at the end two buttons; only on a PSP
    bool operator==(const View&) const = default;
};

#ifdef RB_PSP
// A text in lines, as they fit on a page of Kind::Text. fact: it stands behind the name of a fact. At most so many, and then the last one
// ends with an ellipsis.
using TextLines = std::function<std::vector<std::string>(std::string_view text, bool fact, size_t most)>;
#endif

// What App needs from the console.
struct Outside {
    Files& files;  // used by all three threads at the same time
    // Called three times by the constructor: one for each thread, in the order of Worker.
    std::function<std::unique_ptr<Http>()> http;
    std::function<uint64_t()> seconds;            // the system time, called by any thread
    std::function<void(int seconds)> wait;        // sleeps; called by the Downloads thread, always with 1
    std::array<uint8_t, 16> random;               // from the system's random number source, see install_id
    // For the log, called by the Downloads thread; see Unpacking in queue.hpp. On a PSP the other two
    // call it too, at any time. It may be empty.
    std::function<void(const char* what, long long value)> log = {};
    // Makes a small PNG of a cover for ps3gba, called by the Covers thread. Empty when the file can't be read. Without it
    // ps3gba gets no covers.
    std::function<std::string(std::string_view file)> smallCover = {};
    // Only on a PSP, for the row "Wi-Fi connection" in Settings, which is left out without the second one. Both are called by
    // the main thread, have to return at once and may not call App. networkName: of the one in use, for each View of
    // Settings. chooseNetwork: the player wants another one, so open the PSP's own window after App::key has returned.
    std::function<std::string()> networkName = {};
    std::function<void()> chooseNetwork = {};
    // Counts the covers from the server, on the Covers thread. It has to live as long as App.
    CoverCounts* covers = nullptr;
    // Only on a PSP: makes a cover from the server as small as it is drawn, in the form that is saved. Called by the Covers thread.
    // Empty when it can't be shown. later: the memory was too short, so another try can work. Only with it covers are saved on the drive, and
    // Settings has the page about them.
    std::function<std::string(const std::string& file, bool& later)> packCover = {};
    // From that form to the one that App::cover gives. Called by the Covers and the Jobs thread. Empty when it is no such cover.
    // later: as above. Without it both forms are the same.
    std::function<std::string(const std::string& saved, bool& later)> unpackCover = {};
    // Only on a PSP and for the log: the free bytes. Called by any thread.
    std::function<uint64_t()> freeMemory = {};
    // The console can start a game in place of this app, see App::take_start: a PSP with custom firmware, and a PS3. Without it no page
    // has "Play".
    bool startsGames = false;
    // Whether the custom firmware is known to give programs no extra memory. Called by the main or the Jobs thread, one at a time.
    std::function<bool()> extraMemoryOff = {};
    // Only on a PSP: from now on the lookups of names that the calling thread makes end once this is true; null: no longer. Called by
    // the Jobs thread around its requests. It may not throw.
    std::function<void(const std::atomic<bool>*)> lookupsEnd = {};
#ifdef RB_PSP
    // Of the app itself. Without its setting there is nothing about updates, and no server is asked.
    Updates updates = {};
    // Called by the main thread. Without it no game has "About".
    TextLines textLines = {};
#endif
};

// Jobs asks the server, reads the JSON and looks at the drive. Covers fetches pictures, and saves those
// for ps3gba. Downloads runs the queue. On a PSP Covers also saves covers, reads and unpacks them, and Jobs reads
// and unpacks them only while Covers waits for the server. Covers deletes those of an older version of the app
// and asks for the lists of games when all covers or all game lists are downloaded.
enum class Worker { Jobs, Covers, Downloads };

// The app without drawing: keys go in and a View comes out.
//
// The main thread calls key, text and tick, and draws view(). None of them waits for the network or the drive. App
// starts no threads: the shell makes one for each Worker, which calls work(worker) again and again. After stop
// it calls work until that returns false, and ends. Destroy App after those threads have ended.
class App {
public:
    // Reads the account and the queue from the drive.
    explicit App(Outside);
    ~App();

    // repeated: the key is still held down since an earlier call. Then only the keys that move the cursor, page or change the
    // tab do something, and the cursor stops at the safe answer of a question.
    void key(Key, bool repeated = false);
    // The answers to View::keyboard. Without one they do nothing: App can have gone on to another screen meanwhile.
    void text(std::string);
    void cancel_text();
    // Call it for each frame, or at least once a second.
    void tick();
    View view() const;

    // The picture file for Cell::cover, a PNG or WebP; empty when it isn't here now. For any thread.
    std::string cover(const std::string& cover) const;
    // The same for Tile::icon. Always a PNG.
    std::string icon(const std::string& icon) const;

    // Call it once each time the PS3's network works again: a download waiting to reach the server goes on at once.
    void network_back();

    // Stops the queue safely, for a low battery or before the PSP sleeps. why is shown on Downloads, such as "Battery is low.
    // Connect the charger."; "" lets the queue go on. What the player changes in the queue meanwhile is saved only after that.
    void hold(std::string why);
    // The queue has stopped and what has arrived is saved. False when hold wasn't called, or was ended.
    bool holding() const;
    // Something was downloaded or tried since the start, nothing is left to do, and Settings says that the PSP sleeps then. It
    // stays true after that, so sleep once each time it becomes true, and only when no key was pressed for a while.
    bool should_sleep() const;
    // Given to Queue::on_rejoin, so it is called by the Downloads thread. Call this before the first work(Worker::Downloads).
    void rejoin_with(std::function<void()>);
    // The game that the player wants to start in place of the app, once each time: end the app, and start it as the last step.
#ifdef RB_PSP
    std::optional<GameStart> take_start();
#else
    std::optional<Ps3Start> take_start();
#endif

    // Does one piece of work, which can take long. After false there was nothing left to do: wait before the next call, about
    // 0.1 seconds for Jobs and Covers, and 1 second for Downloads.
    bool work(Worker);
    // Ends the download in progress within 0.1 seconds, keeping what has arrived. A request to the server that Jobs or
    // Covers is waiting for ends by itself, at the latest after Http's own time limit.
    // The next work(Worker::Jobs) finishes a disconnect on this PS3, without telling the server, and writes a changed view
    // (Key::ChangeView), order (Key::Sort) or setting, so it must still be called.
    void stop();

private:
    class Work;
    std::unique_ptr<Work> work_;
};

}  // namespace rb
