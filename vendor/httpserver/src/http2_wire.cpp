#include "http2_wire.h"
#include "http2_huffman.h"
#include <stdexcept>

namespace http::h2
{
std::string u32(std::uint32_t value)
{
    return {char(value >> 24), char(value >> 16), char(value >> 8), char(value)};
}

std::string frame(std::uint8_t type, std::uint8_t flags, std::uint32_t sid, std::string_view payload)
{
    if (payload.size() > 0xffffffu || sid > 0x7fffffffu)
        throw std::length_error("invalid HTTP/2 frame length or stream identifier");

    std::string out;
    out.reserve(9 + payload.size());
    out = u32((static_cast<std::uint32_t>(payload.size()) << 8) | type);
    out.push_back(char(flags));
    out += u32(sid);
    out.append(payload);
    return out;
}

bool valid_field(std::string_view name, std::string_view value)
{
    if (name.empty() || name == "connection" || name == "keep-alive" || name == "proxy-connection" ||
        name == "transfer-encoding" || name == "upgrade")
        return false;
    constexpr std::string_view punctuation = "!#$%&'*+-.^_`|~";
    for (char c : name)
    {
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && punctuation.find(c) == punctuation.npos)
            return false;
    }
    if (value.empty())
        return true;
    return value.front() != ' ' && value.front() != '\t' && value.back() != ' ' && value.back() != '\t' &&
           value.find_first_of("\r\n\0", 0, 3) == value.npos;
}

void encoder::resize(std::uint32_t size)
{
    table.set_max_size((std::min)(size, 4096u));
}

std::string encoder::encode(const headers &fields)
{
    std::string out;
    table.emit_size_update(out);
    for (const auto &[name, value] : fields)
    {
        if (name == "authorization" || name == "proxy-authorization" || name == "cookie" || name == "set-cookie")
            make_http2_headers_item4(out, name, value);
        else
            make_http2_headers_item3(out, name, value, &table);
    }
    return out;
}

static bool literal(std::string_view block, unsigned int &pos, std::string &out)
{
    if (pos == block.size())
        return false;
    const auto tag = static_cast<unsigned char>(block[pos++]);
    unsigned int length;
    if (!integer(block, pos, tag & 0x7f, 7, length) || length > block.size() - pos)
        return false;
    const auto bytes = block.substr(pos, length);
    pos += length;
    if (!(tag & 0x80))
    {
        out.assign(bytes);
        return true;
    }

    unsigned char state = 0;
    auto *data = reinterpret_cast<unsigned char *>(const_cast<char *>(bytes.data()));
    return http_huffman_decode(&state, data, length, out, 1) == HUFFMAN_OK;
}

bool decoder::decode(std::string_view block, headers &fields)
{
    constexpr unsigned int limit = 64 * 1024;
    fields.clear();
    if (block.size() > limit)
        return false;

    unsigned int pos = 0;
    std::size_t remaining = limit;
    while (pos < block.size())
    {
        const auto tag = static_cast<unsigned char>(block[pos++]);
        unsigned int index;
        if ((tag & 0xe0) == 0x20)
        {
            if (!fields.empty() || !integer(block, pos, tag & 31, 5, index) || index > 4096)
                return false;
            table.max_size = index;
            table.evict();
            continue;
        }

        const bool indexed = tag & 0x80;
        const bool insert  = (tag & 0xc0) == 0x40;
        const unsigned int bits = indexed ? 7 : insert ? 6 : 4;
        if (!integer(block, pos, tag & ((1u << bits) - 1), bits, index))
            return false;

        auto &[name, value] = fields.emplace_back();
        if (index == 0)
        {
            if (indexed || !literal(block, pos, name))
                return false;
        }
        else if (index < 62)
        {
            const auto &entry = http2_header_static_table[index];
            name = entry.key;
            if (indexed)
                value = entry.value;
        }
        else
        {
            if (index - 62 >= table.entries.size())
                return false;
            const auto &entry = table.entries[index - 62];
            name = entry.first;
            if (indexed)
                value = entry.second;
        }
        if (!indexed && !literal(block, pos, value))
            return false;
        const auto charge = 32 + name.size() + value.size();
        if (charge > remaining)
            return false;
        remaining -= charge;
        if (insert)
            table.insert(name, value);
    }
    return true;
}
} // namespace http::h2
