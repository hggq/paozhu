#include "pg_wire_result.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string_view>
#include <system_error>
#include <vector>

namespace orm
{
namespace
{

bool read_u32(wire::wire_byte_cursor &cursor, std::uint32_t &value)
{
    std::uint8_t bytes[4];
    if (!cursor.read(bytes, sizeof(bytes)))
        return false;
    value = (static_cast<std::uint32_t>(bytes[0]) << 24) |
            (static_cast<std::uint32_t>(bytes[1]) << 16) |
            (static_cast<std::uint32_t>(bytes[2]) << 8) | bytes[3];
    return true;
}

bool parse_row_description(std::string_view payload,
                           std::vector<std::string> &names,
                           std::vector<std::uint32_t> &oids,
                           std::vector<std::uint16_t> &formats)
{
    names.clear();
    oids.clear();
    formats.clear();
    if (payload.size() < 2)
        return false;
    const auto *data = reinterpret_cast<const std::uint8_t *>(payload.data());
    const std::uint16_t count = static_cast<std::uint16_t>((data[0] << 8) | data[1]);
    std::size_t position = 2;
    for (std::uint16_t i = 0; i < count; ++i)
    {
        std::size_t name_end = position;
        while (name_end < payload.size() && data[name_end] != 0)
            ++name_end;
        if (name_end >= payload.size() || name_end + 19 > payload.size())
            return false;
        names.emplace_back(payload.data() + position, name_end - position);
        const std::size_t field = name_end + 1;
        oids.push_back((static_cast<std::uint32_t>(data[field + 6]) << 24) |
                       (static_cast<std::uint32_t>(data[field + 7]) << 16) |
                       (static_cast<std::uint32_t>(data[field + 8]) << 8) | data[field + 9]);
        formats.push_back(static_cast<std::uint16_t>((data[field + 16] << 8) | data[field + 17]));
        position = field + 18;
    }
    return position == payload.size();
}

void parse_error_response(std::string_view payload, std::string &message, std::string &sqlstate)
{
    std::size_t position = 0;
    while (position < payload.size())
    {
        const char field = payload[position++];
        if (field == '\0')
            break;
        const std::size_t start = position;
        while (position < payload.size() && payload[position] != '\0')
            ++position;
        const std::string_view value(payload.data() + start, position - start);
        if (field == 'M')
            message.assign(value);
        else if (field == 'C' && value.size() >= 5)
            sqlstate.assign(value.substr(0, 5));
        if (position == payload.size())
            break;
        ++position;
    }
    if (message.empty())
        message = "PG error response";
}

unsigned int parse_command_complete(std::string_view payload)
{
    if (!payload.empty() && payload.back() == '\0')
        payload.remove_suffix(1);
    const std::size_t space = payload.rfind(' ');
    if (space == std::string_view::npos)
        return 0;
    unsigned int value = 0;
    const char *first = payload.data() + space + 1;
    const char *last  = payload.data() + payload.size();
    const auto result = std::from_chars(first, last, value);
    if (result.ec != std::errc{} || result.ptr != last)
        return 0;
    return value;
}

long long floor_div(long long value, long long divisor)
{
    const long long quotient = value / divisor;
    return quotient - (value % divisor < 0 ? 1 : 0);
}

void days_to_civil(long long days, int &year, int &month, int &day)
{
    days += 719468;
    const long long era = floor_div(days, 146097);
    const unsigned long long doe = static_cast<unsigned long long>(days - era * 146097);
    const unsigned long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    year = static_cast<int>(yoe + era * 400);
    const unsigned long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned long long mp = (5 * doy + 2) / 153;
    day = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
    month = static_cast<int>(mp + (mp < 10 ? 3 : -9));
    year += month <= 2 ? 1 : 0;
}

std::string_view format_numeric(std::string_view payload, std::string &backing)
{
    if (payload.size() < 8)
        return {};
    const std::int16_t ndigits = static_cast<std::int16_t>(
        (static_cast<std::uint16_t>(payload[0]) << 8) | static_cast<std::uint8_t>(payload[1]));
    std::int16_t weight = static_cast<std::int16_t>(
        (static_cast<std::uint16_t>(payload[2]) << 8) | static_cast<std::uint8_t>(payload[3]));
    const std::uint16_t sign = (static_cast<std::uint16_t>(payload[4]) << 8) |
                               static_cast<std::uint8_t>(payload[5]);
    const std::int16_t scale = static_cast<std::int16_t>(
        (static_cast<std::uint16_t>(payload[6]) << 8) | static_cast<std::uint8_t>(payload[7]));
    if (sign == 0xC000)
        return "NaN";
    if (sign == 0xD000)
        return "Infinity";
    if (sign == 0xF000)
        return "-Infinity";
    if (ndigits < 0 || payload.size() != 8u + static_cast<std::size_t>(ndigits) * 2u || scale < 0)
        return {};
    const auto digit = [&](int index)
    {
        return static_cast<std::uint16_t>(
            (static_cast<std::uint8_t>(payload[8 + index * 2]) << 8) |
            static_cast<std::uint8_t>(payload[9 + index * 2]));
    };

    bool zero = true;
    for (int i = 0; i < ndigits; ++i)
        zero = zero && digit(i) == 0;
    int start = 0;
    while (start < ndigits && digit(start) == 0)
    {
        ++start;
        --weight;
    }
    int integer_digits = 1;
    if (!zero && weight >= 0)
    {
        const auto first = digit(start);
        integer_digits = (first >= 1000 ? 4 : first >= 100 ? 3 : first >= 10 ? 2 : 1) + 4 * weight;
    }
    const std::size_t length = (zero ? 1u : static_cast<std::size_t>(integer_digits)) +
                               (scale > 0 ? 1u + static_cast<std::size_t>(scale) : 0u) +
                               (sign == 0x4000 ? 1u : 0u);
    backing.clear();
    backing.reserve(length);
    if (sign == 0x4000)
        backing.push_back('-');
    if (zero)
    {
        backing.push_back('0');
        if (scale > 0)
        {
            backing.push_back('.');
            backing.append(static_cast<std::size_t>(scale), '0');
        }
        return backing;
    }
    if (weight >= 0)
    {
        const int groups = weight + 1;
        for (int i = 0; i < groups; ++i)
        {
            const auto value = start + i < ndigits ? digit(start + i) : 0;
            char digits[8];
            std::snprintf(digits, sizeof(digits), i == 0 ? "%u" : "%04u", value);
            backing += digits;
        }
        start += groups;
    }
    else
        backing.push_back('0');
    if (scale > 0)
    {
        backing.push_back('.');
        int written = 0;
        int leading_groups = weight < 0 ? -weight - 1 : 0;
        while (leading_groups > 0 && written < scale)
        {
            const int count = std::min(4, scale - written);
            backing.append(static_cast<std::size_t>(count), '0');
            written += count;
            --leading_groups;
        }
        while (start < ndigits && written < scale)
        {
            char digits[8];
            std::snprintf(digits, sizeof(digits), "%04u", digit(start++));
            for (int i = 0; i < 4 && written < scale; ++i, ++written)
                backing.push_back(digits[i]);
        }
        if (written < scale)
            backing.append(static_cast<std::size_t>(scale - written), '0');
    }
    return backing;
}

bool decode_pg_row(std::string_view payload,
                   const std::vector<std::uint32_t> &oids,
                   const std::vector<std::uint16_t> &formats,
                   std::vector<orm::col_value_variant> &values,
                   std::vector<std::string> &date_backing)
{
    if (payload.size() < 2)
        return false;
    const std::size_t columns = (static_cast<std::uint8_t>(payload[0]) << 8) |
                                static_cast<std::uint8_t>(payload[1]);
    if (columns != oids.size() || columns != formats.size())
        return false;
    values.clear();
    date_backing.clear();
    date_backing.reserve(columns);
    std::size_t offset = 2;
    for (std::size_t i = 0; i < columns; ++i)
    {
        if (payload.size() - offset < 4)
            return false;
        const auto raw_length = (static_cast<std::uint32_t>(
                                    static_cast<std::uint8_t>(payload[offset])) << 24) |
                                (static_cast<std::uint32_t>(
                                    static_cast<std::uint8_t>(payload[offset + 1])) << 16) |
                                (static_cast<std::uint32_t>(
                                    static_cast<std::uint8_t>(payload[offset + 2])) << 8) |
                                static_cast<std::uint8_t>(payload[offset + 3]);
        offset += 4;
        if (raw_length == 0xFFFFFFFFu)
        {
            values.emplace_back(std::monostate{});
            continue;
        }
        if (raw_length == 0xFFFFFFFEu || raw_length > payload.size() - offset)
            return false;
        const std::string_view field(payload.data() + offset, raw_length);
        offset += raw_length;
        const std::uint32_t oid = oids[i];
        if (formats[i] == 0)
        {
            if (oid == 16)
            {
                if (field == "t" || field == "true" || field == "1")
                    values.emplace_back(std::int64_t{1});
                else if (field == "f" || field == "false" || field == "0")
                    values.emplace_back(std::int64_t{0});
                else
                    return false;
            }
            else if (oid == 20 || oid == 21 || oid == 23)
            {
                std::int64_t number = 0;
                const auto parsed = std::from_chars(field.data(), field.data() + field.size(), number);
                if (parsed.ec != std::errc{} || parsed.ptr != field.data() + field.size())
                    return false;
                values.emplace_back(number);
            }
            else if (oid == 26)
            {
                std::uint64_t number = 0;
                const auto parsed = std::from_chars(field.data(), field.data() + field.size(), number);
                if (parsed.ec != std::errc{} || parsed.ptr != field.data() + field.size())
                    return false;
                values.emplace_back(number);
            }
            else if (oid == 700 || oid == 701)
            {
                if (field == "NaN")
                    values.emplace_back(std::numeric_limits<double>::quiet_NaN());
                else if (field == "Infinity")
                    values.emplace_back(std::numeric_limits<double>::infinity());
                else if (field == "-Infinity")
                    values.emplace_back(-std::numeric_limits<double>::infinity());
                else
                {
                    double number = 0;
                    const auto parsed = std::from_chars(field.data(), field.data() + field.size(), number,
                                                        std::chars_format::general);
                    if (parsed.ec != std::errc{} || parsed.ptr != field.data() + field.size())
                        return false;
                    values.emplace_back(number);
                }
            }
            else
                values.emplace_back(field);
        }
        else if (formats[i] == 1)
        {
            switch (oid)
            {
            case 16:
                if (field.size() != 1)
                    return false;
                values.emplace_back(std::int64_t{field[0] != 0});
                break;
            case 21:
                if (field.size() != 2)
                    return false;
                values.emplace_back(static_cast<std::int64_t>(static_cast<std::int16_t>(
                    (static_cast<std::uint16_t>(field[0]) << 8) | static_cast<std::uint8_t>(field[1]))));
                break;
            case 23:
            case 26:
            {
                if (field.size() != 4)
                    return false;
                const std::uint32_t bits = (static_cast<std::uint32_t>(static_cast<std::uint8_t>(field[0])) << 24) |
                                           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(field[1])) << 16) |
                                           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(field[2])) << 8) |
                                           static_cast<std::uint8_t>(field[3]);
                if (oid == 23)
                    values.emplace_back(static_cast<std::int64_t>(static_cast<std::int32_t>(bits)));
                else
                    values.emplace_back(static_cast<std::uint64_t>(bits));
                break;
            }
            case 20:
            {
                if (field.size() != 8)
                    return false;
                std::uint64_t bits = 0;
                for (char byte : field)
                    bits = (bits << 8) | static_cast<std::uint8_t>(byte);
                values.emplace_back(static_cast<std::int64_t>(bits));
                break;
            }
            case 700:
            {
                if (field.size() != 4)
                    return false;
                std::uint32_t bits = 0;
                for (char byte : field)
                    bits = (bits << 8) | static_cast<std::uint8_t>(byte);
                float number = 0;
                std::memcpy(&number, &bits, sizeof(number));
                values.emplace_back(static_cast<double>(number));
                break;
            }
            case 701:
            {
                if (field.size() != 8)
                    return false;
                std::uint64_t bits = 0;
                for (char byte : field)
                    bits = (bits << 8) | static_cast<std::uint8_t>(byte);
                double number = 0;
                std::memcpy(&number, &bits, sizeof(number));
                values.emplace_back(number);
                break;
            }
            case 1700:
                values.emplace_back(format_numeric(field, date_backing.emplace_back()));
                break;
            case 1082:
            case 1114:
            case 1184:
            {
                if (field.size() != (oid == 1082 ? 4u : 8u))
                    return false;
                const std::uint32_t high = (static_cast<std::uint32_t>(static_cast<std::uint8_t>(field[0])) << 24) |
                                           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(field[1])) << 16) |
                                           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(field[2])) << 8) |
                                           static_cast<std::uint8_t>(field[3]);
                const std::int32_t days = static_cast<std::int32_t>(high);
                std::string &text = date_backing.emplace_back();
                if (days == 0x7FFFFFFF)
                    text = "infinity";
                else if (static_cast<std::uint32_t>(days) == 0x80000000u)
                    text = "-infinity";
                else
                {
                    int year = 0, month = 0, day = 0;
                    days_to_civil(days, year, month, day);
                    char buffer[96];
                    if (oid == 1082)
                        std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d", year, month, day);
                    else
                    {
                        const std::uint64_t low = (static_cast<std::uint64_t>(static_cast<std::uint8_t>(field[4])) << 24) |
                                                  (static_cast<std::uint64_t>(static_cast<std::uint8_t>(field[5])) << 16) |
                                                  (static_cast<std::uint64_t>(static_cast<std::uint8_t>(field[6])) << 8) |
                                                  static_cast<std::uint8_t>(field[7]);
                        const std::uint64_t micros = (static_cast<std::uint64_t>(days) << 32) | low;
                        const long long raw_seconds = floor_div(static_cast<long long>(micros), 1000000);
                        const long long seconds = raw_seconds + 946684800LL;
                        const long long fraction = static_cast<long long>(micros) - raw_seconds * 1000000;
                        const long long civil_days = floor_div(seconds, 86400);
                        const long long seconds_of_day = seconds - civil_days * 86400;
                        days_to_civil(civil_days, year, month, day);
                        const int hour = static_cast<int>(seconds_of_day / 3600);
                        const int minute = static_cast<int>(seconds_of_day / 60 % 60);
                        const int second = static_cast<int>(seconds_of_day % 60);
                        if (oid == 1184)
                            std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d:%02d.%06lld",
                                          year, month, day, hour, minute, second, fraction);
                        else
                            std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d:%02d.%06lld",
                                          year, month, day, hour, minute, second, fraction);
                    }
                    text = buffer;
                }
                values.emplace_back(std::string_view{text});
                break;
            }
            case 1083:
            case 1266:
            {
                if (field.size() != (oid == 1083 ? 8u : 12u))
                    return false;
                const std::uint64_t micros = (static_cast<std::uint64_t>(static_cast<std::uint8_t>(field[0])) << 56) |
                                             (static_cast<std::uint64_t>(static_cast<std::uint8_t>(field[1])) << 48) |
                                             (static_cast<std::uint64_t>(static_cast<std::uint8_t>(field[2])) << 40) |
                                             (static_cast<std::uint64_t>(static_cast<std::uint8_t>(field[3])) << 32) |
                                             (static_cast<std::uint64_t>(static_cast<std::uint8_t>(field[4])) << 24) |
                                             (static_cast<std::uint64_t>(static_cast<std::uint8_t>(field[5])) << 16) |
                                             (static_cast<std::uint64_t>(static_cast<std::uint8_t>(field[6])) << 8) |
                                             static_cast<std::uint8_t>(field[7]);
                std::string &text = date_backing.emplace_back();
                if (micros == 0x7FFFFFFFFFFFFFFFull ||
                    static_cast<std::int64_t>(micros) == std::numeric_limits<std::int64_t>::min())
                    text = micros == 0x7FFFFFFFFFFFFFFFull ? "infinity" : "-infinity";
                else
                {
                    const long long value = static_cast<long long>(micros);
                    const long long seconds = floor_div(value, 1000000);
                    long long fraction = value - seconds * 1000000;
                    long long seconds_of_day = seconds % 86400;
                    if (fraction < 0)
                    {
                        --seconds_of_day;
                        fraction += 1000000;
                    }
                    if (seconds_of_day < 0)
                        seconds_of_day += 86400;
                    char buffer[96];
                    if (oid == 1083)
                        std::snprintf(buffer, sizeof(buffer), "%02lld:%02lld:%02lld.%06lld",
                                      seconds_of_day / 3600, seconds_of_day / 60 % 60, seconds_of_day % 60, fraction);
                    else
                    {
                        const std::int32_t zone = static_cast<std::int32_t>(
                            (static_cast<std::uint32_t>(static_cast<std::uint8_t>(field[8])) << 24) |
                            (static_cast<std::uint32_t>(static_cast<std::uint8_t>(field[9])) << 16) |
                            (static_cast<std::uint32_t>(static_cast<std::uint8_t>(field[10])) << 8) |
                            static_cast<std::uint8_t>(field[11]));
                        const std::int64_t iso_zone = -static_cast<std::int64_t>(zone);
                        const int zone_abs = static_cast<int>(std::min<std::int64_t>(
                            iso_zone < 0 ? -iso_zone : iso_zone, 86399));
                        char zone_buffer[24];
                        if (zone_abs % 60 != 0)
                            std::snprintf(zone_buffer, sizeof(zone_buffer), "%c%02d:%02d:%02d",
                                          iso_zone < 0 ? '-' : '+', zone_abs / 3600,
                                          zone_abs / 60 % 60, zone_abs % 60);
                        else if (zone_abs % 3600 != 0)
                            std::snprintf(zone_buffer, sizeof(zone_buffer), "%c%02d:%02d",
                                          iso_zone < 0 ? '-' : '+', zone_abs / 3600, zone_abs / 60 % 60);
                        else
                            std::snprintf(zone_buffer, sizeof(zone_buffer), "%c%02d",
                                          iso_zone < 0 ? '-' : '+', zone_abs / 3600);
                        std::snprintf(buffer, sizeof(buffer), "%02lld:%02lld:%02lld.%06lld%s",
                                      seconds_of_day / 3600, seconds_of_day / 60 % 60, seconds_of_day % 60,
                                      fraction, zone_buffer);
                    }
                    text = buffer;
                }
                values.emplace_back(std::string_view{text});
                break;
            }
            default:
                return false;
            }
        }
        else
            return false;
    }
    return offset == payload.size();
}

}// namespace

