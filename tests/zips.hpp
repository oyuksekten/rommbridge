// Makes zips for the tests of unpacking. zip_test.cpp has its own maker, for what no program would write.
#pragma once
#include <zlib.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

struct Zipped {
    std::string name, data;
    int method = 8;  // 0 is stored. The data of any other method isn't packed at all
    bool locked = false, damaged = false;  // damaged: with a wrong CRC
    uint64_t stated = 0;                   // the size it claims to have; 0 for the real one. From 4 GB on in a zip64 field
};
inline std::string zip_of(const std::vector<Zipped>& files) {
    const auto little = [](uint64_t value, int size) {
        std::string text;
        for (; size > 0; --size, value >>= 8) text += static_cast<char>(value & 255);
        return text;
    };
    std::string zip, list;
    for (const Zipped& file : files) {
        std::string packed = file.data;
        if (file.method == 8) {
            z_stream stream{};
            if (deflateInit2(&stream, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) throw std::runtime_error("deflate");
            packed.resize(deflateBound(&stream, static_cast<uLong>(file.data.size())));
            stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(file.data.data()));
            stream.avail_in = static_cast<uInt>(file.data.size());
            stream.next_out = reinterpret_cast<Bytef*>(packed.data());
            stream.avail_out = static_cast<uInt>(packed.size());
            deflate(&stream, Z_FINISH);
            packed.resize(stream.total_out);
            deflateEnd(&stream);
        }
        const uint64_t crc = crc32(0, reinterpret_cast<const Bytef*>(file.data.data()), static_cast<uInt>(file.data.size())) ^ (file.damaged ? 1 : 0);
        const uint64_t size = file.stated > 0 ? file.stated : file.data.size();
        const bool large = size >= 0xffffffff;
        const std::string extra = large ? little(1, 2) + little(8, 2) + little(size, 8) : "";
        const std::string both = little(20, 2) + little(file.locked ? 1 : 0, 2) + little(static_cast<uint64_t>(file.method), 2) + little(0, 4) +
                                 little(crc, 4) + little(packed.size(), 4) + little(large ? 0xffffffff : size, 4) + little(file.name.size(), 2) + little(extra.size(), 2);
        list += "PK\x01\x02" + little(20, 2) + both + little(0, 10) + little(zip.size(), 4) + file.name + extra;
        zip += "PK\x03\x04" + both + file.name + extra + packed;
    }
    const std::string count = little(files.size(), 2);
    return zip + list + "PK\x05\x06" + little(0, 4) + count + count + little(list.size(), 4) + little(zip.size(), 4) + little(0, 2);
}
