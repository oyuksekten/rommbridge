// The ids of the EBOOTs that this app has downloaded. A PlayStation game's folder has the id that was read from its file, and RomM gives
// only the file's name. The queue knows the folder as long as the download is in its list; this keeps it after that, in one small file
// on the PSP's drive. Nothing in it says which server it is about.
#pragma once
#ifdef RB_PSP
#include "rb/files.hpp"
#include "rb/queue.hpp"
#include "rb/romm.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

struct DiscId {
    std::string server;  // see server_mark
    int rom = 0, file = 0;
    uint64_t bytes = 0;  // of the file: with another size it is another one
    std::string id = {};
    bool operator==(const DiscId&) const = default;
};
// A hash of the server's address.
std::string server_mark(const std::string& origin);
// Of a download: one for each EBOOT whose folder is named by an id.
std::vector<DiscId> disc_ids_of(const Item&);

// For one thread. Uses the drive only when it is told or asked something for the first time, and to save.
class DiscIds {
public:
    static constexpr size_t most = 2000;  // the oldest ones go
    DiscIds(Files& files, std::string path) : files_(files), path_(std::move(path)) {}

    // What is known already changes nothing.
    void learn(const DiscId&);
    // Writes what is new. When it can't, or the file couldn't be read, the next call tries again: what was there is never lost.
    void save();
    bool saved() const { return !changed_; }
    // Gives the game's files the ids that they have here, unless they have one.
    void tell(const std::string& origin, Rom&);

private:
    void read();

    Files& files_;
    const std::string path_;
    std::vector<DiscId> all_;  // the newest one last
    bool read_ = false, changed_ = false;
};

}  // namespace rb
#endif
