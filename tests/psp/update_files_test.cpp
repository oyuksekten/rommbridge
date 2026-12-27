// The files of an update on a real folder: whatever goes wrong at whichever call to the memory stick, one of the two programs starts,
// and data/ stays as it is.
#include "update_stick.hpp"

using Found = UpdateFiles::Found;

namespace {

const auto always = [] { return true; };
const auto nobody = [](int) {};

// As the app does it: the first step that fails ends it, and after swap it goes on.
UpdateEnd update(Stick& stick, const UpdateFiles::Go& go = always) {
    UpdateFiles files(*stick.files, *rb::update_place(*stick.files, appProgram));
    UpdateEnd end = files.load(stick.http, stick.release.feed, stick.offer, go, nobody);
    if (end == UpdateEnd::Done) end = files.keep_old(go, nobody);
    if (end == UpdateEnd::Done) end = files.swap(stick.offer);
    return end;
}
// The player starts what the menu has, until the app's own folder has a program that has started. Returns how often.
int start_until_right(Stick& stick) {
    for (int starts = 1; starts < 5; ++starts) {
        const auto program = stick.to_start();
        if (!program) return 0;
        const std::optional<UpdatePlace> place = rb::update_place(*stick.files, *program);
        if (!place || place->folder != appFolder || place->fromSpare != (*program == spareProgram)) return 0;
        UpdateFiles files(*stick.files, *place);
        if (place->fromSpare) (void)files.restore();
        else if (files.tidy()) return starts;
        stick.restart();
    }
    return 0;
}

}  // namespace

TEST(only_the_program_is_replaced) {
    Stick stick;
    std::vector<int> seen;
    UpdateFiles files(*stick.files, *rb::update_place(*stick.files, appProgram));
    CHECK(files.load(stick.http, stick.release.feed, stick.offer, always, [&](int percent) { seen.push_back(percent); }) == UpdateEnd::Done);
    CHECK(std::ranges::is_sorted(seen) && seen.back() == 100 && seen.size() == 16);
    CHECK(stick.disk.content(appProgram) == oldProgram && stick.disk.content(appProgram + ".new") == newProgram && !stick.disk.has(spareFolder));
    CHECK(files.keep_old(always, nobody) == UpdateEnd::Done && stick.disk.content(spareProgram) == oldProgram);
    CHECK(files.swap(stick.offer) == UpdateEnd::Done && stick.disk.content(appProgram) == newProgram);
    CHECK(stick.disk.content(spareProgram) == oldProgram && stick.data_is_untouched());
    // The next start.
    stick.restart();
    UpdateFiles after(*stick.files, *rb::update_place(*stick.files, appProgram));
    CHECK(after.restore() == Found::Program && after.tidy() && stick.clean() && stick.data_is_untouched());
    CHECK(stick.disk.content(appProgram) == newProgram && stick.http.fetches.size() == 1 && stick.http.fetches[0].bearer.empty());
}

TEST(places_of_the_app) {
    Stick stick;
    const auto place = [&](const std::string& program) { return rb::update_place(*stick.files, program); };
    CHECK(place(appProgram)->spare == spareFolder && !place(appProgram)->fromSpare);
    CHECK(place("ms0:/psp/game/rommbridge/eboot.pbp").has_value());
    CHECK(place("ms0:/PSP/GAME/CAT_Tools/App/EBOOT.PBP")->folder == "ms0:/PSP/GAME/CAT_Tools/App" && place("ef0:/PSP/GAME/App/EBOOT.PBP").has_value());
    for (const char* wrong : {"", "EBOOT.PBP", "ms0:/PSP/GAME/EBOOT.PBP", "ms0:/PSP/GAME/ROMMBRIDGE/BOOT.PBP", "host0:/EBOOT.PBP", "ms0:/ISO/X/EBOOT.PBP"})
        CHECK(!place(wrong));
    CHECK(place(spareProgram)->folder == appFolder && place(spareProgram)->fromSpare && place(spareProgram)->program() == appProgram);
    // Not an update's: without the app beside it, or with data of its own.
    CHECK(!place(gameMenu + "OTHER-SPARE/EBOOT.PBP"));
    stick.disk.put(spareFolder + "/data/account.txt", "own");
    CHECK(!place(spareProgram));
}

