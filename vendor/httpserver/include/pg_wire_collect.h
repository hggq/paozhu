#ifndef PAOZHU_PG_WIRE_COLLECT_H
#define PAOZHU_PG_WIRE_COLLECT_H

#include "pg_prepared_cache.h"
#include "pg_wire_result.h"

#include <asio.hpp>
#include <cstdint>
#include <string>
#include <vector>

#include "request.h"

namespace orm
{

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
