#include "window_psp.hpp"

#include <pspdisplay.h>
#include <pspdmac.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <psputility.h>
#include <psputility_netconf.h>
#include <psputility_osk.h>

#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <new>
#include <utility>

namespace {

constexpr size_t pictureBytes = size_t{screenLine} * screenHeight * sizeof(Pixel);
constexpr uintptr_t videoMemory = 0x04000000;
constexpr size_t listBytes = 256 * 1024;  // the keyboard's own drawing goes there too

pspUtilityDialogCommon common(size_t size) {
    pspUtilityDialogCommon base = {};
    base.size = static_cast<unsigned>(size);
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_LANGUAGE, &base.language);
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_BUTTON_SWAP, &base.buttonSwap);
    base.graphicsThread = 17;  // the priorities of the SDK's samples: before all threads of the app
    base.accessThread = 19;
    base.fontThread = 18;
    base.soundThread = 16;
    return base;
}

}  // namespace

struct Display::Window {
    int (*start)(Records&);
    int (*status)();
    int (*update)(int);
    int (*stop)();
    int (*result)(const Records&);
};

struct Display::Records {
    SceUtilityOskData field = {};
    SceUtilityOskParams keyboard = {};
    pspUtilityNetconfData connections = {};
    pspUtilityNetconfAdhoc adhoc = {};
};

const Display::Window Display::keyboard_ = {
    [](Records& records) { return sceUtilityOskInitStart(&records.keyboard); }, sceUtilityOskGetStatus, sceUtilityOskUpdate,
    sceUtilityOskShutdownStart,
    [](const Records& records) { return records.keyboard.base.result < 0 ? records.keyboard.base.result : records.field.result; }};
const Display::Window Display::connections_ = {
    [](Records& records) { return sceUtilityNetconfInitStart(&records.connections); }, sceUtilityNetconfGetStatus,
    sceUtilityNetconfUpdate, sceUtilityNetconfShutdownStart, [](const Records& records) { return records.connections.base.result; }};

Display::Display() = default;
Display::~Display() = default;

bool Display::start() {
    picture_ = static_cast<Pixel*>(memalign(64, pictureBytes));
    records_.reset(new (std::nothrow) Records);
    if (!picture_ || !records_) return false;
    std::memset(picture_, 0, pictureBytes);
    sceDisplaySetMode(0, screenWidth, screenHeight);
    show();
    return true;
}

void Display::stop() {
    if (list_) sceGuTerm();
    std::free(list_);
    list_ = nullptr;
}

void Display::show() {
    // Into the one of the two places that isn't on the screen.
    void* now = nullptr;
    int line = 0, format = 0;
    sceDisplayGetFrameBuf(&now, &line, &format, PSP_DISPLAY_SETBUF_NEXTFRAME);
    const bool first = (reinterpret_cast<uintptr_t>(now) & 0x003FFFFF) == 0;
    void* const other = reinterpret_cast<void*>(videoMemory + (first ? pictureBytes : 0));
    sceKernelDcacheWritebackRange(picture_, pictureBytes);
    if (sceDmacMemcpy(other, picture_, pictureBytes) < 0) {
        std::memcpy(reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(other) | 0x40000000), picture_, pictureBytes);  // past the cache
    }
    sceDisplaySetFrameBuf(other, screenLine, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
}

bool Display::connections_open() const { return window_ == &connections_; }

int Display::open_keyboard(OskText& text) {
    *records_ = {};
    SceUtilityOskData& field = records_->field;
    static_assert(sizeof(char16_t) == sizeof(unsigned short));
    field.language = PSP_UTILITY_OSK_LANGUAGE_DEFAULT;
    field.inputtype = PSP_UTILITY_OSK_INPUTTYPE_ALL;
    field.lines = 1;
    field.unk_24 = 1;  // as the SDK's sample
    field.desc = reinterpret_cast<unsigned short*>(text.title.data());
    field.intext = reinterpret_cast<unsigned short*>(text.before.data());
    field.outtext = reinterpret_cast<unsigned short*>(text.typed.data());
    field.outtextlength = static_cast<int>(text.typed.size());
    field.outtextlimit = static_cast<int>(OskText::longest);
    records_->keyboard.base = common(sizeof records_->keyboard);
    records_->keyboard.datacount = 1;
    records_->keyboard.data = &field;
    return open(keyboard_);
}

int Display::open_connections() {
    *records_ = {};
    records_->connections.base = common(sizeof records_->connections);
    records_->connections.action = PSP_NETCONF_ACTION_CONNECTAP;
    records_->connections.adhocparam = &records_->adhoc;
    return open(connections_);
}

int Display::open(const Window& window) {
    if (!list_) {
        list_ = memalign(64, listBytes);
        if (!list_) return -1;
        // The list is written past the cache. What the cache still has of this memory's last use must not come over it later.
        sceKernelDcacheWritebackInvalidateRange(list_, listBytes);
        sceGuInit();
        sceGuStart(GU_DIRECT, list_);
        sceGuDrawBuffer(GU_PSM_8888, nullptr, screenLine);
        sceGuDispBuffer(screenWidth, screenHeight, reinterpret_cast<void*>(pictureBytes), screenLine);
        sceGuOffset(2048 - screenWidth / 2, 2048 - screenHeight / 2);
        sceGuViewport(2048, 2048, screenWidth, screenHeight);
        sceGuScissor(0, 0, screenWidth, screenHeight);
        sceGuEnable(GU_SCISSOR_TEST);
        sceGuFinish();
        sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
        sceGuDisplay(GU_TRUE);
        target_ = 0;
    }
    if (const int code = window.start(*records_); code < 0) return code;
    window_ = &window;
    closing_ = false;
    result_ = 0;
    return 0;
}

bool Display::draw_window() {
    if (!window_) return false;
    sceKernelDcacheWritebackRange(picture_, pictureBytes);
    sceGuStart(GU_DIRECT, list_);
    sceGuCopyImage(GU_PSM_8888, 0, 0, screenWidth, screenHeight, screenLine, picture_, 0, 0, screenLine,
                   reinterpret_cast<void*>(videoMemory + target_));
    sceGuTexSync();
    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);

    const int status = window_->status();
    if (status == PSP_UTILITY_DIALOG_VISIBLE) {
        window_->update(1);
        if (std::exchange(closing_, false)) window_->stop();
    } else if (status == PSP_UTILITY_DIALOG_QUIT) {
        window_->stop();
    }
    sceDisplayWaitVblankStart();
    target_ = reinterpret_cast<uintptr_t>(sceGuSwapBuffers());
    if (status != PSP_UTILITY_DIALOG_NONE && status >= 0) return true;
    result_ = status < 0 ? status : window_->result(*records_);
    window_ = nullptr;
    return false;
}

void Display::close_window() { closing_ = true; }
