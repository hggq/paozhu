#include "pg_wire_collect.h"

#include "pg_conn.h"
#include "wire_buffer_pool.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <exception>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace orm
{
namespace
{

constexpr std::size_t max_wire_result_bytes = 16u * 1024u * 1024u;

void append_i16(std::string &out, std::int16_t value)
{
    out.push_back(static_cast<char>(static_cast<std::uint16_t>(value) >> 8));
    out.push_back(static_cast<char>(value));
}

void append_i32(std::string &out, std::int32_t value)
{
    const auto value_u = static_cast<std::uint32_t>(value);
    out.push_back(static_cast<char>(value_u >> 24));
    out.push_back(static_cast<char>(value_u >> 16));
    out.push_back(static_cast<char>(value_u >> 8));
    out.push_back(static_cast<char>(value_u));
}

void append_string(std::string &out, std::string_view value)
{
    out.append(value);
    out.push_back('\0');
}

void append_frame(std::string &out, char type, std::string_view payload)
{
    out.push_back(type);
    append_i32(out, static_cast<std::int32_t>(payload.size() + 4));
    out.append(payload);
}

std::string object_to_text(const http::obj_val &value)
{
    switch (value.get_type())
    {
    case http::obj_type::NIL: return {};
    case http::obj_type::INT:
    case http::obj_type::LONG: return std::to_string(value.lval);
    case http::obj_type::UINT:
    case http::obj_type::ULONG: return std::to_string(value.uval);
    case http::obj_type::DOUBLE:
    {
        char buffer[64];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value.dval,
                                          std::chars_format::general);
        if (result.ec == std::errc{})
            return {buffer, static_cast<std::size_t>(result.ptr - buffer)};
        return {};
    }
    case http::obj_type::BOOL: return value.lval ? "t" : "f";
    case http::obj_type::STRING: return value.str_;
    default: return value.str_;
    }
}

bool binary_decodable(std::uint32_t oid)
{
    switch (oid)
    {
    case 16:
    case 20:
    case 21:
    case 23:
    case 26:
    case 700:
    case 701:
    case 1700:
    case 1082:
    case 1083:
    case 1114:
    case 1184:
    case 1266: return true;
    default: return false;
    }
}

void append_bind(std::string &out,
                 const std::string &stmt_name,
                 const std::vector<http::obj_val> &params,
                 const std::vector<std::uint16_t> &result_formats)
{
    std::string payload;
    append_string(payload, "");
    append_string(payload, stmt_name);
    append_i16(payload, 0);
    append_i16(payload, static_cast<std::int16_t>(params.size()));
    for (const auto &param : params)
    {
        if (param.get_type() == http::obj_type::NIL)
        {
            append_i32(payload, -1);
            continue;
        }
        const std::string text = object_to_text(param);
        append_i32(payload, static_cast<std::int32_t>(text.size()));
        payload.append(text);
    }
    if (result_formats.empty())
    {
        append_i16(payload, 0);
    }
    else
    {
        append_i16(payload, static_cast<std::int16_t>(result_formats.size()));
        for (std::uint16_t format : result_formats)
            append_i16(payload, static_cast<std::int16_t>(format));
    }
    append_frame(out, 'B', payload);
}

void append_execute_sync(std::string &out)
{
    std::string payload;
    append_string(payload, "");
    append_i32(payload, 0);
    append_frame(out, 'E', payload);

    payload.clear();
    payload.push_back('P');
    append_string(payload, "");
    append_frame(out, 'C', payload);
    append_frame(out, 'S', "");
}

void build_cold(std::string &out,
                const std::string &stmt_name,
                const std::string &sql,
                const std::vector<http::obj_val> &params,
                const std::vector<std::string> &close_targets)
{
    for (const auto &target : close_targets)
    {
        std::string payload;
        payload.push_back('S');
        append_string(payload, target);
        append_frame(out, 'C', payload);
    }

    std::string payload;
    append_string(payload, stmt_name);
    append_string(payload, sql);
    append_i16(payload, 0);
    append_frame(out, 'P', payload);

    append_bind(out, stmt_name, params, {});

    payload.clear();
    payload.push_back('P');
    append_string(payload, "");
    append_frame(out, 'D', payload);
    append_execute_sync(out);
}

void build_warm(std::string &out,
                const std::string &stmt_name,
                const std::vector<http::obj_val> &params,
                const std::vector<std::uint16_t> &result_formats)
{
    append_bind(out, stmt_name, params, result_formats);
    append_execute_sync(out);
}

asio::awaitable<bool> async_write_all(pg_conn_base &conn, const std::string &buffer)
{
    if (conn.isclose || !conn.conn_link)
        co_return false;
    try
    {
        asio::error_code ec;
        std::size_t written = 0;
        if (conn.conn_link->sock_type == 1)
        {
            std::tie(ec, written) = co_await asio::async_write(
                *conn.conn_link->socket, asio::buffer(buffer), asio::as_tuple(asio::use_awaitable));
        }
        else if (conn.conn_link->sock_type == 2)
        {
            std::tie(ec, written) = co_await asio::async_write(
                *conn.conn_link->sslsocket, asio::buffer(buffer), asio::as_tuple(asio::use_awaitable));
        }
        else if (conn.conn_link->sock_type == 3)
        {
            std::tie(ec, written) = co_await asio::async_write(
                *conn.conn_link->localsocket, asio::buffer(buffer), asio::as_tuple(asio::use_awaitable));
        }
        else
        {
            co_return false;
        }
        conn.conn_link->ec = ec;
        if (ec || written != buffer.size())
        {
            conn.error_code = 20;
            conn.error_msg = ec ? ec.message() : "short PostgreSQL write";
            co_return false;
        }
        ++conn.query_num;
        co_return true;
    }
    catch (const std::exception &error)
    {
        conn.error_code = 20;
        conn.error_msg = error.what();
        co_return false;
    }
}

class pg_frame_scanner
{
  public:
    bool done() const noexcept { return done_; }

    template <typename Handler>
    bool feed(const std::uint8_t *data, std::size_t size, std::string &error, Handler &&handler)
    {
        while (size != 0 || (header_used_ == 5 && payload_remaining_ == 0))
        {
            if (done_)
            {
                error = "bytes after ReadyForQuery";
                return false;
            }
            if (header_used_ < 5)
            {
                const std::size_t count = std::min(size, 5 - header_used_);
                std::memcpy(header_.data() + header_used_, data, count);
                header_used_ += count;
                data += count;
                size -= count;
                if (header_used_ < 5)
                    continue;

                type_ = static_cast<char>(header_[0]);
                const std::uint32_t length = (static_cast<std::uint32_t>(header_[1]) << 24) |
                                             (static_cast<std::uint32_t>(header_[2]) << 16) |
                                             (static_cast<std::uint32_t>(header_[3]) << 8) |
                                             header_[4];
                if (length < 4)
                {
                    error = "invalid PostgreSQL frame length";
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
                if (type_ == 'T' || type_ == 'E' || type_ == 'C' || type_ == 'Z')
                {
                    control_payload_.resize(payload_remaining_);
                    control_used_ = 0;
                }
            }

            if (payload_remaining_ != 0)
            {
                const std::size_t count = std::min(size, payload_remaining_);
                if (type_ == 'T' || type_ == 'E' || type_ == 'C' || type_ == 'Z')
                    std::memcpy(control_payload_.data() + control_used_, data, count);
                data += count;
                size -= count;
                payload_remaining_ -= count;
                control_used_ += count;
                if (payload_remaining_ != 0)
                    continue;
            }

            if (type_ == 'T' || type_ == 'E' || type_ == 'C' || type_ == 'Z')
            {
                const std::string_view payload(reinterpret_cast<const char *>(control_payload_.data()),
                                               control_payload_.size());
                if (type_ == 'Z' && (payload.empty() ||
                    (payload[0] != 'I' && payload[0] != 'T' && payload[0] != 'E')))
                {
                    error = "invalid ReadyForQuery status";
                    return false;
                }
                if (!handler(type_, payload, error))
                    return false;
                if (type_ == 'Z')
                {
                    done_ = true;
                    if (size != 0)
                    {
                        error = "bytes after ReadyForQuery";
                        return false;
                    }
                }
            }
            else if (type_ == 'G' || type_ == 'H' || type_ == 'd' || type_ == 'c')
            {
                error = "COPY is not supported by pg_wire_result";
                return false;
            }
            header_used_ = 0;
            control_used_ = 0;
        }
        return true;
    }

  private:
    std::array<std::uint8_t, 5> header_{};
    std::vector<std::uint8_t> control_payload_;
    std::size_t header_used_ = 0;
    std::size_t control_used_ = 0;
    std::size_t payload_remaining_ = 0;
    char type_ = 0;
    bool done_ = false;
};

bool sqlstate_needs_reparse(const std::string &sqlstate)
{
    return sqlstate == "42P01" || sqlstate == "42703" || sqlstate == "42804" ||
           sqlstate == "42601" || sqlstate == "42P07" || sqlstate == "0A000" ||
           sqlstate == "26000";
}

bool sqlstate_is_transient(const std::string &sqlstate)
{
    return sqlstate == "08P01" ||
           (sqlstate.size() >= 2 && sqlstate[0] == '0' && sqlstate[1] == '8');
}

void update_entry_meta(const std::shared_ptr<pg_prepared_entry> &entry,
                       const pg_wire_result &result)
{
    entry->meta.col_oids = result.col_oids;
    entry->meta.col_formats = result.col_formats;
    entry->meta.col_names = result.col_names;
    entry->meta.request_formats.resize(result.col_oids.size());
    for (std::size_t i = 0; i < result.col_oids.size(); ++i)
        entry->meta.request_formats[i] = binary_decodable(result.col_oids[i]) ? 1 : 0;
    entry->meta.has_metadata = true;
    entry->meta.needs_reparse = false;
}

void fail_connection(pg_conn_base &conn, pg_wire_result &out, pg_prepared_cache &cache,
                     const std::string &message, unsigned short code)
{
    conn.error_msg = message;
    conn.error_code = code;
    conn.hard_close();
    cache.reset_session();
    out.clear();
}

}// namespace

asio::awaitable<unsigned int> pg_async_fetch_prepared_wire(
    pg_conn_base &conn,
    pg_prepared_cache &cache,
    const std::string &sql,
    const std::vector<http::obj_val> &params,
    const pg_prepared_weak_ptr &preferred,
    pg_wire_result &out,
    pg_prepared_weak_ptr &used_prepared)
{
    const pg_prepared_weak_ptr preferred_copy = preferred;
    used_prepared.reset();
    out.clear();
    out.nodes.set_pool(&wire::wire_buffer_pool::instance());

    if (conn.isclose || !conn.conn_link)
    {
        conn.error_msg = "PostgreSQL connection is closed";
        conn.error_code = 21;
        co_return 0;
    }
    if (params.size() > 65535)
    {
        conn.error_msg = "too many PostgreSQL parameters";
        conn.error_code = 8;
        co_return 0;
    }

    pg_prepared_meta pending_close;
    for (unsigned int attempt = 0; attempt < 2; ++attempt)
    {
        conn.error_msg.clear();
        conn.error_code = 0;
        conn.notices_.clear();
        out.clear();

        auto lookup = cache.resolve(sql, attempt == 0 ? preferred : pg_prepared_weak_ptr{},
                                    cache.session_generation());
        const bool warm = lookup.entry && lookup.entry->meta.has_metadata &&
                          !lookup.entry->meta.needs_reparse;
        std::shared_ptr<pg_prepared_entry> entry;
        std::vector<std::string> close_targets;

        if (warm)
        {
            entry = std::move(lookup.entry);
            out.col_names = entry->meta.col_names;
            out.col_oids = entry->meta.col_oids;
            out.col_formats = entry->meta.request_formats;
        }
        else
        {
            if (lookup.entry)
            {
                pending_close = lookup.entry->meta;
                cache.erase(sql);
            }
            if (!pending_close.stmt_name.empty())
            {
                close_targets.push_back(pending_close.stmt_name);
                pending_close = {};
            }

            pg_prepared_meta evicted;
            entry = cache.create(sql, &evicted);
            if (!evicted.stmt_name.empty())
                close_targets.push_back(evicted.stmt_name);
        }

        std::string send_buffer;
        if (warm)
        {
            build_warm(send_buffer, entry->meta.stmt_name, params, entry->meta.request_formats);
        }
        else
        {
            build_cold(send_buffer, entry->meta.stmt_name, sql, params, close_targets);
        }

        if (!co_await async_write_all(conn, send_buffer))
        {
            cache.erase(sql);
            fail_connection(conn, out, cache, "Extended Query async write failed", 20);
            co_return 0;
        }

        pg_frame_scanner scanner;
        std::string scanner_error;
        bool read_ok = true;
        while (!scanner.done())
        {
            out.nodes.ensure_tail();
            wire::wire_node *tail = out.nodes.tail();
            const std::size_t remaining = max_wire_result_bytes - out.nodes.total_bytes();
            if (remaining == 0)
            {
                fail_connection(conn, out, cache, "pg_wire_result exceeds 16MB limit", 8);
                co_return 0;
            }
            const std::size_t capacity = std::min(remaining, wire::node_bytes - tail->used);
            asio::error_code ec;
            std::size_t count = 0;
            try
            {
                if (conn.conn_link->sock_type == 1)
                {
                    std::tie(ec, count) = co_await conn.conn_link->socket->async_read_some(
                        asio::buffer(tail->bytes.data() + tail->used, capacity),
                        asio::as_tuple(asio::use_awaitable));
                }
                else if (conn.conn_link->sock_type == 2)
                {
                    std::tie(ec, count) = co_await conn.conn_link->sslsocket->async_read_some(
                        asio::buffer(tail->bytes.data() + tail->used, capacity),
                        asio::as_tuple(asio::use_awaitable));
                }
                else if (conn.conn_link->sock_type == 3)
                {
                    std::tie(ec, count) = co_await conn.conn_link->localsocket->async_read_some(
                        asio::buffer(tail->bytes.data() + tail->used, capacity),
                        asio::as_tuple(asio::use_awaitable));
                }
                else
                {
                    ec = asio::error::operation_not_supported;
                }
            }
            catch (const std::exception &error)
            {
                fail_connection(conn, out, cache, error.what(), 21);
                co_return 0;
            }

            conn.conn_link->ec = ec;
            if (ec || count == 0)
            {
                fail_connection(conn, out, cache, ec ? ec.message() : "async read failed", 21);
                co_return 0;
            }
            out.nodes.commit(count);
            if (!scanner.feed(tail->bytes.data() + tail->used - count, count, scanner_error,
                              [&](char type, std::string_view payload, std::string &frame_error)
                              {
                                  if (pg_wire_result_accept_control(out, type, payload))
                                      return true;
                                  frame_error = "malformed PostgreSQL control frame";
                                  return false;
                              }))
            {
                read_ok = false;
                break;
            }
        }

        if (!read_ok)
        {
            fail_connection(conn, out, cache, scanner_error, 26);
            co_return 0;
        }

        conn.set_wire_transaction_status(out.transaction_status);
        if (!out.error_message.empty())
        {
            conn.error_msg = out.error_message;
            conn.error_code = 22;
            const bool reparse = sqlstate_needs_reparse(out.sqlstate) ||
                                 sqlstate_is_transient(out.sqlstate) || out.sqlstate.empty();
            if (warm && reparse)
            {
                pending_close = entry->meta;
                cache.erase(sql);
                continue;
            }
            if (!warm && !entry->meta.has_metadata)
                entry->meta.needs_reparse = true;
            out.clear();
            co_return 0;
        }

        update_entry_meta(entry, out);
        used_prepared = cache.handle_for(entry);
        co_return out.effect_num;
    }

    conn.error_msg = "PostgreSQL prepared query failed after cold retry";
    conn.error_code = 22;
    out.clear();
    co_return 0;
}

}// namespace orm