TEST(a_power_loss_at_each_call_leaves_a_program_that_starts) {
    int calls = 0;
    {
        Stick stick;
        CHECK(update(stick) == UpdateEnd::Done);
        calls = stick.disk.calls;
    }
    CHECK(calls > 60);
    int wrong = 0, fresh = 0, old = 0;
    for (int at = 1; at <= calls; ++at)
        for (const int variant : {0, 7, 11, 13, 14}) {
            Stick stick;
            lose_power(stick.disk, at, variant);
            const UpdateEnd end = update(stick);
            stick.restart();
            bool right = stick.names_are_right() && stick.to_start() && stick.data_is_untouched() && end != UpdateEnd::Done;
            const int starts = start_until_right(stick);
            right = right && starts > 0 && starts < 4 && stick.clean() && Stick::whole(stick.disk.content(appProgram)) && stick.data_is_untouched();
            ++(stick.disk.content(appProgram) == newProgram ? fresh : old);
            if (!right && ++wrong < 9) std::printf("  call %d, variant %d, end %d, starts %d\n", at, variant, static_cast<int>(end), starts);
        }
    CHECK(wrong == 0 && fresh > 5 && old > 100);
}

TEST(a_power_loss_at_each_call_of_the_repair_too) {
    // Where the first loss leaves the app's folder without a program: with the new one ready, and with nothing.
    for (const bool ready : {true, false}) {
        const auto broken = [&](Stick& stick) {
            stick.disk.put(spareProgram, oldProgram);
            std::filesystem::rename(stick.disk.real(appProgram), stick.disk.real(appProgram) + ".gone");
            std::filesystem::remove(stick.disk.real(appProgram) + ".gone");
            if (ready) stick.disk.put(appProgram + ".new", newProgram);
        };
        int calls = 0;
        {
            Stick stick;
            broken(stick);
            CHECK(start_until_right(stick) == 2);
            CHECK(stick.disk.content(appProgram) == (ready ? newProgram : oldProgram) && stick.clean());
            calls = stick.disk.calls;
        }
        int wrong = 0;
        for (int at = 1; at <= calls; ++at)
            for (const int variant : {0, 7, 11, 13, 14}) {
                Stick stick;
                broken(stick);
                lose_power(stick.disk, at, variant);
                const auto program = stick.to_start();
                UpdateFiles files(*stick.files, {appFolder, spareFolder, *program == spareProgram});
                if (files.restore() != Found::Unknown) UpdateFiles(*stick.files, {appFolder, spareFolder, false}).tidy();
                stick.restart();
                const bool right = stick.names_are_right() && stick.to_start() && start_until_right(stick) > 0 && stick.clean() && stick.data_is_untouched() &&
                                   Stick::whole(stick.disk.content(appProgram));
                if (!right && ++wrong < 5) std::printf("  ready %d, call %d, variant %d\n", ready, at, variant);
            }
        CHECK(wrong == 0 && calls > 10);
    }
}

TEST(each_call_that_fails_alone) {
    int calls = 0, wrong = 0, done = 0, stayed = 0;
    {
        Stick stick;
        CHECK(update(stick) == UpdateEnd::Done);
        calls = stick.disk.calls;
    }
    for (int at = 1; at <= calls; ++at) {
        Stick stick;
        stick.disk.failAt = at;
        UpdateEnd end = update(stick);
        const std::string there = stick.disk.content(appProgram);
        bool right = stick.names_are_right() && stick.to_start() && stick.data_is_untouched();
        // The app that still runs goes on.
        if (end == UpdateEnd::Unfinished) end = UpdateFiles(*stick.files, {appFolder, spareFolder, false}).finish();
        else right = right && there == (end == UpdateEnd::Done ? newProgram : oldProgram);
        right = right && end != UpdateEnd::Unfinished;
        ++(end == UpdateEnd::Done ? done : stayed);
        stick.restart();
        right = right && start_until_right(stick) == 1 && stick.clean() && stick.data_is_untouched();
        if (!right && ++wrong < 9) std::printf("  call %d, end %d\n", at, static_cast<int>(end));
    }
    CHECK(wrong == 0 && done > 3 && stayed > 20);
}