bool pg_wire_result::sqlstate_needs_reparse(std::string_view sqlstate) noexcept
{
    return sqlstate == "42P01" || sqlstate == "42703" || sqlstate == "42804";
}

bool pg_wire_result::sqlstate_is_connection_failure(std::string_view sqlstate) noexcept
{
    return sqlstate.empty() ||
           (sqlstate.size() >= 2 && sqlstate[0] == '0' && sqlstate[1] == '8');
}

bool pg_wire_result_accept_control(pg_wire_result &result, char type, std::string_view payload)
{
    if (type == 'T')
        return parse_row_description(payload, result.col_names, result.col_oids, result.col_formats);
    if (type == 'E')
    {
        parse_error_response(payload, result.error_message, result.sqlstate);
        return true;
    }
    if (type == 'C')
    {
        result.effect_num = parse_command_complete(payload);
        return true;
    }
    if (type == 'Z')
    {
        if (payload.size() != 1 || (payload[0] != 'I' && payload[0] != 'T' && payload[0] != 'E'))
            return false;
        result.transaction_status = payload[0];
        result.ready = true;
        return true;
    }
    return false;
}

bool pg_wire_result::decode_row(std::size_t index,
                                std::vector<orm::col_value_variant> &values,
                                std::vector<std::string> &date_backing) const
{
    if (index >= row_spans.size())
        return false;
    return decode_pg_row(row_payload(index), col_oids, col_formats, values, date_backing);
}

