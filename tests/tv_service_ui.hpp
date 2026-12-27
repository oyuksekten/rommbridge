// One real SDL App per invocation. Simulate only the heartbeat result.
int main(int argc, char** argv) {
    assert(argc == 2);
    const std::string_view action(argv[1]);
    constexpr std::string_view expected = "fixture.invalid:8443";
    if (action == "second") profile = 6;
    static App app;
    auto saved = [&] { return std::string_view(app.preferences.saved().host); };
    auto status = [&] { return std::string_view(app.preferences.status()); };
    assert(!app.screens.can_pair() && !app.screens.checking());
    assert(saved() == app.screens.server().host);
    if (action == "queue" || action == "restore" || action == "clear" ||
        action == "prepare" || action == "resume" || action == "paused" || action == "complete") {
        assert(saved() == expected);
        app.screens.press(Key::Cross);
        app.screens.press(Key::Options);
        rb::preview::ServerAddress target{};
        assert(app.screens.take_check(target));
        app.screens.checked({rb::preview::CheckState::Ready, "5.5.2"});
        auto& browser = app.browser;
        const auto& view = browser.view();
        using rb::tv::Request;
        using rb::tv::Answer;
        using rb::tv::Entry;
        Request request;
        static Answer answer;
        auto reply = [&](Action action) {
            assert(browser.take(request, 1) && request.action == action);
            answer.result = Result::Ok;
            browser.accept(answer, 1);
            answer = {};
        };
        app.dispatch(Key::Triangle);
        answer.panel.kind = Kind::Pairing;
        answer.expires = 100;
        reply(Action::Start);
        assert(browser.tick(1));
        reply(Action::Poll);
        answer.panel.kind = Kind::Home;
        answer.panel.cursor = 0;
        answer.panel.tiles.add({44, false, "Console", "1 game", "ps4"});
        reply(Action::Shelves);
        assert(view.kind == Kind::Home);
        assert(std::string_view(target.host) == expected);
        if (!view.durable) std::fprintf(stderr, "Storage status %s\n", app.preferences.status());
        assert(view.durable);
        if (action == "queue") {
            assert(!view.selected && !view.favorites);
            app.dispatch(Key::Cross);
            answer.panel.kind = Kind::Library;
            answer.panel.total = 1;
            Entry entry;
            entry.id = 400;
            entry.name = "Private title";
            entry.console = "PS4";
            entry.packages.add({400, 800, 12884901888ULL});
            answer.panel.cells.add(entry);
            reply(Action::List);
            app.dispatch(Key::Square);
            app.dispatch(Key::Cross);
            answer.panel.kind = Kind::Game;
            answer.panel.gameId = 400;
            reply(Action::Details);
            app.dispatch(Key::Triangle);
            assert(view.favorite && view.selected == 1);
            app.dispatch(Key::Options);
            app.dispatch(Key::Triangle);
            assert(std::string_view(view.message).starts_with("Check all"));
            app.dispatch(Key::Cross);
            answer.panel.title = "Private file.pkg";
            reply(Action::CheckFile);
            assert(request.expected.file == 800 && request.expected.bytes == 12884901888ULL);
            app.dispatch(Key::Triangle);
            assert(std::string_view(view.message).starts_with("Queue saved"));
        } else {
            if (action == "prepare" || action == "resume" || action == "paused" || action == "complete") {
                assert(view.selected == 2);
                app.dispatch(Key::Options);
                app.dispatch(Key::View);
                assert(view.kind == Kind::Card && std::string_view(view.title) == "Transfers");
                if (action == "paused" || action == "complete") {
                    static uint32_t pixels[width * height];
                    Canvas<Surface> canvas{{pixels, width}};
                    rb::tv::draw_library(canvas, view, browser);
                    const char* path = action == "paused" ? "/out/browser/library-paused.rgba" : "/out/browser/library-done.rgba";
                    auto* file = std::fopen(path, "wb");
                    assert(file && std::fwrite(pixels, sizeof pixels, 1, file) == 1);
                    assert(!std::fclose(file));
                }
                if (action == "paused") {
                    assert(view.percent > 0 && view.percent < 100);
                } else if (action == "complete") {
                    assert(view.percent == 100 && std::string_view(view.rows[0].detail) == "DONE");
                } else {
                    app.dispatch(Key::Cross);
                    if (action == "prepare") assert(std::string_view(view.rows[0].detail) == "PAUSED");
                }
                app.dispatch(Key::Circle);
                assert(view.kind == Kind::Downloads && view.total == 2);
                return 0;
            }
            assert(view.selected == 1 && view.favorites == 1);
            app.dispatch(Key::Options);
            assert(std::string_view(view.rows[0].detail).find("File 800") != std::string::npos);
            if (action == "clear") {
                app.dispatch(Key::Square);
                app.dispatch(Key::Triangle);
                assert(std::string_view(view.message).starts_with("Saved queue cleared"));
            } else {
                app.dispatch(Key::Triangle);
                assert(std::string_view(view.message).starts_with("Check all"));
            }
        }
        assert(!fixture.sends);
        return 0;
    }
    if (action == "load" || action == "forget" || action == "blocked" || action == "switched") {
        assert(saved() == expected);
        if (action != "load") {
            if (action == "switched") profile = 6;
            app.dispatch(Key::Square);
            if (action == "switched") {
                assert(saved() == expected && status().starts_with("Active user changed"));
            } else if (action == "blocked") {
                assert(saved() == expected && status().find("failed") != status().npos);
                assert(saved() == app.screens.server().host);
            } else assert(saved().empty() && !*app.screens.server().host);
        }
    } else {
        assert(saved().empty());
        if (action == "test") {
            app.dispatch(Key::Options);
            assert(status().starts_with("Storage test passed"));
        } else if (action == "save" || action == "offline") {
            app.screens.press(Key::Cross);
            assert(app.screens.submit_text("https://fixture.invalid:8443/"));
            rb::preview::ServerAddress target{};
            assert(app.screens.take_check(target) && expected == target.host);
            app.screens.checked({rb::preview::CheckState::Ready, "5.5.2"});
            app.dispatch(Key::Square);
            assert(app.screens.can_pair());
            if (action == "offline")
                assert(saved().empty() && status().find("unavailable") != status().npos);
            else assert(saved() == expected);
        } else if (action == "invalid") assert(status().find("failed") != status().npos);
        else assert((action == "empty" || action == "second") && status().starts_with("Press Options"));
    }
    assert(!fixture.sends);
}