TEST(the_stick_is_out_at_each_call) {
    int calls = 0, wrong = 0;
    {
        Stick stick;
        CHECK(update(stick) == UpdateEnd::Done);
        calls = stick.disk.calls;
    }
    for (int at = 1; at <= calls; ++at)
        for (const bool missing : {false, true}) {
            Stick stick;
            lose_power(stick.disk, at, 0);  // for the app it is the same
            stick.disk.goneLooksMissing = missing;
            const UpdateEnd end = update(stick);
            UpdateFiles files(*stick.files, {appFolder, spareFolder, false});
            bool right = end != UpdateEnd::Done;
            // Another stick, with another app on it: nothing there changes.
            stick.disk.exchange("other");
            stick.disk.put(gameMenu + "GAME/EBOOT.PBP", "of others");
            const int before = stick.disk.synced;
            if (end == UpdateEnd::Unfinished) right = right && files.finish() == UpdateEnd::Unfinished;
            right = right && stick.disk.synced == before && !stick.disk.has(appFolder) && !stick.disk.has(spareFolder);
            stick.disk.exchange("own");
            right = right && stick.names_are_right() && stick.to_start();
            if (end == UpdateEnd::Unfinished) right = right && files.finish() == UpdateEnd::Done && stick.disk.content(appProgram) == newProgram;
            stick.restart();
            right = right && start_until_right(stick) == 1 && stick.clean() && stick.data_is_untouched();
            if (!right && ++wrong < 9) std::printf("  call %d, missing %d, end %d\n", at, missing, static_cast<int>(end));
        }
    CHECK(wrong == 0);
}

TEST(a_sleep_at_each_call) {
    int calls = 0, wrong = 0, done = 0;
    {
        Stick stick;
        CHECK(update(stick) == UpdateEnd::Done);
        calls = stick.disk.calls;
    }
    for (int at = 1; at <= calls; ++at)
        for (const bool sized : {false, true}) {
            Stick stick;
            stick.disk.before = [&](const char*) {
                if (stick.disk.calls + 1 == at) stick.disk.sleep(sized);
            };
            const UpdateEnd end = update(stick);
            stick.disk.before = {};
            const bool right = stick.names_are_right() && stick.disk.content(appProgram) == (end == UpdateEnd::Done ? newProgram : oldProgram) &&
                               start_until_right(stick) == 1 && stick.clean() && stick.data_is_untouched();
            done += end == UpdateEnd::Done;
            if (!right && ++wrong < 9) std::printf("  call %d, sized %d, end %d\n", at, sized, static_cast<int>(end));
        }
    CHECK(wrong == 0 && done > 50);
}

TEST(stopping_at_each_moment_changes_nothing) {
    int asked = 0;
    {
        Stick stick;
        CHECK(update(stick, [&] { return ++asked > 0; }) == UpdateEnd::Done);
    }
    CHECK(asked > 20);
    for (int at = 1; at < asked; ++at) {
        Stick stick;
        int now = 0;
        CHECK(update(stick, [&] { return ++now < at; }) == UpdateEnd::Stopped);
        CHECK(stick.disk.content(appProgram) == oldProgram && !stick.disk.has(spareProgram) && stick.data_is_untouched());
        // And the next try works.
        CHECK(update(stick) == UpdateEnd::Done && stick.disk.content(appProgram) == newProgram);
    }
}

