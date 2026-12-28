// Files in memory that can fail or lose power at a chosen call.
#pragma once
#include "rb/files.hpp"

#include <algorithm>
#include <cstring>
#include <functional>
#include <map>
#include <set>

class MemoryFiles final : public rb::Files {
public:
    struct File {
        std::string data;
        size_t flushed = 0;
        bool onDisk = false;  // flushed at least once
    };
    std::map<std::string, File> files;
    uint64_t space = 1ull << 40;
    size_t shortReads = SIZE_MAX;  // a read gives at most so many bytes, and says that all is well
    std::set<std::string> noDrives;  // free_bytes fails for paths on these, such as "ef0:"
    std::set<std::string> links;  // list_kinds says that these files and folders are links
    std::map<std::string, uint64_t> freeOn;  // by drive: what free_bytes says there, instead of space

    int calls = 0;  // every call counts, also the failed ones
    // The number of the call that goes wrong, from 1. 0 is never.
    int failAt = 0;       // only this call fails; a failed append still adds half of its data
    int losePowerAt = 0;  // this call and all later ones fail, until restart()
    // What the power loss leaves behind.
    bool lastCallDone = false;   // whether the change being made reached the disk
    uint64_t unflushedKept = 0;  // how many unflushed bytes of each file did
    bool newFilesVanish = false;  // whether files that were never flushed are gone completely

    // Called before each call, with its name and path. It may set failAt or losePowerAt to calls + 1: this call.
    std::function<void(std::string_view name, const std::string& path)> before;

    void restart() {
        powered_ = true;
        losePowerAt = 0;
    }

    bool exists(const std::string& path) override {
        note("exists", path);
        return !works() || files.contains(path) || is_folder(path);
    }

    rb::FileResult size(const std::string& path, uint64_t& bytes) override {
        note("size", path);
        bytes = 0;
        return look(path, [&](const File& file) { bytes = file.data.size(); });
    }

    rb::FileResult read(const std::string& path, uint64_t offset, char* buffer, size_t length, size_t& got) override {
        note("read", path);
        got = 0;
        return look(path, [&](const File& file) {
            if (offset >= file.data.size()) return;
            got = std::min({static_cast<uint64_t>(length), file.data.size() - offset, static_cast<uint64_t>(shortReads)});
            std::memcpy(buffer, file.data.data() + offset, got);
        });
    }

    bool write_atomic(const std::string& path, std::string_view content) override {
        note("write_atomic", path);
        return change([&] {
            if (content.size() > space || is_folder(path)) return false;
            File& file = files[path];
            space = space + file.data.size() - content.size();
            file = {std::string(content), content.size(), true};
            return true;
        });
    }

    bool append(const std::string& path, std::string_view data) override {
        note("append", path);
        const auto add = [&](std::string_view part) {
            if (is_folder(path)) return false;
            const size_t fits = std::min<uint64_t>(part.size(), space);
            files[path].data += part.substr(0, fits);
            space -= fits;
            return fits == part.size();
        };
        return change([&] { return add(data); }, [&] { add(data.substr(0, data.size() / 2)); });
    }

    // Only as on the PSP. Like append for `before`.
    bool append_at(const std::string& path, uint64_t position, std::string_view data) override {
        note("append", path);
        const auto add = [&](std::string_view part) {
            const auto found = files.find(path);
            if (is_folder(path) || position > (found == files.end() ? 0 : found->second.data.size())) return false;
            File& file = files[path];
            const size_t old = file.data.size() - position;  // what is written over takes no space
            const size_t fits = std::min<uint64_t>(part.size(), old + space);
            file.data.replace(position, fits, part.substr(0, fits));
            file.flushed = std::min<size_t>(file.flushed, position);
            space -= fits - std::min(fits, old);
            return fits == part.size();
        };
        return change([&] { return add(data); }, [&] { add(data.substr(0, data.size() / 2)); });
    }

    bool flush(const std::string& path) override {
        note("flush", path);
        return change([&] {
            const auto file = files.find(path);
            if (file == files.end()) return false;
            file->second.flushed = file->second.data.size();
            file->second.onDisk = true;
            return true;
        });
    }

    void drop() override { note("drop", ""); }

    bool truncate(const std::string& path, uint64_t bytes) override {
        note("truncate", path);
        return change([&] {
            const auto found = files.find(path);
            if (found == files.end() || bytes > found->second.data.size()) return false;
            File& file = found->second;
            space += file.data.size() - bytes;
            file.data.resize(bytes);
            file.flushed = std::min<size_t>(file.flushed, bytes);
            return true;
        });
    }

