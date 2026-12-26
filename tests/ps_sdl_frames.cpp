// Compile the real SDL event and painting code with a software display.
#define RB_SDL_PC
#include "ps5/standalone/sdl.cpp"
#include <cassert>
#include <cstdio>

int main() {
    assert(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) == 0);
    auto* surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_ABGR8888);
    auto* renderer = SDL_CreateSoftwareRenderer(surface);
    assert(renderer);
    auto* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, width, height);
    assert(texture);
    App app;
    app.id = 7;
    auto press = [&](Uint8 button, int id = 7) {
        SDL_Event event{};
        event.type = SDL_CONTROLLERBUTTONDOWN;
        event.cbutton.which = id;
        event.cbutton.button = button;
        return app.event(event);
    };
    auto save = [&](const char* path) {
        assert(app.paint(texture));
        assert(!SDL_RenderCopy(renderer, texture, nullptr, nullptr));
        SDL_RenderPresent(renderer);
        auto* file = std::fopen(path, "wb");
        assert(file && std::fwrite(surface->pixels, surface->pitch, height, file) == height);
        std::fclose(file);
    };
    constexpr auto circle = SDL_CONTROLLER_BUTTON_B;
    constexpr auto square = SDL_CONTROLLER_BUTTON_X;
    save("home.rgba");
    press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    press(SDL_CONTROLLER_BUTTON_A);
    assert(app.screens.page() == Page::Library && app.screens.console() == 1);
    save("library.rgba");
    press(SDL_CONTROLLER_BUTTON_LEFTSTICK);
    assert(app.screens.list());
    press(circle);
    press(circle);
    assert(app.screens.in_menu());
    press(circle);
    assert(app.confirming);
    save("close.rgba");
    assert(!press(square, 8) && app.confirming);
    SDL_Event focus{};
    focus.type = SDL_WINDOWEVENT;
    focus.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    app.event(focus);
    assert(!app.confirming && !press(square));
    focus.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    app.event(focus);
    press(circle);
    app.tick(8);
    assert(!app.confirming);
    press(circle);
    assert(!press(circle) && !app.confirming);
    press(circle);
    assert(press(square));
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(surface);
    SDL_Quit();
    std::puts("SDL screens, navigation, focus, cancellation and explicit close passed.");
}
