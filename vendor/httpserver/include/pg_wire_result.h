#ifndef PAOZHU_PG_WIRE_RESULT_H
#define PAOZHU_PG_WIRE_RESULT_H

#include "orm_common.h"
#include "wire_buffer_pool.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace orm
{

struct pg_wire_row_span
{
    const wire::wire_node *node = nullptr;
    std::size_t offset           = 0;
    std::size_t size             = 0;
};

struct pg_wire_result
{
    friend bool pg_wire_result_accept_control(pg_wire_result &result, char type,
                                             std::string_view payload);

    wire::wire_node_chain nodes;
    std::vector<std::string> col_names;
    std::vector<std::uint32_t> col_oids;
    std::vector<std::uint16_t> col_formats;
    std::vector<pg_wire_row_span> row_spans;
    std::vector<std::uint8_t> overflow;

    unsigned int effect_num = 0;
    char transaction_status  = 'I';
    bool ready               = false;
    bool finalized           = false;
    std::string sqlstate;
    std::string error_message;

    pg_wire_result() = default;
    ~pg_wire_result();

    pg_wire_result(const pg_wire_result &)            = delete;
    pg_wire_result &operator=(const pg_wire_result &) = delete;
    pg_wire_result(pg_wire_result &&other) noexcept;
    pg_wire_result &operator=(pg_wire_result &&other) noexcept;

    std::size_t row_count() const noexcept { return row_spans.size(); }
    std::size_t byte_count() const noexcept { return nodes.total_bytes(); }

    static bool sqlstate_needs_reparse(std::string_view sqlstate) noexcept;
    static bool sqlstate_is_connection_failure(std::string_view sqlstate) noexcept;

    void clear();
    bool finalize(std::string &error);
    std::string_view row_payload(std::size_t index) const;
    bool decode_row(std::size_t index,
                    std::vector<orm::col_value_variant> &values,
                    std::vector<std::string> &date_backing) const;

    template <typename Handler>
    bool consume(Handler &&handler, std::string &error)
    {
        struct release_guard
        {
            pg_wire_result *result;
            ~release_guard() { result->clear(); }
        } release{this};

        error.clear();
        if (!finalized && !finalize(error))
            return false;
        if (!ready)
        {
            if (error.empty())
                error = "pg_wire_result::consume: result is not complete";
            return false;
        }

        std::vector<orm::col_value_variant> values;
        std::vector<std::string> date_backing;
        for (std::size_t i = 0; i < row_spans.size(); ++i)
        {
            if (!decode_row(i, values, date_backing))
            {
                error = "pg_wire_result::consume: malformed DataRow payload";
                return false;
            }
            if (!handler(i, values, date_backing))
                break;
        }
        return true;
    }
};

}// namespace orm

#endif