pg_wire_result::~pg_wire_result()
{
    clear();
}

pg_wire_result::pg_wire_result(pg_wire_result &&other) noexcept
    : nodes(std::move(other.nodes)),
      col_names(std::move(other.col_names)),
      col_oids(std::move(other.col_oids)),
      col_formats(std::move(other.col_formats)),
      row_spans(std::move(other.row_spans)),
      overflow(std::move(other.overflow)),
      effect_num(other.effect_num),
      transaction_status(other.transaction_status),
      ready(other.ready),
      finalized(other.finalized),
      sqlstate(std::move(other.sqlstate)),
      error_message(std::move(other.error_message))
{
    other.effect_num        = 0;
    other.transaction_status = 'I';
    other.ready             = false;
    other.finalized         = false;
}

pg_wire_result &pg_wire_result::operator=(pg_wire_result &&other) noexcept
{
    if (this != &other)
    {
        clear();
        nodes              = std::move(other.nodes);
        col_names          = std::move(other.col_names);
        col_oids           = std::move(other.col_oids);
        col_formats        = std::move(other.col_formats);
        row_spans          = std::move(other.row_spans);
        overflow           = std::move(other.overflow);
        effect_num         = other.effect_num;
        transaction_status = other.transaction_status;
        ready              = other.ready;
        finalized          = other.finalized;
        sqlstate           = std::move(other.sqlstate);
        error_message      = std::move(other.error_message);

        other.effect_num        = 0;
        other.transaction_status = 'I';
        other.ready             = false;
        other.finalized         = false;
    }
    return *this;
}

