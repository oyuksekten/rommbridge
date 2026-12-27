// What the two "Download all" know after a restart.
#include "check.hpp"
#include "memory_files.hpp"
#include "../core/source/walk_notes.hpp"

using rb::WalkNotes;

TEST(they_come_back) {
    WalkNotes notes;
    CHECK(rb::notes_from(rb::notes_text(notes)) == notes);
    notes.percent = 34;
    notes.perHour = 5640;
    notes.without = {{10, 12}, {2, 700}};
    CHECK(rb::notes_from(rb::notes_text(notes)) == notes);
    CHECK(notes.chose(10) && notes.chose(99));  // nobody has chosen, so it is for all, also for new ones
    notes.chosen = {10, 5};
    CHECK(rb::notes_from(rb::notes_text(notes)) == notes && notes.chose(5) && !notes.chose(99));
}

TEST(what_can_not_be_understood) {
    CHECK(rb::notes_from("") == WalkNotes());
    CHECK(rb::notes_from("percent\nwithout 5\nwithout x 5\nin an hour -3\n\nother things\n") == WalkNotes());
    const WalkNotes notes = rb::notes_from("percent 250\nlater 7\nwithout 3 4");
    CHECK(notes.percent == 99 && notes.without.size() == 1 && notes.without.at(3) == 4);
}

TEST(each_server_has_its_own) {
    const std::string one = rb::notes_path("data", "covers", "https://a.example:443"), other = rb::notes_path("data", "covers", "https://b.example:443");
    CHECK(one != other && one != rb::notes_path("data", "lists", "https://a.example:443"));
    CHECK(one.find("example") == one.npos && one.starts_with("data/all-covers-") && one.ends_with(".txt"));
}

TEST(from_the_drive) {
    MemoryFiles files;
    WalkNotes notes{7, 0, {}};
    CHECK(rb::load_notes(files, "data/all.txt", notes) && notes == WalkNotes());
    CHECK(files.write_atomic("data/all.txt", rb::notes_text({7, 0, {}})));
    CHECK(rb::load_notes(files, "data/all.txt", notes) && notes.percent == 7);
    CHECK(files.write_atomic("data/all.txt", std::string(100'000, 'x')));
    CHECK(rb::load_notes(files, "data/all.txt", notes) && notes == WalkNotes());
}

TEST_MAIN
