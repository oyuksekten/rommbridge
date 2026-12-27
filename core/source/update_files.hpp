// The files of an update. Only EBOOT.PBP changes, and data/ beside it is never touched:
//   1. The new program comes to EBOOT.PBP.part. When its signature is right and the stick has kept every byte, it becomes EBOOT.PBP.new.
//   2. The old program is copied to a folder of its own beside the app's, which the PSP's menu shows too.
//   3. EBOOT.PBP is deleted, and EBOOT.PBP.new gets its name. A PSP can't do both in one step.
//   4. Once the new program has run for a while, it deletes the copy.
// So at each moment one of the two folders has a whole program, and each program can finish or undo what was cut off.
#pragma once
#ifdef RB_PSP
#include "../../shared/updates/feed.hpp"
#include "rb/files.hpp"
#include "rb/http.hpp"
#include "rb/updates.hpp"

#include <functional>
#include <string>

namespace rb {

enum class UpdateEnd {
    Done,
    Stopped,         // by `go`
    Offline,
    BadCertificate,
    BadReply,        // not what was signed
    NoRoom,
    SpareTaken,      // somebody else's files are in the folder for the old version
    Drive,           // the stick couldn't be read or written. The old program is still there
    Unfinished,      // the old program is gone, or that isn't known. finish goes on
};

class UpdateFiles {
public:
    using Go = std::function<bool()>;  // false: stop soon. It must not throw
    using Progress = std::function<void(int percent)>;
    static constexpr uint64_t spareRoom = 4 << 20;  // stays free

    UpdateFiles(Files& files, UpdatePlace place) : files_(files), place_(std::move(place)) {}
    const UpdatePlace& place() const { return place_; }

    // The steps of an update, in this order. Until swap the running program is as it was.
    UpdateEnd load(Http&, const updates::Feed&, const updates::Offer&, const Go&, const Progress&);
    UpdateEnd keep_old(const Go&, const Progress&);
    UpdateEnd swap(const updates::Offer&);
    // After Unfinished, again and again. Done or Unfinished.
    UpdateEnd finish();

    // After the start of the program in the app's folder: deletes what an update has left. False when that didn't work now.
    bool tidy();
    // After the start of the older version. Restored: the app's folder had no program, and has one again.
    enum class Found { Program, Restored, Unknown };
    Found restore();

private:
    std::string part() const { return place_.program() + ".part"; }
    std::string next() const { return place_.program() + ".new"; }
    bool is_there(const std::string& path);
    bool spare_is_ours();
    bool remove_spare();
    FileResult hash(const std::string& path, updates::Package&, const Go&, const Progress& = {}, const std::string& copy = {});
    bool same_on_drive(const std::string& path, const updates::Package&, const Go&);
    UpdateEnd copy(const std::string& from, const std::string& to, const Go&, const Progress&);
    bool is_a_program(const std::string& path);

    Files& files_;
    const UpdatePlace place_;
};

}  // namespace rb
#endif