TEST(what_the_server_sends_wrongly_is_refused) {
    const auto end_with = [](auto change) {
        Stick stick;
        change(stick);
        const UpdateEnd end = update(stick);
        CHECK(stick.clean() && stick.disk.content(appProgram) == oldProgram && stick.data_is_untouched());
        return end;
    };
    const auto ends = [&](FetchEnd how) { return end_with([&](Stick& stick) { stick.http.next = {how}; }); };
    CHECK(ends(FetchEnd::Offline) == UpdateEnd::Offline && ends(FetchEnd::ServerBusy) == UpdateEnd::Offline);
    CHECK(ends(FetchEnd::BadCertificate) == UpdateEnd::BadCertificate);
    for (const FetchEnd how : {FetchEnd::Redirected, FetchEnd::Missing, FetchEnd::Unauthorized, FetchEnd::Changed}) CHECK(ends(how) == UpdateEnd::BadReply);
    CHECK(end_with([](Stick& stick) { stick.http.dropAfter = 40'000; }) == UpdateEnd::Offline);
    CHECK(end_with([](Stick& stick) { stick.http.served[stick.offer.url].content[60'000] ^= 1; }) == UpdateEnd::BadReply);
    CHECK(end_with([](Stick& stick) { stick.http.served[stick.offer.url].content.pop_back(); }) == UpdateEnd::BadReply);
    CHECK(end_with([](Stick& stick) { stick.offer.signature = Signer::base64(Signer(2).minisig(newProgram, "0.2.0")); }) == UpdateEnd::BadReply);
    // Signed, but not a homebrew program.
    for (const std::string& file : {std::string("a text"), an_eboot("ME"), an_eboot("MG").substr(0, 60)})
        CHECK(end_with([&](Stick& stick) {
                  const Release release(a_feed(), "0.2.0", file);
                  CHECK(review(release.feed, release.envelope(), stick.offer) == rb::updates::Check::Available);
                  stick.http.served[stick.offer.url] = {file};
              }) == UpdateEnd::BadReply);
}

TEST(without_enough_room_nothing_is_loaded) {
    Stick stick;
    const uint64_t needed = newProgram.size() + oldProgram.size() + UpdateFiles::spareRoom;
    stick.disk.space = needed - 1;
    CHECK(update(stick) == UpdateEnd::NoRoom && stick.http.fetches.empty() && stick.clean());
    stick.disk.space = needed;
    CHECK(update(stick) == UpdateEnd::Done);
}

TEST(a_folder_of_the_player_with_that_name_stays) {
    Stick stick;
    stick.disk.put(spareFolder + "/EBOOT.PBP", "mine");
    stick.disk.put(spareFolder + "/notes.txt", "mine");
    CHECK(update(stick) == UpdateEnd::SpareTaken && stick.http.fetches.empty());
    CHECK(UpdateFiles(*stick.files, {appFolder, spareFolder, false}).tidy());
    CHECK(stick.disk.content(spareProgram) == "mine" && stick.disk.content(spareFolder + "/notes.txt") == "mine");
}

TEST(the_old_version_can_update_again) {
    // The new one doesn't start, so the player takes the other one in the menu.
    Stick stick;
    CHECK(update(stick) == UpdateEnd::Done);
    stick.restart();
    UpdateFiles files(*stick.files, *rb::update_place(*stick.files, spareProgram));
    CHECK(files.place().fromSpare && files.restore() == Found::Program && !files.tidy());
    CHECK(stick.disk.content(spareProgram) == oldProgram);
    int calls = 0;
    const auto again = [&](Stick& at) {
        UpdateFiles from(*at.files, {appFolder, spareFolder, true});
        UpdateEnd end = from.load(at.http, at.release.feed, at.offer, always, nobody);
        if (end == UpdateEnd::Done) end = from.keep_old(always, nobody);
        return end == UpdateEnd::Done ? from.swap(at.offer) : end;
    };
    calls = stick.disk.calls;
    CHECK(again(stick) == UpdateEnd::Done && stick.disk.content(spareProgram) == oldProgram && stick.disk.content(appProgram) == newProgram);
    calls = stick.disk.calls - calls;
    int wrong = 0;
    for (int at = 1; at <= calls; ++at) {
        Stick one;
        one.disk.put(spareProgram, oldProgram);
        lose_power(one.disk, at, at % 2 ? 11 : 14);
        (void)again(one);
        one.restart();
        if (!one.names_are_right() || one.disk.content(spareProgram) != oldProgram || start_until_right(one) == 0 || !one.data_is_untouched()) ++wrong;
    }
    CHECK(wrong == 0);
}

TEST_MAIN
