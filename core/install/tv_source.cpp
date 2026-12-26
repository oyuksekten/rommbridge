#include "rb/tv_source.hpp"
#include "rb/tv_files.hpp"

namespace rb::tv {

FetchEnd open_source(StreamSource& out, const SourceFile& file, std::string origin, std::string bearer,
                     NewHttp make, const std::atomic<bool>& stop) {
    out = {};
    if (stop) return FetchEnd::Stopped;
    if (!make || file.id <= 0 || !file.size || !package_name(file.name) || file.name.size() > 255 ||
        file.name.find_first_of("/\\") != std::string::npos || !origin.starts_with("https://") ||
        origin_of(origin) != origin) return FetchEnd::Missing;
    for (unsigned char ch : file.name) if (ch < 32 || ch == 127) return FetchEnd::Missing;
    if (!bearer.starts_with("rmm_") || bearer.size() <= 4 || bearer.size() > 512) return FetchEnd::Unauthorized;
    for (unsigned char ch : bearer) if (ch <= 32 || ch >= 127) return FetchEnd::Unauthorized;

    const auto url = origin + "/api/roms/" + std::to_string(file.id) + "/files/content/" + percent_encode(file.name);
    auto http = make();
    if (!http) return FetchEnd::Offline;
    // Pin a single version before any parallel requests. A server ignoring ranges
    // or returning a different size must fail before the first consumer sees bytes.
    std::string tag;
    auto result = http->fetch({url, bearer, 0, file.size, &stop, &tag, nullptr, 1},
                              [](const char*, size_t) { return true; });
    if (result != FetchEnd::Complete) return result;
    if (tag.size() < 2 || tag.front() != '"' || tag.back() != '"') return FetchEnd::Changed;

    out.size = file.size;
    out.fetch = [url, size = file.size, tag, bearer = std::move(bearer), make = std::move(make)](
                    uint64_t from, uint64_t to, const Sink& sink, const std::atomic<bool>& cancelled) {
        if (cancelled) return FetchEnd::Stopped;
        if (from >= to || to > size) return FetchEnd::Changed;
        auto client = make();
        if (!client) return FetchEnd::Offline;
        auto expected = tag;
        return client->fetch({url, bearer, from, size, &cancelled, &expected, nullptr, to}, sink);
    };
    return FetchEnd::Complete;
}

}  // namespace rb::tv
