// What a core of RetroArch on a PSP says about itself, in info/<core>_libretro.info beside its folder cores.
#pragma once
#ifdef RB_PSP
#include "rb/files.hpp"

#include <map>
#include <string>
#include <string_view>

namespace rb {

struct CoreInfo {
    std::string name = {};       // such as "gpSP"
    std::string endings = {};    // that it takes, in small letters with spaces between them
    std::string databases = {};  // the systems that it is for, such as "Nintendo - Game Boy|Nintendo - Game Boy Color"
};
CoreInfo read_core_info(std::string_view text);

// Each file that says what its core takes is read once while the app runs. Only for the Jobs thread.
class CoreInfos {
public:
    // retroArch: its folder. core: as in its file's name. Nothing when no info file says what it takes; that is
    // looked at again the next time.
    const CoreInfo* of(Files&, const std::string& retroArch, const std::string& core);

private:
    std::map<std::string, CoreInfo> read_;  // by path
};

}  // namespace rb
#endif
