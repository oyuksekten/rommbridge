#include "psp/dns_message.hpp"

#include <algorithm>
#include <cstring>

namespace
{
    constexpr size_t HEADER    = 12;
    constexpr uint16_t TYPE_A  = 1;
    constexpr uint16_t CLASS_IN = 1;

    uint16_t read16(const uint8_t *data) { return static_cast<uint16_t>((data[0] << 8) | data[1]); }

    /// The offset just past the name that starts at `at` (where the record goes on), or 0 when the name runs past the end. A name ends
    /// at its zero label or at its first pointer (two bytes); where a pointer leads doesn't matter for skipping.
    size_t skip_name(const uint8_t *data, size_t size, size_t at)
    {
        // At most 128 labels: a name is at most 255 bytes, so more means the bytes aren't a name.
        for (int labels = 0; labels < 128 && at < size; ++labels)
        {
            const uint8_t length = data[at];
            if (length == 0) { return at + 1; }
            if ((length & 0xC0) == 0xC0) { return at + 2 <= size ? at + 2 : 0; }
            if ((length & 0xC0) != 0) { return 0; } // 0x40 and 0x80 are reserved label types
            at += 1u + length;
        }
        return 0;
    }
} // namespace

std::vector<uint8_t> psp::dns_query(uint16_t id, const std::string &name)
{
    std::string host = name;
    if (!host.empty() && host.back() == '.') { host.pop_back(); }
    if (host.empty() || host.size() > 253) { return {}; }
    std::vector<uint8_t> out{static_cast<uint8_t>(id >> 8), static_cast<uint8_t>(id & 0xFF),
                             0x01, 0x00, // standard query, recursion desired
                             0x00, 0x01, // one question
                             0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    size_t start = 0;
    while (start <= host.size())
    {
        const size_t dot   = std::min(host.find('.', start), host.size());
        const size_t label = dot - start;
        if (label == 0 || label > 63) { return {}; }
        out.push_back(static_cast<uint8_t>(label));
        out.insert(out.end(), host.begin() + static_cast<std::ptrdiff_t>(start), host.begin() + static_cast<std::ptrdiff_t>(dot));
        start = dot + 1;
    }
    out.insert(out.end(), {0x00, 0x00, TYPE_A, 0x00, CLASS_IN});
    return out;
}

std::optional<psp::Ipv4> psp::dns_first_a(const uint8_t *data, size_t size, uint16_t id)
{
    if (!data || size < HEADER) { return std::nullopt; }
    if (read16(data) != id) { return std::nullopt; }
    const uint16_t flags = read16(data + 2);
    if ((flags & 0x8000) == 0 || (flags & 0x000F) != 0) { return std::nullopt; } // not a response, or an error code
    const uint16_t questions = read16(data + 4);
    const uint16_t answers   = read16(data + 6);
    size_t at = HEADER;
    for (uint16_t q = 0; q < questions; ++q)
    {
        at = skip_name(data, size, at);
        if (at == 0 || at + 4 > size) { return std::nullopt; }
        at += 4;
    }
    for (uint16_t a = 0; a < answers; ++a)
    {
        at = skip_name(data, size, at);
        if (at == 0 || at + 10 > size) { return std::nullopt; }
        const uint16_t type   = read16(data + at);
        const uint16_t klass  = read16(data + at + 2);
        const uint16_t length = read16(data + at + 8);
        at += 10;
        if (at + length > size) { return std::nullopt; }
        if (type == TYPE_A && klass == CLASS_IN && length == 4) { return Ipv4{data[at], data[at + 1], data[at + 2], data[at + 3]}; }
        at += length;
    }
    return std::nullopt;
}

psp::DnsName psp::dns_name_state(const uint8_t *data, size_t size, uint16_t id)
{
    if (!data || size < HEADER || read16(data) != id || (read16(data + 2) & 0x8000) == 0) { return DnsName::Nothing; }
    const int code = read16(data + 2) & 0x000F;
    return code == 3 ? DnsName::Missing : code == 0 ? DnsName::Exists : DnsName::Nothing;
}

std::optional<psp::Ipv4> psp::parse_ipv4(const std::string &text)
{
    Ipv4 out{};
    size_t at = 0;
    for (int part = 0; part < 4; ++part)
    {
        if (part > 0)
        {
            if (at >= text.size() || text[at] != '.') { return std::nullopt; }
            ++at;
        }
        int value  = 0;
        int digits = 0;
        while (at < text.size() && text[at] >= '0' && text[at] <= '9' && digits < 4)
        {
            value = value * 10 + (text[at] - '0');
            ++at;
            ++digits;
        }
        if (digits == 0 || digits > 3 || value > 255) { return std::nullopt; }
        out[static_cast<size_t>(part)] = static_cast<uint8_t>(value);
    }
    if (at != text.size()) { return std::nullopt; }
    return out;
}

std::vector<psp::Ipv4> psp::dns_servers(const std::string &primary, const std::string &secondary)
{
    std::vector<Ipv4> out;
    const auto add = [&out](const std::optional<Ipv4> &address)
    {
        if (!address || *address == Ipv4{0, 0, 0, 0}) { return; }
        if (std::find(out.begin(), out.end(), *address) == out.end()) { out.push_back(*address); }
    };
    add(parse_ipv4(primary));
    add(parse_ipv4(secondary));
    add(Ipv4{1, 1, 1, 1});
    return out;
}

std::string psp::ipv4_text(const Ipv4 &address)
{
    return std::to_string(address[0]) + "." + std::to_string(address[1]) + "." + std::to_string(address[2]) + "." + std::to_string(address[3]);
}
