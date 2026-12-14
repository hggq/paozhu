#pragma once

#include <cstdint>
#include <string_view>

namespace http::h2
{
struct frame_header
{
    std::uint32_t length;
    std::uint8_t type, flags;
    std::uint32_t sid;
};

inline std::uint32_t read32(const char *data)
{
    const auto *p = reinterpret_cast<const unsigned char *>(data);
    return (std::uint32_t(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
}

// The caller has assembled all nine bytes. Ignore the reserved bit (RFC 9113 §4.1).
inline frame_header parse_frame(const char *data)
{
    return {read32(data) >> 8, std::uint8_t(data[3]), std::uint8_t(data[4]), read32(data + 5) & 0x7fffffffu};
}

inline bool can_grow(std::int64_t window, std::uint32_t increment)
{
    return window <= 0x7fffffffLL - increment;
}

inline std::uint32_t setting_error(std::uint16_t id, std::uint32_t value)
{
    if (id == 4 && value > 0x7fffffffu)
        return 3; // FLOW_CONTROL_ERROR
    if (id == 5 && (value < 16384 || value > 16777215))
        return 1; // PROTOCOL_ERROR
    return 0;
}

// RFC 7541 §5.1. The caller has consumed the first octet and masked off the tag.
inline bool integer(std::string_view data, unsigned int &offset, unsigned int prefix, unsigned int bits, unsigned int &out)
{
    if (prefix != (1u << bits) - 1)
    {
        out = prefix;
        return true;
    }

    std::uint64_t value = prefix;
    for (unsigned int shift = 0; shift <= 56 && offset < data.size(); shift += 7)
    {
        const auto byte = static_cast<unsigned char>(data[offset++]);
        value += std::uint64_t(byte & 0x7f) << shift;
        if (!(byte & 0x80))
        {
            if (value > 0xffffffffu)
                return false;
            out = static_cast<unsigned int>(value);
            return true;
        }
    }
    return false;
}
} // namespace http::h2
