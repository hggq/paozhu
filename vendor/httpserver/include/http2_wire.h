#pragma once

#include "http2_frame.h"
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
    if (id == 2 && value != 0) // RFC 9113 §6.5.2, received from a server
        return 1;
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

std::string u32(std::uint32_t value);
std::string frame(std::uint8_t type, std::uint8_t flags, std::uint32_t sid, std::string_view payload = {});

using headers = std::vector<std::pair<std::string, std::string>>;
bool valid_field(std::string_view name, std::string_view value);

class encoder
{
  public:
    void resize(std::uint32_t size);
    std::string encode(const headers &fields);

  private:
    hpack_enc_table table;
};

class decoder
{
  public:
    // A failed decode invalidates the compression context for the entire connection.
    bool decode(std::string_view block, headers &fields);

  private:
    hpack_enc_table table;
};
} // namespace http::h2
