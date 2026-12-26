#pragma once
#include "shared/ui/ps/address_store.hpp"

extern "C" int sceUserServiceGetForegroundUser(int*);

namespace rb::tv {
class Preferences {
#ifdef RB_SDL_PC
    static constexpr const char* root = "/tmp/download0";
#else
    static constexpr const char* root = "/download0";
#endif
    static int current() {
        int id = -1;
        return sceUserServiceGetForegroundUser(&id) ? -1 : id;
    }
    const int user_ = current();
    AddressStore store_{root, user_};
    bool switched_ = false;
    bool active() {
        switched_ = current() != user_;
        return user_ > 0 && !switched_;
    }
public:
    const preview::ServerAddress& saved() const { return store_.saved(); }
    const char* status() const {
        return switched_ ? "Active user changed. Reopen RomMBridge." : store_.status();
    }
    void test() { if (active()) store_.test(); }
    bool remember(const preview::ServerAddress& address) { return active() && store_.remember(address); }
};
}
