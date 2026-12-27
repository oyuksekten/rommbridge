// A queue on a memory stick with games, some of which the player has ticked to make room or wants to delete. All names are made up.
#pragma once
#include "../../core/source/making_room.hpp"
#include "../../core/source/queue_file.hpp"
#include "games.hpp"
#include "queue_tools.hpp"
#include "rb/room.hpp"

#include <utility>

using rb::Deletion;
using rb::OnStick;

using Strings = std::vector<std::string>;
using Drive = std::map<std::string, std::string>;

inline const std::string iso = "ms0:/ISO/", eboots = "ms0:/PSP/GAME/", retro = "ms0:/ROMs/snes/";
inline const std::string noSpace = "Not enough space";

struct Stick {
    World world;
    std::vector<Deletion> ticked;
    Strings removed;  // every file and folder that the queue deleted or tried to, but its own and those of downloads

    // free: besides what always stays free. The app's own files take some of it.
    explicit Stick(uint64_t free) {
        world.files.space = rb::spareBytes + free;
        world.put(iso + "Bystander [ULES-00009].iso", an_iso("ULES-00009", 200000));
        world.put(eboots + "Homebrew/EBOOT.PBP", an_eboot("MG"));
        world.put(eboots + "SAVEBRIDGE/EBOOT.PBP", an_eboot("EG", "ULUS99999"));
        world.put(eboots + "ARK_01234/EBOOT.PBP", an_eboot("EG", "ULUS99998"));
        watch();
    }
    void watch() {
        world.files.before = [this](std::string_view call, const std::string& path) { note(call, path); };
    }
    void note(std::string_view call, const std::string& path) {
        if (call.starts_with("remove") && !path.starts_with(data) && !path.ends_with(".part") && !path.ends_with(".old"))
            removed.push_back(path);
    }
    Console* operator->() { return world.operator->(); }

    // The player ticks what is there now.
    void tick(const std::string& path) {
        const std::string drive = path.substr(0, 4);
        rb::Stick stick(world.files);
        const std::atomic<bool> never = false;
        CHECK(stick.scan({{}, drive}, never));
        const auto found = std::ranges::find(stick.games(), path, &rb::Installed::path);
        CHECK(found != stick.games().end());
        if (found != stick.games().end()) ticked.push_back(rb::deletion_of(*found));
    }
    void disc(const std::string& path, size_t size, const std::string& id) {
        world.put(path, an_iso(id, size));
        tick(path);
    }
    void eboot(const std::string& folder, size_t size, const std::string& id) {
        world.put(folder + "/EBOOT.PBP", an_eboot("ME", id) + std::string(size, 'x'));
        world.put(folder + "/KEYS.BIN", "keys");
        world.put(folder + "/DOCUMENT.DAT", "document");
        tick(folder);
    }
    Item game(int id, size_t size) { return ::game(world.http, id, {{"game" + std::to_string(id) + ".sfc", bytes(size, id)}}, retro); }
    // A PSP disc, or its new version.
    Item psp(int id, const std::string& name, const std::string& content, bool replace) {
        Item item = ::game(world.http, id, {{name, content}}, iso);
        item.rom.platformSlug = "psp";
        item.rom.fsName = name;
        item.replace = replace;
        return item;
    }
    void add(std::vector<Item> items) { world->queue.add(std::move(items), std::exchange(ticked, {})); }
    // This call for this path fails, once.
    void fail_once(const std::string& name, const std::string& wanted) {
        world.files.before = [this, name, wanted, done = false](std::string_view call, const std::string& path) mutable {
            note(call, path);
            if (done || call != name || path != wanted) return;
            done = true;
            world.files.failAt = world.files.calls + 1;
        };
    }

    // Everything but the app's own files.
    Drive drive() const {
        Drive found;
        for (const auto& [path, file] : world.files.files)
            if (!path.starts_with(data)) found[path] = file.data;
        return found;
    }
    // The drive as it was before, without these and with the finished games.
    Drive after(Drive before, const Strings& gone, const std::vector<Item>& there) const {
        std::erase_if(before, [&](const auto& file) {
            return std::ranges::any_of(gone, [&](const std::string& path) { return file.first == path || file.first.starts_with(path + "/"); });
        });
        for (const Item& item : there)
            for (size_t i = 0; i < item.place.files.size(); ++i)
                before[item.place.files[i].second.folder + "/" + item.place.files[i].second.name] = world.http.served.at(address(item, i)).content;
        return before;
    }
    // What queue.tsv has.
    std::vector<Deletion> saved() const {
        rb::Entries entries;
        bool paused = false;
        std::vector<Deletion> deletions;
        const std::string text = world.content(queueFile);
        if (text != "nothing there") CHECK(rb::from_text(text, entries, paused, &deletions) == rb::Loaded::All);
        return deletions;
    }
    // Saves the changes and downloads nothing.
    void save() {
        const rb::Account account = std::exchange(world->account, {});
        world->run();
        world->account = account;
    }
};
