#include "rb/check.hpp"

#include "md5.hpp"
#include "text.hpp"

#include <algorithm>
#include <cstring>
#include <memory>
#include <new>

namespace rb {
namespace {

// On the heap because PS3 threads have small stacks, and small because the menu helper has about 768 KB for everything.
constexpr size_t bufferSize = 64 * 1024;

// Official packages end with the SHA-1 of everything before it and 12 zero bytes. Some homebrew tools leave all 32
// bytes zero.
constexpr size_t footerSize = 32, sha1Size = 20;

// Type 1 is PS3; 2 is PSP and Vita.
bool starts_as_package(std::string_view data) {
    return data.starts_with("\x7fPKG") && data.size() >= 8 && data[6] == 0 && data[7] == 1;
}

Verdict check_footer(std::string_view footer, const Sha1& body) {
    const auto zero = [](std::string_view bytes) { return bytes.find_first_not_of('\0') == bytes.npos; };
    const std::string_view stored = footer.substr(0, sha1Size);
    if (zero(stored) || !zero(footer.substr(sha1Size))) return Verdict::SizeOnly;
    return std::memcmp(stored.data(), body.done().data(), sha1Size) == 0 ? Verdict::Verified : Verdict::Damaged;
}

}  // namespace

Verdict check_file(Files& files, const std::string& path, const RomFile& file, Check how, const Sha1& received,
                   const std::atomic<bool>* stop, std::function<void(uint64_t)> progress) {
    uint64_t size = 0;
    if (files.size(path, size) != FileResult::Ok) return Verdict::Unreadable;
    if (size != file.size) return Verdict::Damaged;
    const std::unique_ptr<char[]> buffer(new (std::nothrow) char[bufferSize]);
    if (!buffer) return Verdict::Unreadable;

    const bool needsMd5 = how == Check::RomHash && file.sha1.empty() && !file.md5.empty();
    Sha1 sha1;
    Md5 md5;
    bool package = false;
    Verdict packageVerdict = Verdict::SizeOnly;
    // The footer gets a read of its own, so it is always whole in the buffer.
    const uint64_t footerAt = how == Check::Package && size > footerSize ? size - footerSize : size;
    for (uint64_t offset = 0; offset < size;) {
        if (stop && *stop) return Verdict::Stopped;
        const size_t length = std::min<uint64_t>(bufferSize, (offset < footerAt ? footerAt : size) - offset);
        size_t got = 0;
        if (files.read(path, offset, buffer.get(), length, got) != FileResult::Ok) return Verdict::Unreadable;
        if (got != length) return Verdict::Damaged;  // cut since its size was read
        const std::string_view data(buffer.get(), length);
        if (offset == 0) package = how == Check::Package && starts_as_package(data);
        if (package && offset == footerAt) packageVerdict = check_footer(data, sha1);
        sha1.add(data.data(), length);
        if (needsMd5) md5.add(data.data(), length);
        offset += length;
        if (progress) progress(offset);
    }

    const auto hash = sha1.done();
    if (hash != received.done()) return Verdict::Damaged;
    if (how == Check::Package) return packageVerdict;
    if (how == Check::SizeOnly || (file.sha1.empty() && file.md5.empty())) return Verdict::SizeOnly;
    const bool same = needsMd5 ? hex(md5.done().data(), 16) == file.md5 : hex(hash.data(), hash.size()) == file.sha1;
    return same ? Verdict::Verified : Verdict::Damaged;
}

}  // namespace rb
