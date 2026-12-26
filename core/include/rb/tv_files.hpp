#pragma once
#include <cstdint>
#include <string_view>

namespace rb::tv {

// Describe only what RomM listed. A positive size does not verify package contents.
inline bool package_name(std::string_view name) {
    if (name.size() < 5) return false;
    name.remove_prefix(name.size() - 4);
    return name[0] == '.' && (name[1] == 'P' || name[1] == 'p') && (name[2] == 'K' || name[2] == 'k') &&
           (name[3] == 'G' || name[3] == 'g');
}

struct PackageSummary {
    uint64_t bytes = 0;
    bool listed = false, missing = false, empty = false;

    bool add(bool package, bool absent, uint64_t size) {
        listed = true;
        if (!package) return true;
        if (absent) missing = true;
        else if (!size) empty = true;
        else {
            if (size > UINT64_MAX - bytes) return false;
            bytes += size;
        }
        return true;
    }

    const char* reason() const {
        if (!listed) return "No files listed";
        if (empty) return "Empty package";
        if (missing) return "Package missing";
        return "No .pkg listed";
    }
};
} // namespace rb::tv