    bool rename(const std::string& from, const std::string& to) override {
        note("rename", from);
        return change([&] {
            if (!files.contains(from) || files.contains(to) || is_folder(to)) return false;
            auto node = files.extract(from);
            node.key() = to;
            files.insert(std::move(node));
            return true;
        });
    }

    bool remove(const std::string& path) override {
        note("remove", path);
        return change([&] {
            const auto file = files.find(path);
            if (file == files.end()) return !is_folder(path);
            space += file->second.data.size();
            files.erase(file);
            return true;
        });
    }

    bool remove_folder(const std::string& path) override {
        note("remove_folder", path);
        return change([&] { return !files.contains(path) && !is_folder(path); });
    }

    rb::FileResult free_bytes(const std::string& path, uint64_t& bytes) override {
        note("free_bytes", path);
        const bool ok = works() && !noDrives.contains(path.substr(0, path.find(':') + 1));
        const auto drive = freeOn.find(path.substr(0, path.find(':') + 1));
        bytes = !ok ? 0 : drive == freeOn.end() ? space : drive->second;
        return ok ? rb::FileResult::Ok : rb::FileResult::Failed;
    }

    rb::FileResult list(const std::string& folder, std::vector<std::string>& names) override {
        note("list", folder);
        names.clear();
        if (!works()) return rb::FileResult::Failed;
        std::set<std::string> found;
        const std::string start = folder + "/";
        for (const auto& [path, file] : files)
            if (path.starts_with(start)) found.insert(path.substr(start.size(), path.find('/', start.size()) - start.size()));
        names.assign(found.begin(), found.end());
        return found.empty() ? rb::FileResult::Missing : rb::FileResult::Ok;
    }

    rb::FileResult list_kinds(const std::string& folder, std::vector<rb::Listed>& found) override {
        std::vector<std::string> names;
        found.clear();
        const rb::FileResult result = list(folder, names);
        for (const std::string& name : names) {
            const std::string path = folder + "/" + name;
            found.push_back({name, links.contains(path) ? rb::FileKind::Other : files.contains(path) ? rb::FileKind::File : rb::FileKind::Folder});
#ifdef RB_PSP
            if (const auto file = files.find(path); file != files.end()) found.back().bytes = file->second.data.size();
#endif
        }
        return result;
    }

private:
    void note(std::string_view name, const std::string& path) {
        if (before) before(name, path);
    }

    enum class Fate { Works, Fails, LosesPower };

    // A folder exists while it holds something.
    bool is_folder(const std::string& path) const {
        const auto next = files.lower_bound(path + "/");
        return next != files.end() && next->first.starts_with(path + "/");
    }

    Fate next_call() {
        ++calls;
        if (!powered_) return Fate::Fails;
        if (calls == losePowerAt) return Fate::LosesPower;
        return calls == failAt ? Fate::Fails : Fate::Works;
    }

    void lose_power() {
        powered_ = false;
        if (newFilesVanish) {
            std::erase_if(files, [&](const auto& entry) {
                const bool gone = !entry.second.onDisk;
                if (gone) space += entry.second.data.size();
                return gone;
            });
        }
        for (auto& [path, file] : files) {
            const uint64_t unflushed = file.data.size() - file.flushed;
            const uint64_t lost = unflushed - std::min(unflushedKept, unflushed);
            file.data.resize(file.data.size() - lost);
            file.flushed = file.data.size();
            file.onDisk = true;
            space += lost;
        }
    }

    bool works() {
        const Fate fate = next_call();
        if (fate == Fate::LosesPower) lose_power();
        return fate == Fate::Works;
    }

    template <typename Use>
    rb::FileResult look(const std::string& path, Use use) {
        if (!works()) return rb::FileResult::Failed;
        const auto file = files.find(path);
        if (file == files.end()) return is_folder(path) ? rb::FileResult::Failed : rb::FileResult::Missing;
        use(file->second);
        return rb::FileResult::Ok;
    }

    template <typename Whole>
    bool change(Whole whole) {
        return change(whole, [] {});
    }
    template <typename Whole, typename Partial>
    bool change(Whole whole, Partial partial) {
        const bool wasPowered = powered_;
        const Fate fate = next_call();
        if (fate == Fate::Works) return whole();
        if (fate == Fate::LosesPower) {
            if (lastCallDone) whole();
            lose_power();
        } else if (wasPowered) {
            partial();
        }
        return false;
    }

    bool powered_ = true;
};
