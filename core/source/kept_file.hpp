// A small file on the PSP's drive that is written whole or not at all: what it is, its content, and the sum of both. One that is
// damaged, or that another version of the app has written, is as if it weren't there.
#pragma once
#ifdef RB_PSP
#include "rb/files.hpp"

#include <cstdint>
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

// What has changed since such a file was written. It is only told so once the file is there: then nothing is lost when the writing fails, when the
// memory is too short for it, or when something changes meanwhile.
class Unsaved {
public:
    bool any() const { return now_ != written_; }
    uint32_t now() const { return now_; }
    void change() { ++now_; }
    void written(uint32_t then) { written_ = then; }

private:
    uint32_t now_ = 0, written_ = 0;
};

}  // namespace rb
#endif
