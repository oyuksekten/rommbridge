#pragma once
#include "rb/stream_server.hpp"

namespace rb::tv {

// A freshly checked RomM file. Its ID, size and name come from the same metadata
// response. Only the source sends account credentials. Consumers request byte ranges.
struct SourceFile {
    int id;
    uint64_t size;
    std::string name;
};

using NewHttp = std::function<std::unique_ptr<Http>()>;
FetchEnd open_source(StreamSource&, const SourceFile&, std::string origin, std::string bearer,
                     NewHttp, const std::atomic<bool>& stop);

}  // namespace rb::tv
