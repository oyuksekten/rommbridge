// The files of an update. Only EBOOT.PBP changes, and nothing in data/ but a note:
//   1. The new program comes to EBOOT.PBP.update-part. When its signature is right and the stick has kept every byte, it becomes EBOOT.PBP.update-new.
//   2. The old program is copied to a folder of its own beside the app's, which the PSP's menu shows too. The note says before that
//      this folder is an update's. Without it the folder is the player's, and nothing here changes it.
//   3. EBOOT.PBP becomes EBOOT.PBP.before-update, and EBOOT.PBP.update-new gets its name. A PSP can't do both in one step. Then the first is deleted.
//   4. Once the new program has run for a while, it deletes the copy.
// No file with a name that the menu starts is ever deleted: it gets another name first. So a delete that is cut off can't leave a program
// that only looks whole.
// So at each moment one of the two folders has a whole program, and each program can finish or undo what was cut off.
#pragma once
#ifdef RB_PSP
#include "../../shared/updates/feed.hpp"
#include "rb/files.hpp"
#include "rb/http.hpp"
#include "rb/updates.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace rb {

enum class UpdateEnd {
    Done,
    Stopped,         // by `go`
    Offline,
    BadCertificate,
    BadAnswer,       // the server has no such file, or another trouble
    BadReply,        // not what was signed
    NoRoom,
    SpareTaken,      // somebody else's files are in the folder for the old version
    Drive,           // the stick couldn't be read or written. The old program is still there
    Unfinished,      // the old program is gone, or that isn't known. finish goes on
};

// The folder for the old version. Taken: without the update's note, or with other files in it, it is the player's. Unknown: it can't be read
// now, or a PC may have the stick.
enum class Spare { None, Ours, Taken, Unknown };
Spare spare_at(Files&, const UpdatePlace&);
// Whether a folder of the PSP's menu is this app's: the one that it runs from, an update's copy of that, or by its name another copy.
// Nothing when that can't be read now.
std::optional<bool> is_this_app(Files&, std::string_view folder);

class UpdateFiles {
public:
    using Go = std::function<bool()>;  // false: stop soon. It must not throw
    using Progress = std::function<void(int percent)>;
    static constexpr uint64_t spareRoom = 4 << 20;  // stays free

    // mayWrite: asked before each change on the stick. After a no the step ends as if the stick couldn't be written. It must not throw.
    UpdateFiles(Files& files, UpdatePlace place, Go mayWrite = {}) : files_(files), place_(std::move(place)), mayWrite_(std::move(mayWrite)) {}
    const UpdatePlace& place() const { return place_; }

    // The steps of an update, in this order. Until swap the running program is as it was.
    UpdateEnd load(Http&, const updates::Feed&, const updates::Offer&, const Go&, const Progress&);
    UpdateEnd keep_old(const Go&, const Progress&);
    UpdateEnd swap(const updates::Offer&);
    // After Unfinished, again and again. Done or Unfinished.
    UpdateEnd finish(const updates::Offer&);

    // After the start of the program in the app's folder: deletes what an update has left. False when that didn't work now.
    bool tidy();
    // After the start of the older version. Program: a newer one is in the app's folder. Same: the update was cut off before the two
    // changed places. Restored: the app's folder had no program that starts, and has one again. Unknown: also when go ended it.
    enum class Found { Program, Same, Restored, Unknown };
    // begins: asked before the first change. After a no it is Unknown.
    Found restore(const Go&, const Go& begins = {});

private:
    // Names of our own: the player may have an EBOOT.PBP.old, .new or .part, and those stay.
    std::string part() const { return half_of(place_.program()); }
    std::string next() const { return place_.program() + ".update-new"; }
    std::string old() const { return place_.program() + ".before-update"; }
    static std::string half_of(const std::string& path) { return path + ".update-part"; }
    bool may_write() const { return !mayWrite_ || mayWrite_(); }
    bool remove(const std::string& path) { return may_write() && files_.remove(path); }
    bool rename(const std::string& from, const std::string& to) { return may_write() && files_.rename(from, to); }
    bool is_there(const std::string& path);
    Spare spare();
    bool remove_spare();
    FileResult hash(const std::string& path, updates::Package&, const Go&, const Progress& = {}, const std::string& copy = {});
    bool same_on_drive(const std::string& path, const updates::Package&, const Go&);
    UpdateEnd copy(const std::string& from, const std::string& to, const Go&, const Progress&);
    // Empty when it can't be read.
    std::optional<bool> is_a_program(const std::string& path);

    Files& files_;
    const UpdatePlace place_;
    const Go mayWrite_;
};

}  // namespace rb
#endif