void pg_wire_result::clear()
{
    nodes.release();
    col_names.clear();
    col_oids.clear();
    col_formats.clear();
    row_spans.clear();
    overflow.clear();
    effect_num        = 0;
    transaction_status = 'I';
    ready             = false;
    finalized         = false;
    sqlstate.clear();
    error_message.clear();
}

std::string_view pg_wire_result::row_payload(std::size_t index) const
{
    if (index >= row_spans.size())
        return {};
    const pg_wire_row_span &span = row_spans[index];
    if (span.node)
    {
        if (span.offset > span.node->used || span.size > span.node->used - span.offset)
            return {};
        return {reinterpret_cast<const char *>(span.node->bytes.data() + span.offset), span.size};
    }
    if (span.offset > overflow.size() || span.size > overflow.size() - span.offset)
        return {};
    return {reinterpret_cast<const char *>(overflow.data() + span.offset), span.size};
}

bool pg_wire_result::finalize(std::string &error)
{
    error.clear();
    if (finalized)
        return ready;

    row_spans.clear();
    overflow.clear();
    effect_num        = 0;
    transaction_status = 'I';
    ready             = false;
    sqlstate.clear();
    error_message.clear();

    // 暖查询没有 RowDescription，col_* 由 collector 从 prepared cache 预填。
    wire::wire_byte_cursor cursor(nodes);
    std::size_t consumed = 0;
    bool saw_data        = false;
    while (consumed < nodes.total_bytes())
    {
        std::uint8_t type = 0;
        std::uint32_t length = 0;
        if (!cursor.read(type) || !read_u32(cursor, length))
        {
            error = "truncated PostgreSQL frame header";
            finalized = true;
            return false;
        }
        if (length < 4)
        {
            error = "invalid PostgreSQL frame length";
            finalized = true;
            return false;
        }
        const std::size_t payload_size = static_cast<std::size_t>(length) - 4;
        if (payload_size > nodes.total_bytes() - consumed - 5)
        {
            error = "truncated PostgreSQL frame payload";
            finalized = true;
            return false;
        }

        const wire::wire_node *payload_node  = cursor.node();
        const std::size_t payload_offset     = cursor.offset();
        const bool contiguous = payload_node &&
                                payload_offset <= payload_node->used &&
                                payload_size <= payload_node->used - payload_offset;

        if (type == 'D')
        {
            if (!saw_data && col_oids.empty())
            {
                error = "DataRow without RowDescription";
                finalized = true;
                return false;
            }
            if (payload_size < 2)
            {
                error = "malformed DataRow payload";
                finalized = true;
                return false;
            }
            pg_wire_row_span span;
            span.size = payload_size;
            if (contiguous)
            {
                span.node   = payload_node;
                span.offset = payload_offset;
                if (!cursor.skip(payload_size))
                {
                    error = "truncated DataRow payload";
                    finalized = true;
                    return false;
                }
            }
            else
            {
                span.offset = overflow.size();
                overflow.resize(span.offset + payload_size);
                if (!cursor.read(overflow.data() + span.offset, payload_size))
                {
                    error = "truncated cross-node DataRow payload";
                    finalized = true;
                    return false;
                }
            }
            row_spans.push_back(span);
        }
        else if (type == 'T' || type == 'E' || type == 'C' || type == 'Z')
        {
            std::string payload(payload_size, '\0');
            if (!cursor.read(payload.data(), payload.size()))
            {
                error = "truncated PostgreSQL control frame";
                finalized = true;
                return false;
            }
            if (type == 'T')
            {
                if (!parse_row_description(payload, col_names, col_oids, col_formats))
                {
                    error = "malformed RowDescription payload";
                    finalized = true;
                    return false;
                }
                saw_data = true;
            }
            else if (type == 'E')
            {
                parse_error_response(payload, error_message, sqlstate);
            }
            else if (type == 'C')
            {
                effect_num = parse_command_complete(payload);
            }
            else
            {
                if (payload_size != 1 ||
                    (payload[0] != 'I' && payload[0] != 'T' && payload[0] != 'E'))
                {
                    error = "invalid ReadyForQuery payload";
                    finalized = true;
                    return false;
                }
                consumed += 5 + payload_size;
                if (consumed != nodes.total_bytes())
                {
                    error = "bytes after ReadyForQuery";
                    finalized = true;
                    return false;
                }
                transaction_status = payload[0];
                ready = true;
                break;
            }
        }
        else if (type == 'G' || type == 'H' || type == 'd' || type == 'c')
        {
            error = "COPY is not supported by pg_wire_result";
            finalized = true;
            return false;
        }
        else if (!cursor.skip(payload_size))
        {
            error = "truncated PostgreSQL frame payload";
            finalized = true;
            return false;
        }

        consumed += 5 + payload_size;
    }

    finalized = true;
    if (!ready)
        error = "ReadyForQuery not received";
    return ready;
}

}// namespace orm
