#include "kept_file.hpp"

#ifdef RB_PSP
#include "packing.hpp"

namespace rb {
namespace {

constexpr size_t behind = 4;  // the bytes of the sum

}  // namespace

KeptFile read_kept(Files& files, const std::string& path, std::string_view kind, size_t largest) {
    uint64_t size = 0;
    size_t got = 0;
    const FileResult found = files.size(path, size);
    if (found == FileResult::Failed) return {};
    if (found != FileResult::Ok || size < kind.size() + behind || size > largest + kind.size() + behind) return {.known = true};
    std::string data(static_cast<size_t>(size), '\0');
    const FileResult result = files.read(path, 0, data.data(), data.size(), got);
    if (result == FileResult::Failed) return {};
    const std::string_view all(data);
    const uint64_t sum = Reader(all.substr(all.size() - behind)).number(behind);
    if (got != data.size() || !all.starts_with(kind) || sum != sum_of(all.substr(0, all.size() - behind))) return {.known = true};
    data.resize(data.size() - behind);
    data.erase(0, kind.size());
    return {.known = true, .content = std::move(data)};
}

bool write_kept(Files& files, const std::string& path, std::string_view kind, std::string content) {
    content.insert(0, kind);
    Writer sum;
    sum.number(sum_of(content), behind);
    content += sum.data;
    return files.write_atomic(path, content);
}

}  // namespace rb
#endif
