// The folders that games go to on a PSP: their file, the page after the first pairing and those in Settings.
#pragma once
#ifdef RB_PSP
#include "own_page.hpp"
#include "rb/files.hpp"
#include "rb/places.hpp"
#include "rb/romm.hpp"

#include <atomic>
#include <optional>

namespace rb {

// Nothing when they weren't chosen yet, or when the file is damaged. unread: it can't be read now, so nobody knows.
std::optional<Folders> load_folders(Files&, bool& unread);
bool save_folders(Files&, const Folders&);

// Something that has a folder of its own. Drive stands for the drive of all of them.
struct FolderChoice {
    enum What { Drive, Discs, PsOne, Console } what;
    std::string text;       // to show, such as "PS1 games"
    std::string slug = {};  // of a Console
    std::string folder;     // where its games go now
    std::string usual;      // where they go when nothing is chosen
};
// consoles: those with games on the server. bothDrives: whether a drive can be chosen.
std::vector<FolderChoice> folder_choices(const Folders&, const std::vector<Platform>& consoles, bool bothDrives);
Folders with_folder(Folders, const FolderChoice&, const std::string& folder);
// The folders on the drive that the player can choose from, first the usual one. Looks at the memory stick.
std::vector<std::string> folders_to_choose(Files&, const FolderChoice&, const std::atomic<bool>& stop);
// Whether both of a PSP Go's drives are there. Looks at them.
bool both_drives(Files&);

// "Where games go", once after the first pairing. It waits until fill.
class FirstFoldersPage final : public OwnPage {
public:
    explicit FirstFoldersPage(std::function<void(Folders)> use);
    void fill(const Folders& found);

    std::string bar() const override { return "Settings can change them later"; }
    Keys keys() const override { return waiting_ ? Keys() : Keys{{Key::Ok, "Choose"}}; }
    bool can_close() const override { return false; }
    Action press(Key) override;
    // With the usual folders: this page can't be left without any.
    void fail(std::string message) override;

private:
    Folders found_;
    std::function<void(Folders)> use_;
};

// All folders, opened from Settings.
class FoldersPage final : public OwnPage {
public:
    FoldersPage(std::vector<FolderChoice>, std::function<void(const FolderChoice&)> choose);
    // The cursor stays on what it was on.
    void update(std::vector<FolderChoice>);
    void wait(std::string_view drive);  // the one that is looked at
    void done() { fail(""); }
    void tell(std::string message) { page_.message = std::move(message); }

    Keys keys() const override;
    Action press(Key) override;

private:
    std::vector<FolderChoice> choices_;
    std::function<void(const FolderChoice&)> choose_;
};

// The folders for one of them.
class PickFolderPage final : public OwnPage {
public:
    PickFolderPage(const FolderChoice&, std::vector<std::string> folders, std::function<void(const std::string&)> pick);

    Keys keys() const override { return {{Key::Ok, "Choose"}}; }
    Action press(Key) override;

private:
    std::vector<std::string> folders_;
    std::function<void(const std::string&)> pick_;
};

}  // namespace rb
#endif
