#ifndef PAOZHU_PG_WIRE_COLLECT_H
#define PAOZHU_PG_WIRE_COLLECT_H

#include "pg_prepared_cache.h"
#include "pg_wire_result.h"

#include <algorithm>
#include <array>
#include <asio.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "request.h"

namespace orm
{

class pg_frame_scanner
{
  public:
    bool done() const noexcept { return ready_seen_ && header_used_ == 0 && payload_remaining_ == 0; }
    bool ready_seen() const noexcept { return ready_seen_; }
    std::size_t result_bytes() const noexcept { return ready_seen_ ? result_bytes_ : consumed_; }

    template <typename Handler>
    bool feed(const std::uint8_t *data, std::size_t size, std::string &error, Handler &&handler)
    {
        while (size != 0 || (header_used_ == 5 && payload_remaining_ == 0))
        {
            if (header_used_ < 5)
            {
                const std::size_t count = std::min(size, 5 - header_used_);
                std::memcpy(header_.data() + header_used_, data, count);
                header_used_ += count;
                consumed_ += count;
                data += count;
                size -= count;
                if (ready_seen_ && header_used_ != 0 &&
                    !is_async_type(static_cast<char>(header_[0])))
                {
                    error = "unexpected PostgreSQL frame after ReadyForQuery";
                    return false;
                }
                if (header_used_ < 5)
                    continue;

                type_ = static_cast<char>(header_[0]);
                const std::uint32_t length = (static_cast<std::uint32_t>(header_[1]) << 24) |
                                             (static_cast<std::uint32_t>(header_[2]) << 16) |
                                             (static_cast<std::uint32_t>(header_[3]) << 8) |
                                             header_[4];
                if (length < 4)
                {
                    error = "invalid PostgreSQL frame length: type=" + std::string(1, type_) +
                            " length=" + std::to_string(length);
                    return false;
                }
                payload_remaining_ = static_cast<std::size_t>(length) - 4;
                if (payload_remaining_ > max_wire_result_bytes)
                {
                    error = "PostgreSQL frame exceeds 16MB limit";
                    return false;
                }
                if (type_ == 'Z' && payload_remaining_ != 1)
                {
                    error = "invalid ReadyForQuery payload";
                    return false;
                }
                if (is_control_type(type_) || is_async_type(type_))
                {
                    control_payload_.resize(payload_remaining_);
                    control_used_ = 0;
                }
            }

            if (payload_remaining_ != 0)
            {
                const std::size_t count = std::min(size, payload_remaining_);
                if (is_control_type(type_) || is_async_type(type_))
                {
                    std::memcpy(control_payload_.data() + control_used_, data, count);
                    control_used_ += count;
                }
                consumed_ += count;
                data += count;
                size -= count;
                payload_remaining_ -= count;
                if (payload_remaining_ != 0)
                    continue;
            }

            if (ready_seen_ || is_async_type(type_))
            {
                const std::string_view payload(reinterpret_cast<const char *>(control_payload_.data()),
                                               control_payload_.size());
                if (!valid_async_payload(type_, payload, error))
                    return false;
            }
            else if (is_control_type(type_))
            {
                const std::string_view payload(reinterpret_cast<const char *>(control_payload_.data()),
                                               control_payload_.size());
                if (type_ == 'Z' &&
                    (payload.size() != 1 || (payload[0] != 'I' && payload[0] != 'T' && payload[0] != 'E')))
                {
                    error = "invalid ReadyForQuery status";
                    return false;
                }
                if (!handler(type_, payload, error))
                    return false;
                if (type_ == 'Z')
                {
                    ready_seen_   = true;
                    result_bytes_ = consumed_;
                }
            }
            else if (type_ == 'G' || type_ == 'H' || type_ == 'd' || type_ == 'c')
            {
                error = "COPY is not supported by pg_wire_result";
                return false;
            }
            header_used_       = 0;
            control_used_      = 0;
            payload_remaining_ = 0;
        }
        return true;
    }

  private:
    static constexpr std::size_t max_wire_result_bytes = 16u * 1024u * 1024u;

    static bool is_control_type(char type) noexcept
    {
        return type == 'T' || type == 'E' || type == 'C' || type == 'Z';
    }

    static bool is_async_type(char type) noexcept
    {
        return type == 'A' || type == 'S' || type == 'N';
    }

    static bool valid_async_payload(char type, std::string_view payload, std::string &error)
    {
        if (type == 'A')
        {
            if (payload.size() < 6)
            {
                error = "malformed NotificationResponse payload";
                return false;
            }
            const std::size_t channel_end = payload.find('\0', 4);
            if (channel_end == std::string_view::npos || channel_end + 1 >= payload.size() ||
                payload.find('\0', channel_end + 1) != payload.size() - 1)
            {
                error = "malformed NotificationResponse payload";
                return false;
            }
            return true;
        }
        if (type == 'S')
        {
            const std::size_t name_end = payload.find('\0');
            if (name_end == std::string_view::npos || name_end == 0 || name_end + 1 >= payload.size() ||
                payload.find('\0', name_end + 1) != payload.size() - 1)
            {
                error = "malformed ParameterStatus payload";
                return false;
            }
            return true;
        }
        if (payload.empty() || payload.back() != '\0')
        {
            error = "malformed NoticeResponse payload";
            return false;
        }
        std::size_t offset = 0;
        while (offset < payload.size())
        {
            const char field = payload[offset++];
            if (field == '\0')
                return offset == payload.size();
            const std::size_t end = payload.find('\0', offset);
            if (end == std::string_view::npos)
                break;
            offset = end + 1;
        }
        error = "malformed NoticeResponse payload";
        return false;
    }

    std::array<std::uint8_t, 5> header_{};
    std::vector<std::uint8_t> control_payload_;
    std::size_t header_used_        = 0;
    std::size_t control_used_       = 0;
    std::size_t payload_remaining_  = 0;
    std::size_t consumed_           = 0;
    std::size_t result_bytes_       = 0;
    char type_                      = 0;
    bool ready_seen_                = false;
};

asio::awaitable<unsigned int> pg_async_fetch_prepared_wire(
    pg_conn_base &conn,
    pg_prepared_cache &cache,
    const std::string &sql,
    const std::vector<http::obj_val> &params,
    const pg_prepared_weak_ptr &preferred,
    pg_wire_result &out,
    pg_prepared_weak_ptr &used_prepared);

}// namespace orm

#endif
