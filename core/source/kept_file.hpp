// A small file on the PSP's drive that is written whole or not at all: what it is, its content, and the sum of both. One that is
// damaged, or that another version of the app has written, is as if it weren't there.
#pragma once
#ifdef RB_PSP
#include "rb/files.hpp"

#include <string>
#include <string_view>

namespace rb {

struct KeptFile {
    bool known = false;        // false: it can't be read now, so nobody knows what is in it
    std::string content = {};  // empty without a file, or with a damaged one
};
// kind: a few letters and a version, such as "RBMG1". largest: of the content; a longer one counts as damaged.
KeptFile read_kept(Files&, const std::string& path, std::string_view kind, size_t largest);
bool write_kept(Files&, const std::string& path, std::string_view kind, std::string content);

}  // namespace rb
#endif
