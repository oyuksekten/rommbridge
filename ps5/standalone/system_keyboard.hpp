/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2018 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
// Adapted declarations from SDL ee4c47d, src/video/ps5/SDL_ps5keyboard.c.
// Keep the input buffer alive across frames and distinguish cancellation from failure.
#pragma once
#include <cstdint>
#include <string_view>

typedef enum SceImeDialogStatus
{
    SCE_IME_DIALOG_STATUS_NONE,
    SCE_IME_DIALOG_STATUS_RUNNING,
    SCE_IME_DIALOG_STATUS_FINISHED
} SceImeDialogStatus;

typedef int (*SceImeTextFilter)(wchar_t*, uint32_t*, const wchar_t*, uint32_t);

typedef struct SceImeDialogParam
{
    int userId;
    enum {
    SCE_IME_TYPE_DEFAULT,
    SCE_IME_TYPE_BASIC_LATIN,
    SCE_IME_TYPE_URL,
    SCE_IME_TYPE_MAIL,
    SCE_IME_TYPE_NUMBER
    } type;
    uint64_t supportedLanguages;
    enum {
    SCE_IME_ENTER_LABEL_DEFAULT,
    SCE_IME_ENTER_LABEL_SEND,
    SCE_IME_ENTER_LABEL_SEARCH,
    SCE_IME_ENTER_LABEL_GO,
    } enterLabel;
    enum {
    SCE_IME_INPUT_METHOD_DEFAULT
    } inputMethod;
    SceImeTextFilter filter;
    uint32_t option;
    uint32_t maxTextLength;
    wchar_t *inputTextBuffer;
    float posx;
    float posy;
    enum {
    SCE_IME_HALIGN_LEFT,
    SCE_IME_HALIGN_CENTER,
    SCE_IME_HALIGN_RIGHT
    } halign;
    enum {
    SCE_IME_VALIGN_TOP,
    SCE_IME_VALIGN_CENTER,
    SCE_IME_VALIGN_BOTTOM
    } valign;
    const wchar_t *placeholder;
    const wchar_t *title;
    int8_t reserved[16];
} SceImeDialogParam;

typedef struct SceImeDialogResult
{
    enum {
    SCE_IME_DIALOG_END_STATUS_OK,
    SCE_IME_DIALOG_END_STATUS_USER_CANCELED,
    SCE_IME_DIALOG_END_STATUS_ABORTED,
    } outcome;
    int8_t reserved[12];
} SceImeDialogResult;

extern "C" {
int sceUserServiceGetForegroundUser(int*);
int sceImeDialogInit(const SceImeDialogParam*, void*);
int sceImeDialogGetResult(SceImeDialogResult*);
int sceImeDialogTerm();
SceImeDialogStatus sceImeDialogGetStatus();
}

namespace rb::preview {
struct SystemKeyboard {
    SceImeDialogParam param{};
    // Allow an HTTPS prefix and root slash in addition to the host and port.
    static constexpr unsigned address_limit = ServerAddress::capacity + 9;
    wchar_t text[address_limit + 1]{};
    bool active = false;
    const char* correction = nullptr;

    void clear() {
        correction = nullptr;
        std::fill_n(text, address_limit + 1, 0);
    }
    bool handle(Key key) {
        if (!correction) return false;
        if (key == Key::Circle) {
            clear();
            return false; // Let the owning editor discard its draft.
        }
        if (key == Key::Cross) {
            active = sceImeDialogInit(&param, nullptr) == 0;
            correction = active ? nullptr : "Keyboard unavailable. Try again or cancel.";
        }
        return true;
    }

    void open(const Screens& screens) {
        const bool host = screens.card() == Card::Server;
        if (active || (!host && screens.card() != Card::Search)) return;
        open(host, host ? screens.server().host :
             (screens.page() == Page::Library ? screens.query() : ""));
    }
    void open(bool host, const char* initial) {
        if (active) return;
        param = {};
        if (sceUserServiceGetForegroundUser(&param.userId)) return;
        param.type = SceImeDialogParam::SCE_IME_TYPE_DEFAULT;
        param.enterLabel = host ? SceImeDialogParam::SCE_IME_ENTER_LABEL_GO
                                : SceImeDialogParam::SCE_IME_ENTER_LABEL_SEARCH;
        param.title = host ? L"RomM host or HTTPS address - Go to check" : L"Search games";
        param.maxTextLength = host ? address_limit : 24;
        param.inputTextBuffer = text;
        std::fill_n(text, address_limit + 1, 0);
        for (unsigned i = 0; i < param.maxTextLength && initial[i]; ++i) text[i] = initial[i];
        active = sceImeDialogInit(&param, nullptr) == 0;
        if (!active) clear();
    }

    template<class Editor>
    bool poll(Editor& screens) {
        if (!active) return false;
        const auto status = sceImeDialogGetStatus();
        if (status == SCE_IME_DIALOG_STATUS_RUNNING) return false;
        SceImeDialogResult result{};
        const bool finished = status == SCE_IME_DIALOG_STATUS_FINISHED &&
                              sceImeDialogGetResult(&result) == 0;
        // Some dialog implementations release or clear their buffer on termination.
        wchar_t submitted[address_limit + 1]{};
        std::copy_n(text, address_limit + 1, submitted);
        active = false;
        const int terminated = sceImeDialogTerm();
        clear();
        if (finished && result.outcome != SceImeDialogResult::SCE_IME_DIALOG_END_STATUS_OK) {
            screens.press(Key::Circle);
            return true;
        }
        std::copy_n(submitted, param.maxTextLength, text);
        if (terminated || !finished) {
            correction = "Could not read the keyboard result. Try again.";
            return true;
        }
        char ascii[address_limit + 1]{};
        unsigned length = 0;
        while (length <= param.maxTextLength && submitted[length]) {
            if (submitted[length] < 32 || submitted[length] > 126) {
                correction = "Use English letters, numbers and basic punctuation.";
                return true;
            }
            ascii[length] = static_cast<char>(submitted[length]);
            ++length;
        }
        if (length > param.maxTextLength) correction = "Shorten the text and try again.";
        else if (!screens.submit_text({ascii, length}))
            correction = "Enter a host or HTTPS address without a path.";
        else clear();
        return true;
    }
};
} // namespace rb::preview
