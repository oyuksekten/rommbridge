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
