#ifndef _ORM_QUERY_H
#define _ORM_QUERY_H
/*
 * @Author: 黄自权 Huang ziqun
 * @Date:   2026-06-18
 */
#include <iostream>
#include <memory>
#include <string>
#include <map>
#include <utility>
#include <tuple>
#include <asio.hpp>
#include <asio/ssl.hpp>
#include <asio/io_context.hpp>
#include "unicode.h"
#include "mysql_conn.h"
#include "pg_conn.h"
#include "sqlite_conn.h"
#include "orm_conn_pool.h"
#include "orm_connect_mar.h"
#include "pg_wire_result.h"
#include "pg_wire_collect.h"

#include <array>
#include <charconv>
#include <cmath>
#include <string_view>
#include <variant>

namespace orm
{

// 预置查询 → JSON 直写，适合前端 serverless 场景。
// 不落任何中间结构体：wire 行解码后直接把值写进输出串，json/jsonb/numeric 列原样
// append，不解析、不重编码。形状完全由 SQL 决定 —— 列名即 JSON key，列名里的 '.'
// 展开成嵌套对象（rating_score AS "rating.score" → "rating":{"score":...}）。
namespace pg_json
{
    constexpr std::uint32_t oid_bool    = 16;
    constexpr std::uint32_t oid_json    = 114;
    constexpr std::uint32_t oid_jsonb   = 3802;
    constexpr std::uint32_t oid_numeric = 1700;

    inline void append_escaped_body(std::string &out, std::string_view value)
    {
        static constexpr std::array<unsigned char, 256> need_escape = [] {
            std::array<unsigned char, 256> table{};
            for (unsigned int ch = 0; ch < 0x20; ++ch)
                table[ch] = 1;
            table[static_cast<unsigned char>('"')]  = 1;
            table[static_cast<unsigned char>('\\')] = 1;
            return table;
        }();

        const char *const begin = value.data();
        const char *const end   = begin + value.size();
        const char *run         = begin;
        for (const char *p = begin; p != end; ++p)
        {
            const unsigned char ch = static_cast<unsigned char>(*p);
            if (need_escape[ch] == 0)
                continue;
            out.append(run, static_cast<std::size_t>(p - run));
            switch (ch)
            {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                static constexpr char hex[] = "0123456789abcdef";
                out += "\\u00";
                out.push_back(hex[(ch >> 4) & 0x0F]);
                out.push_back(hex[ch & 0x0F]);
                break;
            }
            run = p + 1;
        }
        out.append(run, static_cast<std::size_t>(end - run));
    }

    inline void append_string(std::string &out, std::string_view value)
    {
        out.push_back('"');
        append_escaped_body(out, value);
        out.push_back('"');
    }

    inline void append_key(std::string &out, std::string_view key)
    {
        append_string(out, key);
        out.push_back(':');
    }

    inline void append_int(std::string &out, std::int64_t value)
    {
        char buffer[24];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
        out.append(buffer, static_cast<std::size_t>(result.ptr - buffer));
    }

    inline void append_uint(std::string &out, std::uint64_t value)
    {
        char buffer[24];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
        out.append(buffer, static_cast<std::size_t>(result.ptr - buffer));
    }

    inline void append_double(std::string &out, double value)
    {
        if (!std::isfinite(value))
        {
            out += "null";
            return;
        }
        char buffer[40];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
        out.append(buffer, static_cast<std::size_t>(result.ptr - buffer));
    }

    inline bool append_value(std::string &out, const col_value_variant &value, std::uint32_t oid)
    {
        if (std::get_if<std::monostate>(&value) != nullptr)
        {
            out += "null";
            return true;
        }
        if (oid == oid_bool)
        {
            const auto *number = std::get_if<std::int64_t>(&value);
            if (number == nullptr)
                return false;
            out += (*number != 0) ? "true" : "false";
            return true;
        }
        if (oid == oid_json || oid == oid_jsonb || oid == oid_numeric)
        {
            const auto *text = std::get_if<std::string_view>(&value);
            if (text == nullptr)
                return false;
            if (text->empty())
            {
                out += "null";
                return true;
            }
            out.append(text->data(), text->size());
            return true;
        }
        if (const auto *number = std::get_if<std::int64_t>(&value))
        {
            append_int(out, *number);
            return true;
        }
        if (const auto *number = std::get_if<std::uint64_t>(&value))
        {
            append_uint(out, *number);
            return true;
        }
        if (const auto *number = std::get_if<double>(&value))
        {
            append_double(out, *number);
            return true;
        }
        if (const auto *text = std::get_if<std::string_view>(&value))
        {
            append_string(out, *text);
            return true;
        }
        return false;
    }

    // 每列的固定文本：close 闭合离开的上级对象，prefix 是逗号/上级 key/{/本列 key/冒号。
    // 结构只由列序决定，一次查询算一次，逐行只做拼接。
    struct column_plan
    {
        std::string close;
        std::string prefix;
    };

    inline bool build_plan(const pg_wire_result &rs, std::vector<column_plan> &plan, std::string &tail)
    {
        const std::size_t columns = rs.col_names.size();
        if (columns == 0 || rs.col_oids.size() != columns || rs.col_formats.size() != columns)
            return false;

        plan.clear();
        plan.reserve(columns);

        std::vector<std::string_view> open_path;
        std::vector<bool> has_item(1, false);
        std::vector<std::string_view> segments;

        for (std::size_t i = 0; i < columns; ++i)
        {
            const std::string_view name = rs.col_names[i];
            const std::size_t dot       = name.rfind('.');
            const std::string_view leaf = (dot == std::string_view::npos) ? name : name.substr(dot + 1);

            segments.clear();
            if (dot != std::string_view::npos)
            {
                std::string_view rest = name.substr(0, dot);
                while (!rest.empty())
                {
                    const std::size_t sep = rest.find('.');
                    if (sep == std::string_view::npos)
                    {
                        segments.push_back(rest);
                        break;
                    }
                    segments.push_back(rest.substr(0, sep));
                    rest.remove_prefix(sep + 1);
                }
            }

            column_plan column;
            std::size_t common = 0;
            while (common < open_path.size() && common < segments.size() &&
                   open_path[common] == segments[common])
            {
                ++common;
            }
            for (std::size_t depth = open_path.size(); depth > common; --depth)
            {
                column.close.push_back('}');
                open_path.pop_back();
                has_item.pop_back();
            }
            for (std::size_t s = common; s < segments.size(); ++s)
            {
                if (has_item.back())
                    column.prefix.push_back(',');
                append_key(column.prefix, segments[s]);
                column.prefix.push_back('{');
                has_item.back() = true;
                has_item.push_back(false);
                open_path.push_back(segments[s]);
            }
            if (has_item.back())
                column.prefix.push_back(',');
            append_key(column.prefix, leaf);
            has_item.back() = true;
            plan.push_back(std::move(column));
        }

        tail.assign(open_path.size() + 1, '}');
        return true;
    }

    // 输出纯数组 [...]，不带外层壳。
    inline bool append_rows(std::string &out, const pg_wire_result &rs)
    {
        std::vector<column_plan> plan;
        std::string tail;
        if (!build_plan(rs, plan, tail))
            return false;

        std::vector<col_value_variant> values;
        std::vector<std::string> date_backing;
        const std::size_t rows = rs.row_count();

        out.push_back('[');
        const std::size_t first_row_begin = out.size();
        for (std::size_t row = 0; row < rows; ++row)
        {
            if (!rs.decode_row(row, values, date_backing) || values.size() != plan.size())
                return false;
            if (row > 0)
                out.push_back(',');
            out.push_back('{');
            for (std::size_t col = 0; col < plan.size(); ++col)
            {
                out += plan[col].close;
                out += plan[col].prefix;
                if (!append_value(out, values[col], rs.col_oids[col]))
                    return false;
            }
            out += tail;
            if (row == 0 && rows > 1)
            {
                const std::size_t row_bytes = out.size() - first_row_begin;
                out.reserve(out.size() + row_bytes * (rows - 1));
            }
        }
        out.push_back(']');
        return true;
    }
}  // namespace pg_json

class db_conn : std::enable_shared_from_this<db_conn>
{
  public:
    db_conn() {};
    db_conn(std::string_view tag) : dbtag(tag)
    {
        select_db(tag);
    };
    void select_db(std::string_view tag);
    void lock_conn(bool islock)
    {
        islock_conn = islock;
    }

    ~db_conn()
    {
        // 事务未 commit/rollback 就析构：先回滚，否则会把"还开着事务"的连接
        // 归还给连接池，下一个借用者继承这个事务（悬挂事务）
        if (iscommit && conn_obj)
        {
            rollback();
        }
        // 残留连接一律走归还口，不再只在 lock_conn 模式下归还：异常/提前返回的路径
        // 以前直接销毁连接，既不复用也不唤醒本槽等待者。
        islock_conn = false;
        if (conn_obj)
        {
            if (db_type == DB_TYPE::MYSQL)
            {
                if (mysql_select_conn)
                {
                    conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
                }
                if (mysql_edit_conn)
                {
                    conn_obj->back_mysql_edit_conn(std::move(mysql_edit_conn));
                }
            }
            else if (db_type == DB_TYPE::SQLITE)
            {
                if (sqlite_select_conn)
                {
                    conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
                }
                if (sqlite_edit_conn)
                {
                    conn_obj->back_sqlite_edit_conn(std::move(sqlite_edit_conn));
                }
            }
            else
            {
                if (pg_select_conn)
                {
                    conn_obj->back_pg_select_conn(std::move(pg_select_conn));
                }
                if (pg_edit_conn)
                {
                    conn_obj->back_pg_edit_conn(std::move(pg_edit_conn));
                }
            }
        }
    };
    //// 语句级失败收尾：把底层连接的错误搬到 db_conn 上，并置 iserror
    //// 调用方即可用 if (ulink->iserror) { ulink->rollback(); } 判定。
    //// iserror 语义：最近一条语句失败且尚未处理；rollback() 成功或 clear() 后复位。
    template <typename ConnPtr>
    void mark_edit_failed(ConnPtr &conn)
    {
        if (conn && !conn->error_msg.empty())
        {
            error_msg = conn->error_msg;
        }
        iserror = true;
        if (islock_conn)
        {
            // 事务中必须留着这条连接，交给上层 rollback()/commit() 收尾；
            // 直接销毁会让后续 rollback 打在另一条新连接上，变成悬挂事务
            return;
        }
        conn.reset();
        return;
    }

    // PG 专用：SQL 出错后协议已排空到 ReadyForQuery，连接仍可用。交回归还口，由池
    // 按 isclose 决定复用还是丢弃，丢弃时统一唤醒等待者；不能像模板那样直接 reset。
    void mark_select_failed(std::shared_ptr<pg_conn_base> &conn)
    {
        if (conn && !conn->error_msg.empty())
        {
            error_msg = conn->error_msg;
        }
        iserror = true;
        if (!conn)
        {
            return;
        }
        if (islock_conn || !conn_obj)
        {
            return;// 锁模式：留给 unlock_conn()/析构统一归还
        }
        conn_obj->back_pg_select_conn(std::move(conn));
    }

    // 异常中断（分配失败等）：协议状态未知，按断开处理；仍走归还口，保证等待者被唤醒。
    void drop_select_after_exception()
    {
        iserror = true;
        if (!pg_select_conn)
        {
            return;
        }
        if (islock_conn || !conn_obj)
        {
            return;
        }
        pg_select_conn->isclose = true;
        conn_obj->back_pg_select_conn(std::move(pg_select_conn));
    }

    //// 协程帧被直接销毁（取消不会进 catch）时的兜底：查询可能仍在途，服务端还有
    //// 没读完的响应，协议状态未知。必须先 isclose 再交还池，否则下一个借用者会把
    //// 旧响应当成当前查询结果（串数据）。正常/错误/异常路径都已把 pg_select_conn
    //// 移出成员，能命中这里的只有帧销毁一种情况。
    void release_select_on_frame_destroy()
    {
        if (!pg_select_conn || islock_conn || !conn_obj)
        {
            return;
        }
        pg_select_conn->isclose = true;
        conn_obj->back_pg_select_conn(std::move(pg_select_conn));
    }

    // 声明在协程帧作用域（try 之前）：帧正常走完时成员已被移走，析构是空操作；
    // 帧被取消销毁时析构执行 release_select_on_frame_destroy()。
    class select_frame_guard
    {
      public:
        explicit select_frame_guard(db_conn *self) : self_(self) {}
        ~select_frame_guard() { self_->release_select_on_frame_destroy(); }
        select_frame_guard(const select_frame_guard &)            = delete;
        select_frame_guard &operator=(const select_frame_guard &) = delete;

      private:
        db_conn *self_;
    };

    class pg_wire_use_guard
    {
      public:
        pg_wire_use_guard(db_conn *self, std::shared_ptr<pg_conn_base> conn, bool reserved)
            : self_(self), conn_(std::move(conn)), reserved_(reserved)
        {
        }
        ~pg_wire_use_guard()
        {
            if (released_)
                return;
            try
            {
                if (conn_)
                    conn_->isclose = true;
                release_connection();
            }
            catch (...)
            {
            }
        }
        void release()
        {
            if (released_)
                return;
            release_connection();
            released_ = true;
        }
        pg_wire_use_guard(const pg_wire_use_guard &) = delete;
        pg_wire_use_guard &operator=(const pg_wire_use_guard &) = delete;

      private:
        void release_connection()
        {
            if (self_->islock_conn || !self_->conn_obj)
                return;
            if (reserved_)
                self_->conn_obj->release_pg_select_reservation(conn_);
            else
                self_->conn_obj->back_pg_select_conn(std::move(conn_));
        }

        db_conn *self_;
        std::shared_ptr<pg_conn_base> conn_;
        bool reserved_;
        bool released_ = false;
    };

    template <typename ConnPtr>
    void mark_select_failed(ConnPtr &conn)
    {
        if (conn && !conn->error_msg.empty())
        {
            error_msg = conn->error_msg;
        }
        iserror = true;
        conn.reset();
        return;
    }

    ////1111 not callback
    template <ResultHasSetVal T>
    unsigned int mysql_query_vec_impl(const std::string &rawsql, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = conn_obj->get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = conn_obj->get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            unsigned int fetch_count = mysql_select_conn->fetch_directly(rawsql,
                                                                         [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                         {
                                                                             T data_temp;
                                                                             // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                             if (col_cache.empty() && col_count > 0)
                                                                             {
                                                                                 col_cache.reserve(col_count);
                                                                                 for (int k = 0; k < col_count; k++)
                                                                                 {
                                                                                     col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                 }
                                                                             }
                                                                             for (int ij = 0; ij < col_count; ij++)
                                                                             {
                                                                                 auto [ptr, len] = get_data(ij);
                                                                                 if (ptr == nullptr)
                                                                                 {
                                                                                     continue;
                                                                                 }
                                                                                 if (!col_cache[ij].empty())
                                                                                 {
                                                                                     data_temp.set_val(col_cache[ij], ptr, len, 0);
                                                                                 }
                                                                             }
                                                                             result_record.emplace_back(std::move(data_temp));
                                                                             effect_num++;
                                                                             return true;
                                                                         });

            if (fetch_count == 0 && !mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int pg_query_vec_impl(const std::string &rawsql, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = conn_obj->get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = conn_obj->get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            unsigned int fetch_count = pg_select_conn->fetch_directly(rawsql,
                                                                      [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                      {
                                                                          T data_temp;
                                                                          // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                          if (col_cache.empty() && col_count > 0)
                                                                          {
                                                                              col_cache.reserve(col_count);
                                                                              for (int k = 0; k < col_count; k++)
                                                                              {
                                                                                  col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                              }
                                                                          }
                                                                          for (int ij = 0; ij < col_count; ij++)
                                                                          {
                                                                              auto [ptr, len] = get_data(ij);
                                                                              if (ptr == nullptr)
                                                                              {
                                                                                  continue;
                                                                              }
                                                                              if (!col_cache[ij].empty())
                                                                              {
                                                                                  data_temp.set_val(col_cache[ij], ptr, len, 0);
                                                                              }
                                                                          }
                                                                          result_record.emplace_back(std::move(data_temp));
                                                                          effect_num++;
                                                                          return true;
                                                                      });

            if (fetch_count == 0 && !pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int sqlite_query_vec_impl(const std::string &rawsql, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = conn_obj->get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = conn_obj->get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            unsigned int fetch_count = sqlite_select_conn->fetch_directly(rawsql,
                                                                          [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                          {
                                                                              T data_temp;
                                                                              // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                              if (col_cache.empty() && col_count > 0)
                                                                              {
                                                                                  col_cache.reserve(col_count);
                                                                                  for (int k = 0; k < col_count; k++)
                                                                                  {
                                                                                      col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                  }
                                                                              }
                                                                              for (int ij = 0; ij < col_count; ij++)
                                                                              {
                                                                                  auto [ptr, len] = get_data(ij);
                                                                                  if (ptr == nullptr)
                                                                                  {
                                                                                      continue;
                                                                                  }
                                                                                  if (!col_cache[ij].empty())
                                                                                  {
                                                                                      data_temp.set_val(col_cache[ij], ptr, len, 0);
                                                                                  }
                                                                              }
                                                                              result_record.emplace_back(std::move(data_temp));
                                                                              effect_num++;
                                                                              return true;
                                                                          });

            if (fetch_count == 0 && !sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int query(const std::string &rawsql, std::vector<T> &result_record)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            return mysql_query_vec_impl(rawsql, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            return sqlite_query_vec_impl(rawsql, result_record);
        }
        return pg_query_vec_impl(rawsql, result_record);
    }

    // 预处理查询同步版，与 async_query_prepared 对称；委托 exec_query（MySQL/SQLite 用 ?，PG 直接用 $1..$n）。
    template <ResultHasSetVal T>
    unsigned int query_prepared(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        return exec_query(rawsql, params, result_record);
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> mysql_async_query_vec_impl(const std::string &rawsql, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }
            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            unsigned int fetch_count = co_await mysql_select_conn->async_fetch_directly(rawsql,
                                                                                        [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                        {
                                                                                            T data_temp;
                                                                                            // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                            if (col_cache.empty() && col_count > 0)
                                                                                            {
                                                                                                col_cache.reserve(col_count);
                                                                                                for (int k = 0; k < col_count; k++)
                                                                                                {
                                                                                                    col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                                }
                                                                                            }
                                                                                            for (int ij = 0; ij < col_count; ij++)
                                                                                            {
                                                                                                auto [ptr, len] = get_data(ij);
                                                                                                if (ptr == nullptr)
                                                                                                {
                                                                                                    continue;
                                                                                                }
                                                                                                if (!col_cache[ij].empty())
                                                                                                {
                                                                                                    data_temp.set_val(col_cache[ij], ptr, len, 0);
                                                                                                }
                                                                                            }
                                                                                            result_record.emplace_back(std::move(data_temp));
                                                                                            effect_num++;
                                                                                            return true;
                                                                                        });

            if (fetch_count == 0 && !mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                co_return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> pg_async_query_vec_impl(const std::string &rawsql, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            unsigned int fetch_count = co_await pg_select_conn->async_fetch_directly(rawsql,
                                                                                     [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                     {
                                                                                         T data_temp;
                                                                                         // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                         if (col_cache.empty() && col_count > 0)
                                                                                         {
                                                                                             col_cache.reserve(col_count);
                                                                                             for (int k = 0; k < col_count; k++)
                                                                                             {
                                                                                                 col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                             }
                                                                                         }
                                                                                         for (int ij = 0; ij < col_count; ij++)
                                                                                         {
                                                                                             auto [ptr, len] = get_data(ij);
                                                                                             if (ptr == nullptr)
                                                                                             {
                                                                                                 continue;
                                                                                             }
                                                                                             if (!col_cache[ij].empty())
                                                                                             {
                                                                                                 data_temp.set_val(col_cache[ij], ptr, len, 0);
                                                                                             }
                                                                                         }
                                                                                         result_record.emplace_back(std::move(data_temp));
                                                                                         effect_num++;
                                                                                         return true;
                                                                                     });

            if (fetch_count == 0 && !pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                co_return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> sqlite_async_query_vec_impl(const std::string &rawsql, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            unsigned int fetch_count = co_await sqlite_select_conn->async_fetch_directly(rawsql,
                                                                                         [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                         {
                                                                                             T data_temp;
                                                                                             // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                             if (col_cache.empty() && col_count > 0)
                                                                                             {
                                                                                                 col_cache.reserve(col_count);
                                                                                                 for (int k = 0; k < col_count; k++)
                                                                                                 {
                                                                                                     col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                                 }
                                                                                             }
                                                                                             for (int ij = 0; ij < col_count; ij++)
                                                                                             {
                                                                                                 auto [ptr, len] = get_data(ij);
                                                                                                 if (ptr == nullptr)
                                                                                                 {
                                                                                                     continue;
                                                                                                 }
                                                                                                 if (!col_cache[ij].empty())
                                                                                                 {
                                                                                                     data_temp.set_val(col_cache[ij], ptr, len, 0);
                                                                                                 }
                                                                                             }
                                                                                             result_record.emplace_back(std::move(data_temp));
                                                                                             effect_num++;
                                                                                             return true;
                                                                                         });

            if (fetch_count == 0 && !sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                co_return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> async_query(const std::string &rawsql, std::vector<T> &result_record)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            co_return co_await mysql_async_query_vec_impl(rawsql, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            co_return co_await sqlite_async_query_vec_impl(rawsql, result_record);
        }
        co_return co_await pg_async_query_vec_impl(rawsql, result_record);
    }

    template <ResultHasSetVal T>
    unsigned int mysql_query_single_impl(const std::string &rawsql, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = conn_obj->get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = conn_obj->get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            unsigned int fetch_count = mysql_select_conn->fetch_directly(rawsql,
                                                                         [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                         {
                                                                             // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                             if (col_cache.empty() && col_count > 0)
                                                                             {
                                                                                 col_cache.reserve(col_count);
                                                                                 for (int k = 0; k < col_count; k++)
                                                                                 {
                                                                                     col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                 }
                                                                             }
                                                                             for (int ij = 0; ij < col_count; ij++)
                                                                             {
                                                                                 auto [ptr, len] = get_data(ij);
                                                                                 if (ptr == nullptr)
                                                                                 {
                                                                                     continue;
                                                                                 }
                                                                                 if (!col_cache[ij].empty())
                                                                                 {
                                                                                     result_record.set_val(col_cache[ij], ptr, len, 0);
                                                                                 }
                                                                             }
                                                                             effect_num++;
                                                                             return false;
                                                                         });

            if (fetch_count == 0 && !mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int pg_query_single_impl(const std::string &rawsql, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = conn_obj->get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = conn_obj->get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            unsigned int fetch_count = pg_select_conn->fetch_directly(rawsql,
                                                                      [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                      {
                                                                          // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                          if (col_cache.empty() && col_count > 0)
                                                                          {
                                                                              col_cache.reserve(col_count);
                                                                              for (int k = 0; k < col_count; k++)
                                                                              {
                                                                                  col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                              }
                                                                          }
                                                                          for (int ij = 0; ij < col_count; ij++)
                                                                          {
                                                                              auto [ptr, len] = get_data(ij);
                                                                              if (ptr == nullptr)
                                                                              {
                                                                                  continue;
                                                                              }
                                                                              if (!col_cache[ij].empty())
                                                                              {
                                                                                  result_record.set_val(col_cache[ij], ptr, len, 0);
                                                                              }
                                                                          }
                                                                          effect_num++;
                                                                          return false;// 只取首行
                                                                      });

            if (fetch_count == 0 && !pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int sqlite_query_single_impl(const std::string &rawsql, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = conn_obj->get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = conn_obj->get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            unsigned int fetch_count = sqlite_select_conn->fetch_directly(rawsql,
                                                                          [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                          {
                                                                              // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                              if (col_cache.empty() && col_count > 0)
                                                                              {
                                                                                  col_cache.reserve(col_count);
                                                                                  for (int k = 0; k < col_count; k++)
                                                                                  {
                                                                                      col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                  }
                                                                              }
                                                                              for (int ij = 0; ij < col_count; ij++)
                                                                              {
                                                                                  auto [ptr, len] = get_data(ij);
                                                                                  if (ptr == nullptr)
                                                                                  {
                                                                                      continue;
                                                                                  }
                                                                                  if (!col_cache[ij].empty())
                                                                                  {
                                                                                      result_record.set_val(col_cache[ij], ptr, len, 0);
                                                                                  }
                                                                              }
                                                                              effect_num++;
                                                                              return false;// only fetch first row
                                                                          });

            if (fetch_count == 0 && !sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int query(const std::string &rawsql, T &result_record)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            return mysql_query_single_impl(rawsql, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            return sqlite_query_single_impl(rawsql, result_record);
        }
        return pg_query_single_impl(rawsql, result_record);
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> mysql_async_query_single_impl(const std::string &rawsql, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }
            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            unsigned int fetch_count = co_await mysql_select_conn->async_fetch_directly(rawsql,
                                                                                        [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                        {
                                                                                            // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                            if (col_cache.empty() && col_count > 0)
                                                                                            {
                                                                                                col_cache.reserve(col_count);
                                                                                                for (int k = 0; k < col_count; k++)
                                                                                                {
                                                                                                    col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                                }
                                                                                            }
                                                                                            for (int ij = 0; ij < col_count; ij++)
                                                                                            {
                                                                                                auto [ptr, len] = get_data(ij);
                                                                                                if (ptr == nullptr)
                                                                                                {
                                                                                                    continue;
                                                                                                }
                                                                                                if (!col_cache[ij].empty())
                                                                                                {
                                                                                                    result_record.set_val(col_cache[ij], ptr, len, 0);
                                                                                                }
                                                                                            }
                                                                                            effect_num++;
                                                                                            return false;
                                                                                        });

            if (fetch_count == 0 && !mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                co_return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> pg_async_query_single_impl(const std::string &rawsql, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            unsigned int fetch_count = co_await pg_select_conn->async_fetch_directly(rawsql,
                                                                                     [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                     {
                                                                                         // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                         if (col_cache.empty() && col_count > 0)
                                                                                         {
                                                                                             col_cache.reserve(col_count);
                                                                                             for (int k = 0; k < col_count; k++)
                                                                                             {
                                                                                                 col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                             }
                                                                                         }
                                                                                         for (int ij = 0; ij < col_count; ij++)
                                                                                         {
                                                                                             auto [ptr, len] = get_data(ij);
                                                                                             if (ptr == nullptr)
                                                                                             {
                                                                                                 continue;
                                                                                             }
                                                                                             if (!col_cache[ij].empty())
                                                                                             {
                                                                                                 result_record.set_val(col_cache[ij], ptr, len, 0);
                                                                                             }
                                                                                         }
                                                                                         effect_num++;
                                                                                         return false;// 只取首行
                                                                                     });

            if (fetch_count == 0 && !pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                co_return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> sqlite_async_query_single_impl(const std::string &rawsql, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            unsigned int fetch_count = co_await sqlite_select_conn->async_fetch_directly(rawsql,
                                                                                         [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                         {
                                                                                             // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                             if (col_cache.empty() && col_count > 0)
                                                                                             {
                                                                                                 col_cache.reserve(col_count);
                                                                                                 for (int k = 0; k < col_count; k++)
                                                                                                 {
                                                                                                     col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                                 }
                                                                                             }
                                                                                             for (int ij = 0; ij < col_count; ij++)
                                                                                             {
                                                                                                 auto [ptr, len] = get_data(ij);
                                                                                                 if (ptr == nullptr)
                                                                                                 {
                                                                                                     continue;
                                                                                                 }
                                                                                                 if (!col_cache[ij].empty())
                                                                                                 {
                                                                                                     result_record.set_val(col_cache[ij], ptr, len, 0);
                                                                                                 }
                                                                                             }
                                                                                             effect_num++;
                                                                                             return false;// only fetch first row
                                                                                         });

            if (fetch_count == 0 && !sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                co_return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> async_query(const std::string &rawsql, T &result_record)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            co_return co_await mysql_async_query_single_impl(rawsql, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            co_return co_await sqlite_async_query_single_impl(rawsql, result_record);
        }
        co_return co_await pg_async_query_single_impl(rawsql, result_record);
    }

    ////2222 callback
    template <typename T, RecordLineCallback<T> Callback>
    unsigned int mysql_query_vec_cb_impl(const std::string &rawsql, std::vector<T> &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = conn_obj->get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = conn_obj->get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            unsigned int fetch_count = mysql_select_conn->fetch_directly(rawsql,
                                                                         [this, &result_record, callback = std::forward<Callback>(callback), col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                         {
                                                                             T data_temp;
                                                                             // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                             if (col_cache.empty() && col_count > 0)
                                                                             {
                                                                                 col_cache.reserve(col_count);
                                                                                 for (int k = 0; k < col_count; k++)
                                                                                 {
                                                                                     col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                 }
                                                                             }
                                                                             for (int ij = 0; ij < col_count; ij++)
                                                                             {
                                                                                 auto [ptr, len] = get_data(ij);
                                                                                 if (ptr == nullptr)
                                                                                 {
                                                                                     continue;
                                                                                 }
                                                                                 if (!col_cache[ij].empty())
                                                                                 {
                                                                                     std::invoke(callback, data_temp, col_cache[ij], ptr, len, ij % 255, 1);
                                                                                 }
                                                                             }
                                                                             result_record.emplace_back(std::move(data_temp));
                                                                             effect_num++;
                                                                             return true;
                                                                         });

            if (fetch_count == 0 && !mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int pg_query_vec_cb_impl(const std::string &rawsql, std::vector<T> &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = conn_obj->get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = conn_obj->get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            unsigned int fetch_count = pg_select_conn->fetch_directly(rawsql,
                                                                      [this, &result_record, callback = std::forward<Callback>(callback), col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                      {
                                                                          T data_temp;
                                                                          // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                          if (col_cache.empty() && col_count > 0)
                                                                          {
                                                                              col_cache.reserve(col_count);
                                                                              for (int k = 0; k < col_count; k++)
                                                                              {
                                                                                  col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                              }
                                                                          }
                                                                          for (int ij = 0; ij < col_count; ij++)
                                                                          {
                                                                              auto [ptr, len] = get_data(ij);
                                                                              if (ptr == nullptr)
                                                                              {
                                                                                  continue;
                                                                              }
                                                                              if (!col_cache[ij].empty())
                                                                              {
                                                                                  std::invoke(callback, data_temp, col_cache[ij], ptr, len, ij % 255, 1);
                                                                              }
                                                                          }
                                                                          result_record.emplace_back(std::move(data_temp));
                                                                          effect_num++;
                                                                          return true;
                                                                      });

            if (fetch_count == 0 && !pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int sqlite_query_vec_cb_impl(const std::string &rawsql, std::vector<T> &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = conn_obj->get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = conn_obj->get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            unsigned int fetch_count = sqlite_select_conn->fetch_directly(rawsql,
                                                                          [this, &result_record, callback = std::forward<Callback>(callback), col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                          {
                                                                              T data_temp;
                                                                              // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                              if (col_cache.empty() && col_count > 0)
                                                                              {
                                                                                  col_cache.reserve(col_count);
                                                                                  for (int k = 0; k < col_count; k++)
                                                                                  {
                                                                                      col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                  }
                                                                              }
                                                                              for (int ij = 0; ij < col_count; ij++)
                                                                              {
                                                                                  auto [ptr, len] = get_data(ij);
                                                                                  if (ptr == nullptr)
                                                                                  {
                                                                                      continue;
                                                                                  }
                                                                                  if (!col_cache[ij].empty())
                                                                                  {
                                                                                      std::invoke(callback, data_temp, col_cache[ij], ptr, len, ij % 255, 1);
                                                                                  }
                                                                              }
                                                                              result_record.emplace_back(std::move(data_temp));
                                                                              effect_num++;
                                                                              return true;
                                                                          });

            if (fetch_count == 0 && !sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int query(const std::string &rawsql, std::vector<T> &result_record, Callback &&callback)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            return mysql_query_vec_cb_impl(rawsql, result_record, std::forward<Callback>(callback));
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            return sqlite_query_vec_cb_impl(rawsql, result_record, std::forward<Callback>(callback));
        }
        return pg_query_vec_cb_impl(rawsql, result_record, std::forward<Callback>(callback));
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> mysql_async_query_vec_cb_impl(const std::string &rawsql, std::vector<T> &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }
            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            unsigned int fetch_count = co_await mysql_select_conn->async_fetch_directly(rawsql,
                                                                                        [this, &result_record, callback = std::forward<Callback>(callback), col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                        {
                                                                                            T data_temp;
                                                                                            // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                            if (col_cache.empty() && col_count > 0)
                                                                                            {
                                                                                                col_cache.reserve(col_count);
                                                                                                for (int k = 0; k < col_count; k++)
                                                                                                {
                                                                                                    col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                                }
                                                                                            }
                                                                                            for (int ij = 0; ij < col_count; ij++)
                                                                                            {
                                                                                                auto [ptr, len] = get_data(ij);
                                                                                                if (ptr == nullptr)
                                                                                                {
                                                                                                    continue;
                                                                                                }
                                                                                                if (!col_cache[ij].empty())
                                                                                                {
                                                                                                    std::invoke(callback, data_temp, col_cache[ij], ptr, len, ij % 255, 1);
                                                                                                }
                                                                                            }
                                                                                            result_record.emplace_back(std::move(data_temp));
                                                                                            effect_num++;
                                                                                            return true;
                                                                                        });

            if (fetch_count == 0 && !mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                co_return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> pg_async_query_vec_cb_impl(const std::string &rawsql, std::vector<T> &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            unsigned int fetch_count = co_await pg_select_conn->async_fetch_directly(rawsql,
                                                                                     [this, &result_record, callback = std::forward<Callback>(callback), col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                     {
                                                                                         T data_temp;
                                                                                         // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                         if (col_cache.empty() && col_count > 0)
                                                                                         {
                                                                                             col_cache.reserve(col_count);
                                                                                             for (int k = 0; k < col_count; k++)
                                                                                             {
                                                                                                 col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                             }
                                                                                         }
                                                                                         for (int ij = 0; ij < col_count; ij++)
                                                                                         {
                                                                                             auto [ptr, len] = get_data(ij);
                                                                                             if (ptr == nullptr)
                                                                                             {
                                                                                                 continue;
                                                                                             }
                                                                                             if (!col_cache[ij].empty())
                                                                                             {
                                                                                                 std::invoke(callback, data_temp, col_cache[ij], ptr, len, ij % 255, 1);
                                                                                             }
                                                                                         }
                                                                                         result_record.emplace_back(std::move(data_temp));
                                                                                         effect_num++;
                                                                                         return true;
                                                                                     });

            if (fetch_count == 0 && !pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                co_return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> sqlite_async_query_vec_cb_impl(const std::string &rawsql, std::vector<T> &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            unsigned int fetch_count = co_await sqlite_select_conn->async_fetch_directly(rawsql,
                                                                                         [this, &result_record, callback = std::forward<Callback>(callback), col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                         {
                                                                                             T data_temp;
                                                                                             // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                             if (col_cache.empty() && col_count > 0)
                                                                                             {
                                                                                                 col_cache.reserve(col_count);
                                                                                                 for (int k = 0; k < col_count; k++)
                                                                                                 {
                                                                                                     col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                                 }
                                                                                             }
                                                                                             for (int ij = 0; ij < col_count; ij++)
                                                                                             {
                                                                                                 auto [ptr, len] = get_data(ij);
                                                                                                 if (ptr == nullptr)
                                                                                                 {
                                                                                                     continue;
                                                                                                 }
                                                                                                 if (!col_cache[ij].empty())
                                                                                                 {
                                                                                                     std::invoke(callback, data_temp, col_cache[ij], ptr, len, ij % 255, 1);
                                                                                                 }
                                                                                             }
                                                                                             result_record.emplace_back(std::move(data_temp));
                                                                                             effect_num++;
                                                                                             return true;
                                                                                         });

            if (fetch_count == 0 && !sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                co_return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> async_query(const std::string &rawsql, std::vector<T> &result_record, Callback &&callback)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            co_return co_await mysql_async_query_vec_cb_impl(rawsql, result_record, std::forward<Callback>(callback));
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            co_return co_await sqlite_async_query_vec_cb_impl(rawsql, result_record, std::forward<Callback>(callback));
        }
        co_return co_await pg_async_query_vec_cb_impl(rawsql, result_record, std::forward<Callback>(callback));
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int mysql_query_single_cb_impl(const std::string &rawsql, T &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = conn_obj->get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = conn_obj->get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            unsigned int fetch_count = mysql_select_conn->fetch_directly(rawsql,
                                                                         [this, &result_record, callback = std::forward<Callback>(callback), col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                         {
                                                                             // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                             if (col_cache.empty() && col_count > 0)
                                                                             {
                                                                                 col_cache.reserve(col_count);
                                                                                 for (int k = 0; k < col_count; k++)
                                                                                 {
                                                                                     col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                 }
                                                                             }
                                                                             for (int ij = 0; ij < col_count; ij++)
                                                                             {
                                                                                 auto [ptr, len] = get_data(ij);
                                                                                 if (ptr == nullptr)
                                                                                 {
                                                                                     continue;
                                                                                 }
                                                                                 if (!col_cache[ij].empty())
                                                                                 {
                                                                                     std::invoke(callback, result_record, col_cache[ij], ptr, len, ij % 255, 1);
                                                                                 }
                                                                             }
                                                                             effect_num++;
                                                                             return false;
                                                                         });

            if (fetch_count == 0 && !mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int pg_query_single_cb_impl(const std::string &rawsql, T &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = conn_obj->get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = conn_obj->get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            unsigned int fetch_count = pg_select_conn->fetch_directly(rawsql,
                                                                      [this, &result_record, callback = std::forward<Callback>(callback), col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                      {
                                                                          // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                          if (col_cache.empty() && col_count > 0)
                                                                          {
                                                                              col_cache.reserve(col_count);
                                                                              for (int k = 0; k < col_count; k++)
                                                                              {
                                                                                  col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                              }
                                                                          }
                                                                          for (int ij = 0; ij < col_count; ij++)
                                                                          {
                                                                              auto [ptr, len] = get_data(ij);
                                                                              if (ptr == nullptr)
                                                                              {
                                                                                  continue;
                                                                              }
                                                                              if (!col_cache[ij].empty())
                                                                              {
                                                                                  std::invoke(callback, result_record, col_cache[ij], ptr, len, ij % 255, 1);
                                                                              }
                                                                          }
                                                                          effect_num++;
                                                                          return false;// 只取首行
                                                                      });

            if (fetch_count == 0 && !pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int sqlite_query_single_cb_impl(const std::string &rawsql, T &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = conn_obj->get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = conn_obj->get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            unsigned int fetch_count = sqlite_select_conn->fetch_directly(rawsql,
                                                                          [this, &result_record, callback = std::forward<Callback>(callback), col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                          {
                                                                              // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                              if (col_cache.empty() && col_count > 0)
                                                                              {
                                                                                  col_cache.reserve(col_count);
                                                                                  for (int k = 0; k < col_count; k++)
                                                                                  {
                                                                                      col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                  }
                                                                              }
                                                                              for (int ij = 0; ij < col_count; ij++)
                                                                              {
                                                                                  auto [ptr, len] = get_data(ij);
                                                                                  if (ptr == nullptr)
                                                                                  {
                                                                                      continue;
                                                                                  }
                                                                                  if (!col_cache[ij].empty())
                                                                                  {
                                                                                      std::invoke(callback, result_record, col_cache[ij], ptr, len, ij % 255, 1);
                                                                                  }
                                                                              }
                                                                              effect_num++;
                                                                              return false;// only fetch first row
                                                                          });

            if (fetch_count == 0 && !sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int query(const std::string &rawsql, T &result_record, Callback &&callback)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            return mysql_query_single_cb_impl(rawsql, result_record, std::forward<Callback>(callback));
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            return sqlite_query_single_cb_impl(rawsql, result_record, std::forward<Callback>(callback));
        }
        return pg_query_single_cb_impl(rawsql, result_record, std::forward<Callback>(callback));
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> mysql_async_query_single_cb_impl(const std::string &rawsql, T &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }
            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            unsigned int fetch_count = co_await mysql_select_conn->async_fetch_directly(rawsql,
                                                                                        [this, &result_record, callback = std::forward<Callback>(callback), col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                        {
                                                                                            // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                            if (col_cache.empty() && col_count > 0)
                                                                                            {
                                                                                                col_cache.reserve(col_count);
                                                                                                for (int k = 0; k < col_count; k++)
                                                                                                {
                                                                                                    col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                                }
                                                                                            }
                                                                                            for (int ij = 0; ij < col_count; ij++)
                                                                                            {
                                                                                                auto [ptr, len] = get_data(ij);
                                                                                                if (ptr == nullptr)
                                                                                                {
                                                                                                    continue;
                                                                                                }
                                                                                                if (!col_cache[ij].empty())
                                                                                                {
                                                                                                    std::invoke(callback, result_record, col_cache[ij], ptr, len, ij % 255, 1);
                                                                                                }
                                                                                            }
                                                                                            effect_num++;
                                                                                            return false;
                                                                                        });

            if (fetch_count == 0 && !mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                co_return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> pg_async_query_single_cb_impl(const std::string &rawsql, T &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            unsigned int fetch_count = co_await pg_select_conn->async_fetch_directly(rawsql,
                                                                                     [this, &result_record, callback = std::forward<Callback>(callback), col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                     {
                                                                                         // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                         if (col_cache.empty() && col_count > 0)
                                                                                         {
                                                                                             col_cache.reserve(col_count);
                                                                                             for (int k = 0; k < col_count; k++)
                                                                                             {
                                                                                                 col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                             }
                                                                                         }
                                                                                         for (int ij = 0; ij < col_count; ij++)
                                                                                         {
                                                                                             auto [ptr, len] = get_data(ij);
                                                                                             if (ptr == nullptr)
                                                                                             {
                                                                                                 continue;
                                                                                             }
                                                                                             if (!col_cache[ij].empty())
                                                                                             {
                                                                                                 std::invoke(callback, result_record, col_cache[ij], ptr, len, ij % 255, 1);
                                                                                             }
                                                                                         }
                                                                                         effect_num++;
                                                                                         return false;// 只取首行
                                                                                     });

            if (fetch_count == 0 && !pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                co_return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> sqlite_async_query_single_cb_impl(const std::string &rawsql, T &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            unsigned int fetch_count = co_await sqlite_select_conn->async_fetch_directly(rawsql,
                                                                                         [this, &result_record, callback = std::forward<Callback>(callback), col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                         {
                                                                                             // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                             if (col_cache.empty() && col_count > 0)
                                                                                             {
                                                                                                 col_cache.reserve(col_count);
                                                                                                 for (int k = 0; k < col_count; k++)
                                                                                                 {
                                                                                                     col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                                 }
                                                                                             }
                                                                                             for (int ij = 0; ij < col_count; ij++)
                                                                                             {
                                                                                                 auto [ptr, len] = get_data(ij);
                                                                                                 if (ptr == nullptr)
                                                                                                 {
                                                                                                     continue;
                                                                                                 }
                                                                                                 if (!col_cache[ij].empty())
                                                                                                 {
                                                                                                     std::invoke(callback, result_record, col_cache[ij], ptr, len, ij % 255, 1);
                                                                                                 }
                                                                                             }
                                                                                             effect_num++;
                                                                                             return false;// only fetch first row
                                                                                         });

            if (fetch_count == 0 && !sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                co_return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> async_query(const std::string &rawsql, T &result_record, Callback &&callback)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            co_return co_await mysql_async_query_single_cb_impl(rawsql, result_record, std::forward<Callback>(callback));
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            co_return co_await sqlite_async_query_single_cb_impl(rawsql, result_record, std::forward<Callback>(callback));
        }
        co_return co_await pg_async_query_single_cb_impl(rawsql, result_record, std::forward<Callback>(callback));
    }

    ////5555 exec prepared SELECT: 预编译 + 参数绑定，值仍按文本落地
    //  所有 exec_* / async_exec_* / query / edit_query / begin / commit 在函数开头
    //  入口 error_msg.clear()，成功路径不写 error_msg，故调用返回后
    // 行循环本身在 orm_common.h 的 4 个共享模板里，这里只注入落地句：

    template <ResultHasSetVal T>
    unsigned int mysql_exec_query_vec_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = conn_obj->get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = conn_obj->get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_rows(
                *mysql_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int pg_exec_query_vec_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_params_guard(params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = conn_obj->get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = conn_obj->get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_rows(
                *pg_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int sqlite_exec_query_vec_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = conn_obj->get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = conn_obj->get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_rows(
                *sqlite_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int exec_query(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        error_msg.clear();
        if (!sql_is_select(rawsql))
        {
            error_msg  = "exec_query: only SELECT is allowed, use exec_edit_query for this statement";
            effect_num = 0;
            return 0;
        }
        if (db_type == DB_TYPE::MYSQL)
        {
            return mysql_exec_query_vec_impl(rawsql, params, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            return sqlite_exec_query_vec_impl(rawsql, params, result_record);
        }
        return pg_exec_query_vec_impl(rawsql, params, result_record);
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> mysql_async_exec_query_vec_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_rows(
                *mysql_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                co_return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> pg_async_exec_query_vec_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_params_guard(params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_rows(
                *pg_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                co_return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> sqlite_async_exec_query_vec_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_rows(
                *sqlite_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                co_return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> async_exec_query(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        error_msg.clear();
        if (!sql_is_select(rawsql))
        {
            error_msg  = "exec_query: only SELECT is allowed, use exec_edit_query for this statement";
            effect_num = 0;
            co_return 0;
        }
        if (db_type == DB_TYPE::MYSQL)
        {
            co_return co_await mysql_async_exec_query_vec_impl(rawsql, params, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            co_return co_await sqlite_async_exec_query_vec_impl(rawsql, params, result_record);
        }
        co_return co_await pg_async_exec_query_vec_impl(rawsql, params, result_record);
    }

    // prepared 协议专用入口，与 async_query 对称；由调用点显式选用，async_query 的 simple 默认路径不变。
    // 等价于 async_exec_query：只允许 SELECT（MySQL/SQLite 用 ?，PG 直接用 $1..$n），
    // 命名语句缓存按 SQL 文本做 key（pg_conn_base::prepared_meta_），不同参数值复用同一条语句。
    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> async_query_prepared(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        co_return co_await async_exec_query(rawsql, params, result_record);
    }

    // PG 二进制结果预编译查询：handler 直接按列拿值，跳过 set_val 与行对象，列值只在
    // handler 返回前有效（文本列指向本行 backing，不能保存指针）。handler 返回 true
    // 继续、false 中止；返回处理的行数，失败时 iserror / error_msg 置位。
    // 只有 PG 有二进制结果格式，其他 db_type 直接报错。
    template <BinaryRowHandler H>
    asio::awaitable<unsigned int> async_query_prepared_binary(const std::string &rawsql,
                                                              const std::vector<http::obj_val> &params,
                                                              H handler)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();
        select_frame_guard frame_guard{this};

        try
        {
            if (db_type != DB_TYPE::POSTGRESQL)
            {
                error_msg = "async_query_prepared_binary: only PostgreSQL has binary row values";
                co_return 0;
            }
            if (!exec_bind_params_guard(params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            effect_num = co_await pg_select_conn->async_fetch_prepared_binary(rawsql, params, std::move(handler));

            if (!pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                effect_num = 0;
                co_return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
            drop_select_after_exception();// 异常退出也要归还，否则连接随对象析构被扔掉且不唤醒等待者
        }

        co_return 0;
    }

    asio::awaitable<unsigned int> async_query_prepared_wire_all(
        const std::string &rawsql,
        const std::vector<http::obj_val> &params,
        const pg_prepared_weak_ptr &preferred,
        pg_wire_result &out,
        pg_prepared_weak_ptr &used_prepared)
    {
        const pg_prepared_weak_ptr preferred_copy = preferred;
        out.clear();
        used_prepared.reset();
        effect_num = 0;
        if (iserror)
            co_return 0;
        error_msg.clear();
        if (db_type != DB_TYPE::POSTGRESQL)
        {
            error_msg = "async_query_prepared_wire_all: only PostgreSQL is supported";
            co_return 0;
        }
        if (!exec_bind_params_guard(params, error_msg))
            co_return 0;
        if (conn_obj == nullptr)
        {
            error_msg = "Please select_db() tag";
            co_return 0;
        }

        try
        {
            bool reserved = false;
            std::shared_ptr<pg_conn_base> acquired;
            if (islock_conn)
            {
                if (!pg_select_conn)
                    pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
                acquired = pg_select_conn;
            }
            else
            {
                acquired = co_await conn_obj->async_get_pg_select_conn_preferred(preferred_copy, rawsql, reserved);
            }
            pg_wire_use_guard use_guard(this, acquired, reserved);
            if (acquired->isdebug)
                acquired->begin_time();

            effect_num = co_await pg_async_fetch_prepared_wire(
                *acquired, acquired->wire_prepared_cache(), rawsql, params, preferred_copy, out, used_prepared);

            const bool query_failed = !acquired->error_msg.empty();
            std::string query_error;
            if (query_failed)
                query_error = std::move(acquired->error_msg);
            const bool debug = acquired->isdebug;
            long long query_time = 0;
            if (!query_failed && debug)
            {
                acquired->finish_time();
                query_time = acquired->count_time();
            }

            use_guard.release();
            if (query_failed)
            {
                error_msg = std::move(query_error);
                iserror = true;
                effect_num = 0;
                out.clear();
                co_return 0;
            }
            if (debug)
            {
                auto &conn_mar = get_orm_connect_mar();
                conn_mar.push_log(rawsql, std::to_string(query_time));
            }

            std::string finalize_error;
            if (!out.ready || !out.finalize(finalize_error))
            {
                error_msg = finalize_error.empty() ? "PostgreSQL result is not complete" : finalize_error;
                iserror = true;
                effect_num = 0;
                out.clear();
                co_return 0;
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
            iserror = true;
            effect_num = 0;
            out.clear();
        }
        co_return 0;
    }

    // 预置查询 → 纯数组 JSON：[{"col":val,...},...]，返回行数。
    // 与 async_query_prepared_wire_all 的差别：整取之后直接把值写进 out，不落中间结构体，
    // json/jsonb/numeric 列原样输出。失败时 out 清空、iserror 置位、返回 0。
    asio::awaitable<unsigned int> pramas_query_to_json(
        std::string &out,
        const std::string &rawsql,
        const std::vector<http::obj_val> &params,
        const pg_prepared_weak_ptr &preferred = {})
    {
        out.clear();
        pg_wire_result rs;
        pg_prepared_weak_ptr used;
        co_await async_query_prepared_wire_all(rawsql, params, preferred, rs, used);
        if (iserror || !error_msg.empty() || !rs.ready || !pg_json::append_rows(out, rs))
        {
            if (error_msg.empty())
                error_msg = "pramas_query_to_json: malformed row payload";
            iserror    = true;
            effect_num = 0;
            out.clear();
            co_return 0;
        }
        effect_num = static_cast<unsigned int>(rs.row_count());
        co_return effect_num;
    }

    // 预置查询 → {"items":[...],"count":N}，返回行数。
    asio::awaitable<unsigned int> pramas_query_to_json_navbar(
        std::string &out,
        const std::string &rawsql,
        const std::vector<http::obj_val> &params,
        const pg_prepared_weak_ptr &preferred = {})
    {
        out.clear();
        pg_wire_result rs;
        pg_prepared_weak_ptr used;
        co_await async_query_prepared_wire_all(rawsql, params, preferred, rs, used);
        if (iserror || !error_msg.empty() || !rs.ready)
        {
            if (error_msg.empty())
                error_msg = "pramas_query_to_json_navbar: query failed";
            iserror    = true;
            effect_num = 0;
            co_return 0;
        }

        out += "{\"items\":";
        if (!pg_json::append_rows(out, rs))
        {
            error_msg  = "pramas_query_to_json_navbar: malformed row payload";
            iserror    = true;
            effect_num = 0;
            out.clear();
            co_return 0;
        }
        out += ",\"count\":";
        pg_json::append_uint(out, static_cast<std::uint64_t>(rs.row_count()));
        out.push_back('}');
        effect_num = static_cast<unsigned int>(rs.row_count());
        co_return effect_num;
    }

    // 预置查询 → 结果结构体：整取之后逐行按列名填进 result_record，返回行数。
    // 值一律以文本字节交给 set_val（框架不解释列类型）；NULL 列和空文本列跳过，字段留默认值。
    // T 两种形状都行：继承 orm::Base 并写 ORM_NAMES 的结构体（成员 set_val，按字段名匹配列），
    // 或 paozhu_cli json 为 //@reflect json 结构体生成的自由函数 set_val（按列名匹配字段，
    // 嵌套字段用 "rating.score" 形式的列名，jsonb 列填进 std::vector<std::string>）。
    // 失败时 result_record 清空、iserror 置位、返回 0。
    template <ResultHasRowSetVal T>
    asio::awaitable<unsigned int> pramas_query_to_results(
        const std::string &rawsql,
        const std::vector<http::obj_val> &params,
        std::vector<T> &result_record,
        const pg_prepared_weak_ptr &preferred = {})
    {
        result_record.clear();
        pg_wire_result rs;
        pg_prepared_weak_ptr used;
        co_await async_query_prepared_wire_all(rawsql, params, preferred, rs, used);
        if (iserror || !error_msg.empty() || !rs.ready)
        {
            if (error_msg.empty())
                error_msg = "pramas_query_to_results: query failed";
            iserror    = true;
            effect_num = 0;
            co_return 0;
        }

        std::vector<col_value_variant> values;
        std::vector<std::string> date_backing;
        char number_buffer[48];
        result_record.reserve(rs.row_count());
        for (std::size_t row = 0; row < rs.row_count(); ++row)
        {
            if (!rs.decode_row(row, values, date_backing))
            {
                error_msg  = "pramas_query_to_results: malformed row payload";
                iserror    = true;
                effect_num = 0;
                result_record.clear();
                co_return 0;
            }

            T obj;
            for (std::size_t col = 0; col < values.size() && col < rs.col_names.size(); ++col)
            {
                const unsigned char *ptr = nullptr;
                std::size_t len          = 0;
                if (const std::string_view *text = std::get_if<std::string_view>(&values[col]))
                {
                    if (text->empty())
                        continue;
                    ptr = reinterpret_cast<const unsigned char *>(text->data());
                    len = text->size();
                }
                else if (const std::int64_t *number = std::get_if<std::int64_t>(&values[col]))
                {
                    const auto res = std::to_chars(number_buffer, number_buffer + sizeof(number_buffer), *number);
                    ptr            = reinterpret_cast<const unsigned char *>(number_buffer);
                    len            = static_cast<std::size_t>(res.ptr - number_buffer);
                }
                else if (const std::uint64_t *number = std::get_if<std::uint64_t>(&values[col]))
                {
                    const auto res = std::to_chars(number_buffer, number_buffer + sizeof(number_buffer), *number);
                    ptr            = reinterpret_cast<const unsigned char *>(number_buffer);
                    len            = static_cast<std::size_t>(res.ptr - number_buffer);
                }
                else if (const double *number = std::get_if<double>(&values[col]))
                {
                    const auto res = std::to_chars(number_buffer, number_buffer + sizeof(number_buffer), *number);
                    ptr            = reinterpret_cast<const unsigned char *>(number_buffer);
                    len            = static_cast<std::size_t>(res.ptr - number_buffer);
                }
                else
                {
                    continue;  // NULL：字段留默认值
                }
                orm::row_set_val(obj, rs.col_names[col], ptr, len, 0);
            }
            result_record.emplace_back(std::move(obj));
        }

        effect_num = static_cast<unsigned int>(result_record.size());
        co_return effect_num;
    }

    // 预置查询 → 结果结构体（列序模式）：第 col 列交给第 col 个成员，一次列名比较都不跑。
    // 要求 SELECT 的列序与结构体的成员序一致；嵌套 reflect 成员按它自己的成员摊开占多列
    // （rating 占 2 列 = rating_score, rating_count），列数多于成员数时多出来的列被忽略，
    // 少于成员数时后面的成员留默认值。
    // 优先生成器产的整行落地 row_fill：行值数组按下标直接写成员，NULL 留默认值，
    // 不做列名比较、不把 int / double 往返成文本、不校验列类型是否配得上成员类型。
    // 没有 row_fill 的结构体退回逐列 set_val(T&, unsigned int, ...)，那条路只搬文本字节。
    // 两条路都只有 paozhu_cli json 生成的 @reflect json 结构体能用。
    template <ResultHasSetValAt T>
    asio::awaitable<unsigned int> pramas_query_to_results_at(
        const std::string &rawsql,
        const std::vector<http::obj_val> &params,
        std::vector<T> &result_record,
        const pg_prepared_weak_ptr &preferred = {})
    {
        result_record.clear();
        pg_wire_result rs;
        pg_prepared_weak_ptr used;
        co_await async_query_prepared_wire_all(rawsql, params, preferred, rs, used);
        if (iserror || !error_msg.empty() || !rs.ready)
        {
            if (error_msg.empty())
                error_msg = "pramas_query_to_results_at: query failed";
            iserror    = true;
            effect_num = 0;
            co_return 0;
        }

        std::vector<col_value_variant> values;
        std::vector<std::string> date_backing;
        result_record.reserve(rs.row_count());
        for (std::size_t row = 0; row < rs.row_count(); ++row)
        {
            if (!rs.decode_row(row, values, date_backing))
            {
                error_msg  = "pramas_query_to_results_at: malformed row payload";
                iserror    = true;
                effect_num = 0;
                result_record.clear();
                co_return 0;
            }

            T obj;
            if constexpr (ResultHasRowFill<T>)
            {
                orm::row_fill_into(obj, values);
            }
            else
            {
                char number_buffer[48];
                for (std::size_t col = 0; col < values.size(); ++col)
                {
                    const unsigned char *ptr = nullptr;
                    std::size_t len          = 0;
                    if (const std::string_view *text = std::get_if<std::string_view>(&values[col]))
                    {
                        if (text->empty())
                            continue;
                        ptr = reinterpret_cast<const unsigned char *>(text->data());
                        len = text->size();
                    }
                    else if (const std::int64_t *number = std::get_if<std::int64_t>(&values[col]))
                    {
                        const auto res = std::to_chars(number_buffer, number_buffer + sizeof(number_buffer), *number);
                        ptr            = reinterpret_cast<const unsigned char *>(number_buffer);
                        len            = static_cast<std::size_t>(res.ptr - number_buffer);
                    }
                    else if (const std::uint64_t *number = std::get_if<std::uint64_t>(&values[col]))
                    {
                        const auto res = std::to_chars(number_buffer, number_buffer + sizeof(number_buffer), *number);
                        ptr            = reinterpret_cast<const unsigned char *>(number_buffer);
                        len            = static_cast<std::size_t>(res.ptr - number_buffer);
                    }
                    else if (const double *number = std::get_if<double>(&values[col]))
                    {
                        const auto res = std::to_chars(number_buffer, number_buffer + sizeof(number_buffer), *number);
                        ptr            = reinterpret_cast<const unsigned char *>(number_buffer);
                        len            = static_cast<std::size_t>(res.ptr - number_buffer);
                    }
                    else
                    {
                        continue;  // NULL：字段留默认值
                    }
                    orm::row_set_val_at(obj, static_cast<unsigned int>(col), ptr, len, 0);
                }
            }
            result_record.emplace_back(std::move(obj));
        }

        effect_num = static_cast<unsigned int>(result_record.size());
        co_return effect_num;
    }

    // PG 二进制结果整取：所有行先读进 out，连接在 co_await 返回前已归还，之后再用
    // out.decode_row() 逐行取。与 async_query_prepared_binary 的差别是值不再随行回调失效，
    // 适合"先整取、再排序/渲染"；代价是行载荷多一次拷贝。失败时 out 不可用，返回 0。
    asio::awaitable<unsigned int> async_query_prepared_all(const std::string &rawsql,
                                                           const std::vector<http::obj_val> &params,
                                                           pg_result_set &out)
    {
        out.clear();
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();
        select_frame_guard frame_guard{this};

        try
        {
            if (db_type != DB_TYPE::POSTGRESQL)
            {
                error_msg = "async_query_prepared_all: only PostgreSQL has binary row values";
                co_return 0;
            }
            if (!exec_bind_params_guard(params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            effect_num = co_await pg_select_conn->async_fetch_prepared_collect(rawsql, params, out);

            const bool query_failed = !pg_select_conn->error_msg.empty();
            std::string query_error;
            if (query_failed)
            {
                query_error = std::move(pg_select_conn->error_msg);
            }
            const bool debug = pg_select_conn->isdebug;
            long long query_time = 0;
            if (!query_failed && debug)
            {
                pg_select_conn->finish_time();
                query_time = pg_select_conn->count_time();
            }

            // 结果已归 out，后续错误清理和调试日志都不能继续占用 select 连接。
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }

            if (query_failed)
            {
                error_msg = std::move(query_error);
                iserror = true;
                effect_num = 0;
                out.clear();
                co_return 0;
            }
            if (debug)
            {
                auto &conn_mar = get_orm_connect_mar();
                conn_mar.push_log(rawsql, std::to_string(query_time));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
            drop_select_after_exception();// 异常退出也要归还，否则连接随对象析构被扔掉且不唤醒等待者
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    unsigned int mysql_exec_query_single_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = conn_obj->get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = conn_obj->get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_single(
                *mysql_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int pg_exec_query_single_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_params_guard(params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = conn_obj->get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = conn_obj->get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_single(
                *pg_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int sqlite_exec_query_single_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = conn_obj->get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = conn_obj->get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_single(
                *sqlite_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int exec_query(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        error_msg.clear();
        if (!sql_is_select(rawsql))
        {
            error_msg  = "exec_query: only SELECT is allowed, use exec_edit_query for this statement";
            effect_num = 0;
            return 0;
        }
        if (db_type == DB_TYPE::MYSQL)
        {
            return mysql_exec_query_single_impl(rawsql, params, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            return sqlite_exec_query_single_impl(rawsql, params, result_record);
        }
        return pg_exec_query_single_impl(rawsql, params, result_record);
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> mysql_async_exec_query_single_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_single(
                *mysql_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                co_return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> pg_async_exec_query_single_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_params_guard(params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_single(
                *pg_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                co_return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> sqlite_async_exec_query_single_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_single(
                *sqlite_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                co_return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> async_exec_query(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        error_msg.clear();
        if (!sql_is_select(rawsql))
        {
            error_msg  = "exec_query: only SELECT is allowed, use exec_edit_query for this statement";
            effect_num = 0;
            co_return 0;
        }
        if (db_type == DB_TYPE::MYSQL)
        {
            co_return co_await mysql_async_exec_query_single_impl(rawsql, params, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            co_return co_await sqlite_async_exec_query_single_impl(rawsql, params, result_record);
        }
        co_return co_await pg_async_exec_query_single_impl(rawsql, params, result_record);
    }

    // prepared 协议专用入口（只取首行），语义与上游 async_query 的单行版对称，门禁同 async_exec_query。
    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> async_query_prepared(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        co_return co_await async_exec_query(rawsql, params, result_record);
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int mysql_exec_query_vec_cb_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = conn_obj->get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = conn_obj->get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_rows(
                *mysql_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [callback = std::forward<Callback>(callback)](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int ij) mutable
                {
                    std::invoke(callback, data_temp, name, ptr, len, ij % 255, 1);
                });

            if (!mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int pg_exec_query_vec_cb_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_params_guard(params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = conn_obj->get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = conn_obj->get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_rows(
                *pg_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [callback = std::forward<Callback>(callback)](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int ij) mutable
                {
                    std::invoke(callback, data_temp, name, ptr, len, ij % 255, 1);
                });

            if (!pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int sqlite_exec_query_vec_cb_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = conn_obj->get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = conn_obj->get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_rows(
                *sqlite_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [callback = std::forward<Callback>(callback)](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int ij) mutable
                {
                    std::invoke(callback, data_temp, name, ptr, len, ij % 255, 1);
                });

            if (!sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int exec_query(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record, Callback &&callback)
    {
        error_msg.clear();
        if (!sql_is_select(rawsql))
        {
            error_msg  = "exec_query: only SELECT is allowed, use exec_edit_query for this statement";
            effect_num = 0;
            return 0;
        }
        if (db_type == DB_TYPE::MYSQL)
        {
            return mysql_exec_query_vec_cb_impl(rawsql, params, result_record, std::forward<Callback>(callback));
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            return sqlite_exec_query_vec_cb_impl(rawsql, params, result_record, std::forward<Callback>(callback));
        }
        return pg_exec_query_vec_cb_impl(rawsql, params, result_record, std::forward<Callback>(callback));
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> mysql_async_exec_query_vec_cb_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_rows(
                *mysql_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [callback = std::forward<Callback>(callback)](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int ij) mutable
                {
                    std::invoke(callback, data_temp, name, ptr, len, ij % 255, 1);
                });

            if (!mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                co_return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> pg_async_exec_query_vec_cb_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_params_guard(params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_rows(
                *pg_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [callback = std::forward<Callback>(callback)](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int ij) mutable
                {
                    std::invoke(callback, data_temp, name, ptr, len, ij % 255, 1);
                });

            if (!pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                co_return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> sqlite_async_exec_query_vec_cb_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_rows(
                *sqlite_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [callback = std::forward<Callback>(callback)](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int ij) mutable
                {
                    std::invoke(callback, data_temp, name, ptr, len, ij % 255, 1);
                });

            if (!sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                co_return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> async_exec_query(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record, Callback &&callback)
    {
        error_msg.clear();
        if (!sql_is_select(rawsql))
        {
            error_msg  = "exec_query: only SELECT is allowed, use exec_edit_query for this statement";
            effect_num = 0;
            co_return 0;
        }
        if (db_type == DB_TYPE::MYSQL)
        {
            co_return co_await mysql_async_exec_query_vec_cb_impl(rawsql, params, result_record, std::forward<Callback>(callback));
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            co_return co_await sqlite_async_exec_query_vec_cb_impl(rawsql, params, result_record, std::forward<Callback>(callback));
        }
        co_return co_await pg_async_exec_query_vec_cb_impl(rawsql, params, result_record, std::forward<Callback>(callback));
    }

    // prepared 协议专用入口（带逐行回调），与上游 async_query 的回调版对称，门禁同 async_exec_query。
    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> async_query_prepared(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record, Callback &&callback)
    {
        co_return co_await async_exec_query(rawsql, params, result_record, std::forward<Callback>(callback));
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int mysql_exec_query_single_cb_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = conn_obj->get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = conn_obj->get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_single(
                *mysql_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [callback = std::forward<Callback>(callback)](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int ij) mutable
                {
                    std::invoke(callback, data_temp, name, ptr, len, ij % 255, 1);
                });

            if (!mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int pg_exec_query_single_cb_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_params_guard(params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = conn_obj->get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = conn_obj->get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_single(
                *pg_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [callback = std::forward<Callback>(callback)](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int ij) mutable
                {
                    std::invoke(callback, data_temp, name, ptr, len, ij % 255, 1);
                });

            if (!pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int sqlite_exec_query_single_cb_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = conn_obj->get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = conn_obj->get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_single(
                *sqlite_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [callback = std::forward<Callback>(callback)](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int ij) mutable
                {
                    std::invoke(callback, data_temp, name, ptr, len, ij % 255, 1);
                });

            if (!sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    unsigned int exec_query(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record, Callback &&callback)
    {
        error_msg.clear();
        if (!sql_is_select(rawsql))
        {
            error_msg  = "exec_query: only SELECT is allowed, use exec_edit_query for this statement";
            effect_num = 0;
            return 0;
        }
        if (db_type == DB_TYPE::MYSQL)
        {
            return mysql_exec_query_single_cb_impl(rawsql, params, result_record, std::forward<Callback>(callback));
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            return sqlite_exec_query_single_cb_impl(rawsql, params, result_record, std::forward<Callback>(callback));
        }
        return pg_exec_query_single_cb_impl(rawsql, params, result_record, std::forward<Callback>(callback));
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> mysql_async_exec_query_single_cb_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!mysql_select_conn)
                {
                    mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
                }
            }
            else
            {
                mysql_select_conn = co_await conn_obj->async_get_mysql_select_conn();
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_single(
                *mysql_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [callback = std::forward<Callback>(callback)](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int ij) mutable
                {
                    std::invoke(callback, data_temp, name, ptr, len, ij % 255, 1);
                });

            if (!mysql_select_conn->error_msg.empty())
            {
                mark_select_failed(mysql_select_conn);
                co_return 0;
            }

            if (mysql_select_conn->isdebug)
            {
                mysql_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_select_conn(std::move(mysql_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> pg_async_exec_query_single_cb_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_params_guard(params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_select_conn)
                {
                    pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
                }
            }
            else
            {
                pg_select_conn = co_await conn_obj->async_get_pg_select_conn();
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_single(
                *pg_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [callback = std::forward<Callback>(callback)](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int ij) mutable
                {
                    std::invoke(callback, data_temp, name, ptr, len, ij % 255, 1);
                });

            if (!pg_select_conn->error_msg.empty())
            {
                mark_select_failed(pg_select_conn);
                co_return 0;
            }

            if (pg_select_conn->isdebug)
            {
                pg_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_select_conn(std::move(pg_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> sqlite_async_exec_query_single_cb_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record, Callback &&callback)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_select_conn)
                {
                    sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
                }
            }
            else
            {
                sqlite_select_conn = co_await conn_obj->async_get_sqlite_select_conn();
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_single(
                *sqlite_select_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [callback = std::forward<Callback>(callback)](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int ij) mutable
                {
                    std::invoke(callback, data_temp, name, ptr, len, ij % 255, 1);
                });

            if (!sqlite_select_conn->error_msg.empty())
            {
                mark_select_failed(sqlite_select_conn);
                co_return 0;
            }

            if (sqlite_select_conn->isdebug)
            {
                sqlite_select_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_select_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_select_conn(std::move(sqlite_select_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> async_exec_query(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record, Callback &&callback)
    {
        error_msg.clear();
        if (!sql_is_select(rawsql))
        {
            error_msg  = "exec_query: only SELECT is allowed, use exec_edit_query for this statement";
            effect_num = 0;
            co_return 0;
        }
        if (db_type == DB_TYPE::MYSQL)
        {
            co_return co_await mysql_async_exec_query_single_cb_impl(rawsql, params, result_record, std::forward<Callback>(callback));
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            co_return co_await sqlite_async_exec_query_single_cb_impl(rawsql, params, result_record, std::forward<Callback>(callback));
        }
        co_return co_await pg_async_exec_query_single_cb_impl(rawsql, params, result_record, std::forward<Callback>(callback));
    }

    // prepared 协议专用入口（单行 + 回调），与上游 async_query 的单行回调版对称，门禁同 async_exec_query。
    template <typename T, RecordLineCallback<T> Callback>
    asio::awaitable<unsigned int> async_query_prepared(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record, Callback &&callback)
    {
        co_return co_await async_exec_query(rawsql, params, result_record, std::forward<Callback>(callback));
    }

    ////5555 exec prepared DML 带结果集，预编译 + 参数绑定，走 **edit 连接**

    template <ResultHasSetVal T>
    unsigned int mysql_exec_edit_query_vec_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!mysql_edit_conn)
                {
                    mysql_edit_conn = conn_obj->get_mysql_edit_conn();
                }
            }
            else
            {
                mysql_edit_conn = conn_obj->get_mysql_edit_conn();
            }

            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_rows(
                *mysql_edit_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!mysql_edit_conn->error_msg.empty())
            {
                mark_edit_failed(mysql_edit_conn);
                return 0;
            }

            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_edit_conn(std::move(mysql_edit_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int pg_exec_edit_query_vec_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_params_guard(params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!pg_edit_conn)
                {
                    pg_edit_conn = conn_obj->get_pg_edit_conn();
                }
            }
            else
            {
                pg_edit_conn = conn_obj->get_pg_edit_conn();
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_rows(
                *pg_edit_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!pg_edit_conn->error_msg.empty())
            {
                mark_edit_failed(pg_edit_conn);
                return 0;
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_edit_conn(std::move(pg_edit_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int sqlite_exec_edit_query_vec_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_edit_conn)
                {
                    sqlite_edit_conn = conn_obj->get_sqlite_edit_conn();
                }
            }
            else
            {
                sqlite_edit_conn = conn_obj->get_sqlite_edit_conn();
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_rows(
                *sqlite_edit_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!sqlite_edit_conn->error_msg.empty())
            {
                mark_edit_failed(sqlite_edit_conn);
                return 0;
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_edit_conn(std::move(sqlite_edit_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int exec_edit_query(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            return mysql_exec_edit_query_vec_impl(rawsql, params, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            return sqlite_exec_edit_query_vec_impl(rawsql, params, result_record);
        }
        return pg_exec_edit_query_vec_impl(rawsql, params, result_record);
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> mysql_async_exec_edit_query_vec_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!mysql_edit_conn)
                {
                    mysql_edit_conn = co_await conn_obj->async_get_mysql_edit_conn();
                }
            }
            else
            {
                mysql_edit_conn = co_await conn_obj->async_get_mysql_edit_conn();
            }

            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_rows(
                *mysql_edit_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!mysql_edit_conn->error_msg.empty())
            {
                mark_edit_failed(mysql_edit_conn);
                co_return 0;
            }

            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_edit_conn(std::move(mysql_edit_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> pg_async_exec_edit_query_vec_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_params_guard(params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_edit_conn)
                {
                    pg_edit_conn = co_await conn_obj->async_get_pg_edit_conn();
                }
            }
            else
            {
                pg_edit_conn = co_await conn_obj->async_get_pg_edit_conn();
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_rows(
                *pg_edit_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!pg_edit_conn->error_msg.empty())
            {
                mark_edit_failed(pg_edit_conn);
                co_return 0;
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_edit_conn(std::move(pg_edit_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> sqlite_async_exec_edit_query_vec_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_edit_conn)
                {
                    sqlite_edit_conn = co_await conn_obj->async_get_sqlite_edit_conn();
                }
            }
            else
            {
                sqlite_edit_conn = co_await conn_obj->async_get_sqlite_edit_conn();
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_rows(
                *sqlite_edit_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!sqlite_edit_conn->error_msg.empty())
            {
                mark_edit_failed(sqlite_edit_conn);
                co_return 0;
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_edit_conn(std::move(sqlite_edit_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> async_exec_edit_query(const std::string &rawsql, const std::vector<http::obj_val> &params, std::vector<T> &result_record)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            co_return co_await mysql_async_exec_edit_query_vec_impl(rawsql, params, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            co_return co_await sqlite_async_exec_edit_query_vec_impl(rawsql, params, result_record);
        }
        co_return co_await pg_async_exec_edit_query_vec_impl(rawsql, params, result_record);
    }

    template <ResultHasSetVal T>
    unsigned int mysql_exec_edit_query_single_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!mysql_edit_conn)
                {
                    mysql_edit_conn = conn_obj->get_mysql_edit_conn();
                }
            }
            else
            {
                mysql_edit_conn = conn_obj->get_mysql_edit_conn();
            }

            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_single(
                *mysql_edit_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!mysql_edit_conn->error_msg.empty())
            {
                mark_edit_failed(mysql_edit_conn);
                return 0;
            }

            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_edit_conn(std::move(mysql_edit_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int pg_exec_edit_query_single_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_params_guard(params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!pg_edit_conn)
                {
                    pg_edit_conn = conn_obj->get_pg_edit_conn();
                }
            }
            else
            {
                pg_edit_conn = conn_obj->get_pg_edit_conn();
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_single(
                *pg_edit_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!pg_edit_conn->error_msg.empty())
            {
                mark_edit_failed(pg_edit_conn);
                return 0;
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_edit_conn(std::move(pg_edit_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int sqlite_exec_edit_query_single_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_edit_conn)
                {
                    sqlite_edit_conn = conn_obj->get_sqlite_edit_conn();
                }
            }
            else
            {
                sqlite_edit_conn = conn_obj->get_sqlite_edit_conn();
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = exec_fetch_single(
                *sqlite_edit_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!sqlite_edit_conn->error_msg.empty())
            {
                mark_edit_failed(sqlite_edit_conn);
                return 0;
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_edit_conn(std::move(sqlite_edit_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int exec_edit_query(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            return mysql_exec_edit_query_single_impl(rawsql, params, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            return sqlite_exec_edit_query_single_impl(rawsql, params, result_record);
        }
        return pg_exec_edit_query_single_impl(rawsql, params, result_record);
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> mysql_async_exec_edit_query_single_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!mysql_edit_conn)
                {
                    mysql_edit_conn = co_await conn_obj->async_get_mysql_edit_conn();
                }
            }
            else
            {
                mysql_edit_conn = co_await conn_obj->async_get_mysql_edit_conn();
            }

            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_single(
                *mysql_edit_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!mysql_edit_conn->error_msg.empty())
            {
                mark_edit_failed(mysql_edit_conn);
                co_return 0;
            }

            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_edit_conn(std::move(mysql_edit_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> pg_async_exec_edit_query_single_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_params_guard(params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_edit_conn)
                {
                    pg_edit_conn = co_await conn_obj->async_get_pg_edit_conn();
                }
            }
            else
            {
                pg_edit_conn = co_await conn_obj->async_get_pg_edit_conn();
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_single(
                *pg_edit_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!pg_edit_conn->error_msg.empty())
            {
                mark_edit_failed(pg_edit_conn);
                co_return 0;
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_edit_conn(std::move(pg_edit_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> sqlite_async_exec_edit_query_single_impl(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (!exec_bind_guard(count_qmark(rawsql), params, error_msg))
            {
                co_return 0;
            }

            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_edit_conn)
                {
                    sqlite_edit_conn = co_await conn_obj->async_get_sqlite_edit_conn();
                }
            }
            else
            {
                sqlite_edit_conn = co_await conn_obj->async_get_sqlite_edit_conn();
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->begin_time();
            }

            [[maybe_unused]] unsigned int fetch_count = co_await async_exec_fetch_single(
                *sqlite_edit_conn,
                rawsql,
                params,
                result_record,
                effect_num,
                [](T &data_temp, const std::string &name, const unsigned char *ptr, std::size_t len, int)
                {
                    data_temp.set_val(name, ptr, len, 0);
                });

            if (!sqlite_edit_conn->error_msg.empty())
            {
                mark_edit_failed(sqlite_edit_conn);
                co_return 0;
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_edit_conn(std::move(sqlite_edit_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> async_exec_edit_query(const std::string &rawsql, const std::vector<http::obj_val> &params, T &result_record)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            co_return co_await mysql_async_exec_edit_query_single_impl(rawsql, params, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            co_return co_await sqlite_async_exec_edit_query_single_impl(rawsql, params, result_record);
        }
        co_return co_await pg_async_exec_edit_query_single_impl(rawsql, params, result_record);
    }

    ////3333 commit

    template <ResultHasSetVal T>
    unsigned int mysql_edit_query_vec_impl(const std::string &rawsql, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!mysql_edit_conn)
                {
                    mysql_edit_conn = conn_obj->get_mysql_edit_conn();
                }
            }
            else
            {
                mysql_edit_conn = conn_obj->get_mysql_edit_conn();
            }

            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->begin_time();
            }

            unsigned int fetch_count = mysql_edit_conn->fetch_directly(rawsql,
                                                                       [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                       {
                                                                           T data_temp;
                                                                           // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                           if (col_cache.empty() && col_count > 0)
                                                                           {
                                                                               col_cache.reserve(col_count);
                                                                               for (int k = 0; k < col_count; k++)
                                                                               {
                                                                                   col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                               }
                                                                           }
                                                                           for (int ij = 0; ij < col_count; ij++)
                                                                           {
                                                                               auto [ptr, len] = get_data(ij);
                                                                               if (ptr == nullptr)
                                                                               {
                                                                                   continue;
                                                                               }
                                                                               if (!col_cache[ij].empty())
                                                                               {
                                                                                   data_temp.set_val(col_cache[ij], ptr, len, 0);
                                                                               }
                                                                           }
                                                                           result_record.emplace_back(std::move(data_temp));
                                                                           effect_num++;
                                                                           return true;
                                                                       });

            if (fetch_count == 0 && !mysql_edit_conn->error_msg.empty())
            {
                mark_edit_failed(mysql_edit_conn);
                return 0;
            }
            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_edit_conn(std::move(mysql_edit_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int pg_edit_query_vec_impl(const std::string &rawsql, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!pg_edit_conn)
                {
                    pg_edit_conn = conn_obj->get_pg_edit_conn();
                }
            }
            else
            {
                pg_edit_conn = conn_obj->get_pg_edit_conn();
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->begin_time();
            }

            unsigned int fetch_count = pg_edit_conn->fetch_directly(rawsql,
                                                                    [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                    {
                                                                        T data_temp;
                                                                        // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                        if (col_cache.empty() && col_count > 0)
                                                                        {
                                                                            col_cache.reserve(col_count);
                                                                            for (int k = 0; k < col_count; k++)
                                                                            {
                                                                                col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                            }
                                                                        }
                                                                        for (int ij = 0; ij < col_count; ij++)
                                                                        {
                                                                            auto [ptr, len] = get_data(ij);
                                                                            if (ptr == nullptr)
                                                                            {
                                                                                continue;
                                                                            }
                                                                            if (!col_cache[ij].empty())
                                                                            {
                                                                                data_temp.set_val(col_cache[ij], ptr, len, 0);
                                                                            }
                                                                        }
                                                                        result_record.emplace_back(std::move(data_temp));
                                                                        effect_num++;
                                                                        return true;
                                                                    });

            if (fetch_count == 0 && !pg_edit_conn->error_msg.empty())
            {
                mark_edit_failed(pg_edit_conn);
                return 0;
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_edit_conn(std::move(pg_edit_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int sqlite_edit_query_vec_impl(const std::string &rawsql, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_edit_conn)
                {
                    sqlite_edit_conn = conn_obj->get_sqlite_edit_conn();
                }
            }
            else
            {
                sqlite_edit_conn = conn_obj->get_sqlite_edit_conn();
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->begin_time();
            }

            unsigned int fetch_count = sqlite_edit_conn->fetch_directly(rawsql,
                                                                        [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                        {
                                                                            T data_temp;
                                                                            // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                            if (col_cache.empty() && col_count > 0)
                                                                            {
                                                                                col_cache.reserve(col_count);
                                                                                for (int k = 0; k < col_count; k++)
                                                                                {
                                                                                    col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                }
                                                                            }
                                                                            for (int ij = 0; ij < col_count; ij++)
                                                                            {
                                                                                auto [ptr, len] = get_data(ij);
                                                                                if (ptr == nullptr)
                                                                                {
                                                                                    continue;
                                                                                }
                                                                                if (!col_cache[ij].empty())
                                                                                {
                                                                                    data_temp.set_val(col_cache[ij], ptr, len, 0);
                                                                                }
                                                                            }
                                                                            result_record.emplace_back(std::move(data_temp));
                                                                            effect_num++;
                                                                            return true;
                                                                        });

            if (fetch_count == 0 && !sqlite_edit_conn->error_msg.empty())
            {
                mark_edit_failed(sqlite_edit_conn);
                return 0;
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_edit_conn(std::move(sqlite_edit_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int edit_query(const std::string &rawsql, std::vector<T> &result_record)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            return mysql_edit_query_vec_impl(rawsql, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            return sqlite_edit_query_vec_impl(rawsql, result_record);
        }
        return pg_edit_query_vec_impl(rawsql, result_record);
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> mysql_async_edit_query_vec_impl(const std::string &rawsql, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!mysql_edit_conn)
                {
                    mysql_edit_conn = conn_obj->get_mysql_edit_conn();
                }
            }
            else
            {
                mysql_edit_conn = conn_obj->get_mysql_edit_conn();
            }

            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->begin_time();
            }
            unsigned int fetch_count = co_await mysql_edit_conn->async_fetch_directly(rawsql,
                                                                                      [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                      {
                                                                                          T data_temp;
                                                                                          // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                          if (col_cache.empty() && col_count > 0)
                                                                                          {
                                                                                              col_cache.reserve(col_count);
                                                                                              for (int k = 0; k < col_count; k++)
                                                                                              {
                                                                                                  col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                              }
                                                                                          }
                                                                                          for (int ij = 0; ij < col_count; ij++)
                                                                                          {
                                                                                              auto [ptr, len] = get_data(ij);
                                                                                              if (ptr == nullptr)
                                                                                              {
                                                                                                  continue;
                                                                                              }
                                                                                              if (!col_cache[ij].empty())
                                                                                              {
                                                                                                  data_temp.set_val(col_cache[ij], ptr, len, 0);
                                                                                              }
                                                                                          }
                                                                                          result_record.emplace_back(std::move(data_temp));
                                                                                          effect_num++;
                                                                                          return true;
                                                                                      });

            if (fetch_count == 0 && !mysql_edit_conn->error_msg.empty())
            {
                mark_edit_failed(mysql_edit_conn);
                co_return 0;
            }
            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_edit_conn(std::move(mysql_edit_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> pg_async_edit_query_vec_impl(const std::string &rawsql, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_edit_conn)
                {
                    pg_edit_conn = co_await conn_obj->async_get_pg_edit_conn();
                }
            }
            else
            {
                pg_edit_conn = co_await conn_obj->async_get_pg_edit_conn();
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->begin_time();
            }

            unsigned int fetch_count = co_await pg_edit_conn->async_fetch_directly(rawsql,
                                                                                   [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                   {
                                                                                       T data_temp;
                                                                                       // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                       if (col_cache.empty() && col_count > 0)
                                                                                       {
                                                                                           col_cache.reserve(col_count);
                                                                                           for (int k = 0; k < col_count; k++)
                                                                                           {
                                                                                               col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                           }
                                                                                       }
                                                                                       for (int ij = 0; ij < col_count; ij++)
                                                                                       {
                                                                                           auto [ptr, len] = get_data(ij);
                                                                                           if (ptr == nullptr)
                                                                                           {
                                                                                               continue;
                                                                                           }
                                                                                           if (!col_cache[ij].empty())
                                                                                           {
                                                                                               data_temp.set_val(col_cache[ij], ptr, len, 0);
                                                                                           }
                                                                                       }
                                                                                       result_record.emplace_back(std::move(data_temp));
                                                                                       effect_num++;
                                                                                       return true;
                                                                                   });

            if (fetch_count == 0 && !pg_edit_conn->error_msg.empty())
            {
                mark_edit_failed(pg_edit_conn);
                co_return 0;
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_edit_conn(std::move(pg_edit_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> sqlite_async_edit_query_vec_impl(const std::string &rawsql, std::vector<T> &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_edit_conn)
                {
                    sqlite_edit_conn = co_await conn_obj->async_get_sqlite_edit_conn();
                }
            }
            else
            {
                sqlite_edit_conn = co_await conn_obj->async_get_sqlite_edit_conn();
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->begin_time();
            }

            unsigned int fetch_count = co_await sqlite_edit_conn->async_fetch_directly(rawsql,
                                                                                       [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                       {
                                                                                           T data_temp;
                                                                                           // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                           if (col_cache.empty() && col_count > 0)
                                                                                           {
                                                                                               col_cache.reserve(col_count);
                                                                                               for (int k = 0; k < col_count; k++)
                                                                                               {
                                                                                                   col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                               }
                                                                                           }
                                                                                           for (int ij = 0; ij < col_count; ij++)
                                                                                           {
                                                                                               auto [ptr, len] = get_data(ij);
                                                                                               if (ptr == nullptr)
                                                                                               {
                                                                                                   continue;
                                                                                               }
                                                                                               if (!col_cache[ij].empty())
                                                                                               {
                                                                                                   data_temp.set_val(col_cache[ij], ptr, len, 0);
                                                                                               }
                                                                                           }
                                                                                           result_record.emplace_back(std::move(data_temp));
                                                                                           effect_num++;
                                                                                           return true;
                                                                                       });

            if (fetch_count == 0 && !sqlite_edit_conn->error_msg.empty())
            {
                mark_edit_failed(sqlite_edit_conn);
                co_return 0;
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_edit_conn(std::move(sqlite_edit_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> async_edit_query(const std::string &rawsql, std::vector<T> &result_record)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            co_return co_await mysql_async_edit_query_vec_impl(rawsql, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            co_return co_await sqlite_async_edit_query_vec_impl(rawsql, result_record);
        }
        co_return co_await pg_async_edit_query_vec_impl(rawsql, result_record);
    }

    template <ResultHasSetVal T>
    unsigned int mysql_edit_query_single_impl(const std::string &rawsql, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!mysql_edit_conn)
                {
                    mysql_edit_conn = conn_obj->get_mysql_edit_conn();
                }
            }
            else
            {
                mysql_edit_conn = conn_obj->get_mysql_edit_conn();
            }

            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->begin_time();
            }

            unsigned int fetch_count = mysql_edit_conn->fetch_directly(rawsql,
                                                                       [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                       {
                                                                           // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                           if (col_cache.empty() && col_count > 0)
                                                                           {
                                                                               col_cache.reserve(col_count);
                                                                               for (int k = 0; k < col_count; k++)
                                                                               {
                                                                                   col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                               }
                                                                           }
                                                                           for (int ij = 0; ij < col_count; ij++)
                                                                           {
                                                                               auto [ptr, len] = get_data(ij);
                                                                               if (ptr == nullptr)
                                                                               {
                                                                                   continue;
                                                                               }
                                                                               if (!col_cache[ij].empty())
                                                                               {
                                                                                   result_record.set_val(col_cache[ij], ptr, len, 0);
                                                                               }
                                                                           }
                                                                           effect_num++;
                                                                           return false;
                                                                       });

            if (fetch_count == 0 && !mysql_edit_conn->error_msg.empty())
            {
                mark_edit_failed(mysql_edit_conn);
                return 0;
            }
            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_edit_conn(std::move(mysql_edit_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int pg_edit_query_single_impl(const std::string &rawsql, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!pg_edit_conn)
                {
                    pg_edit_conn = conn_obj->get_pg_edit_conn();
                }
            }
            else
            {
                pg_edit_conn = conn_obj->get_pg_edit_conn();
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->begin_time();
            }

            unsigned int fetch_count = pg_edit_conn->fetch_directly(rawsql,
                                                                    [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                    {
                                                                        // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                        if (col_cache.empty() && col_count > 0)
                                                                        {
                                                                            col_cache.reserve(col_count);
                                                                            for (int k = 0; k < col_count; k++)
                                                                            {
                                                                                col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                            }
                                                                        }
                                                                        for (int ij = 0; ij < col_count; ij++)
                                                                        {
                                                                            auto [ptr, len] = get_data(ij);
                                                                            if (ptr == nullptr)
                                                                            {
                                                                                continue;
                                                                            }
                                                                            if (!col_cache[ij].empty())
                                                                            {
                                                                                result_record.set_val(col_cache[ij], ptr, len, 0);
                                                                            }
                                                                        }
                                                                        effect_num++;
                                                                        return false;// 只取首行
                                                                    });

            if (fetch_count == 0 && !pg_edit_conn->error_msg.empty())
            {
                mark_edit_failed(pg_edit_conn);
                return 0;
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_edit_conn(std::move(pg_edit_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int sqlite_edit_query_single_impl(const std::string &rawsql, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_edit_conn)
                {
                    sqlite_edit_conn = conn_obj->get_sqlite_edit_conn();
                }
            }
            else
            {
                sqlite_edit_conn = conn_obj->get_sqlite_edit_conn();
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->begin_time();
            }

            unsigned int fetch_count = sqlite_edit_conn->fetch_directly(rawsql,
                                                                        [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                        {
                                                                            // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                            if (col_cache.empty() && col_count > 0)
                                                                            {
                                                                                col_cache.reserve(col_count);
                                                                                for (int k = 0; k < col_count; k++)
                                                                                {
                                                                                    col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                }
                                                                            }
                                                                            for (int ij = 0; ij < col_count; ij++)
                                                                            {
                                                                                auto [ptr, len] = get_data(ij);
                                                                                if (ptr == nullptr)
                                                                                {
                                                                                    continue;
                                                                                }
                                                                                if (!col_cache[ij].empty())
                                                                                {
                                                                                    result_record.set_val(col_cache[ij], ptr, len, 0);
                                                                                }
                                                                            }
                                                                            effect_num++;
                                                                            return false;// only fetch first row
                                                                        });

            if (fetch_count == 0 && !sqlite_edit_conn->error_msg.empty())
            {
                mark_edit_failed(sqlite_edit_conn);
                return 0;
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_edit_conn(std::move(sqlite_edit_conn));
            }
            return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        return 0;
    }

    template <ResultHasSetVal T>
    unsigned int edit_query(const std::string &rawsql, T &result_record)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            return mysql_edit_query_single_impl(rawsql, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            return sqlite_edit_query_single_impl(rawsql, result_record);
        }
        return pg_edit_query_single_impl(rawsql, result_record);
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> mysql_async_edit_query_single_impl(const std::string &rawsql, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!mysql_edit_conn)
                {
                    mysql_edit_conn = conn_obj->get_mysql_edit_conn();
                }
            }
            else
            {
                mysql_edit_conn = conn_obj->get_mysql_edit_conn();
            }

            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->begin_time();
            }

            unsigned int fetch_count = co_await mysql_edit_conn->async_fetch_directly(rawsql,
                                                                                      [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                      {
                                                                                          // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                          if (col_cache.empty() && col_count > 0)
                                                                                          {
                                                                                              col_cache.reserve(col_count);
                                                                                              for (int k = 0; k < col_count; k++)
                                                                                              {
                                                                                                  col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                              }
                                                                                          }
                                                                                          for (int ij = 0; ij < col_count; ij++)
                                                                                          {
                                                                                              auto [ptr, len] = get_data(ij);
                                                                                              if (ptr == nullptr)
                                                                                              {
                                                                                                  continue;
                                                                                              }
                                                                                              if (!col_cache[ij].empty())
                                                                                              {
                                                                                                  result_record.set_val(col_cache[ij], ptr, len, 0);
                                                                                              }
                                                                                          }
                                                                                          effect_num++;
                                                                                          return false;
                                                                                      });

            if (fetch_count == 0 && !mysql_edit_conn->error_msg.empty())
            {
                mark_edit_failed(mysql_edit_conn);
                co_return 0;
            }
            if (mysql_edit_conn->isdebug)
            {
                mysql_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = mysql_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_mysql_edit_conn(std::move(mysql_edit_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> pg_async_edit_query_single_impl(const std::string &rawsql, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!pg_edit_conn)
                {
                    pg_edit_conn = co_await conn_obj->async_get_pg_edit_conn();
                }
            }
            else
            {
                pg_edit_conn = co_await conn_obj->async_get_pg_edit_conn();
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->begin_time();
            }

            unsigned int fetch_count = co_await pg_edit_conn->async_fetch_directly(rawsql,
                                                                                   [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                   {
                                                                                       // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                       if (col_cache.empty() && col_count > 0)
                                                                                       {
                                                                                           col_cache.reserve(col_count);
                                                                                           for (int k = 0; k < col_count; k++)
                                                                                           {
                                                                                               col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                           }
                                                                                       }
                                                                                       for (int ij = 0; ij < col_count; ij++)
                                                                                       {
                                                                                           auto [ptr, len] = get_data(ij);
                                                                                           if (ptr == nullptr)
                                                                                           {
                                                                                               continue;
                                                                                           }
                                                                                           if (!col_cache[ij].empty())
                                                                                           {
                                                                                               result_record.set_val(col_cache[ij], ptr, len, 0);
                                                                                           }
                                                                                       }
                                                                                       effect_num++;
                                                                                       return false;// 只取首行
                                                                                   });

            if (fetch_count == 0 && !pg_edit_conn->error_msg.empty())
            {
                mark_edit_failed(pg_edit_conn);
                co_return 0;
            }

            if (pg_edit_conn->isdebug)
            {
                pg_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = pg_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_pg_edit_conn(std::move(pg_edit_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> sqlite_async_edit_query_single_impl(const std::string &rawsql, T &result_record)
    {
        effect_num = 0;
        if (iserror)
        {
            co_return 0;
        }
        error_msg.clear();

        try
        {
            if (conn_obj == nullptr)
            {
                error_msg = "Please select_db() tag";
                co_return 0;
            }

            if (islock_conn)
            {
                if (!sqlite_edit_conn)
                {
                    sqlite_edit_conn = co_await conn_obj->async_get_sqlite_edit_conn();
                }
            }
            else
            {
                sqlite_edit_conn = co_await conn_obj->async_get_sqlite_edit_conn();
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->begin_time();
            }

            unsigned int fetch_count = co_await sqlite_edit_conn->async_fetch_directly(rawsql,
                                                                                       [this, &result_record, col_cache = sqlite_conn_col_name_cache_t{}](int col_count, char **col_names, auto get_data) mutable -> bool
                                                                                       {
                                                                                           // 列名缓存：同一查询列名不变，首行构建一次，避免每行每列构造临时 std::string
                                                                                           if (col_cache.empty() && col_count > 0)
                                                                                           {
                                                                                               col_cache.reserve(col_count);
                                                                                               for (int k = 0; k < col_count; k++)
                                                                                               {
                                                                                                   col_cache.emplace_back(col_names[k] ? col_names[k] : "");
                                                                                               }
                                                                                           }
                                                                                           for (int ij = 0; ij < col_count; ij++)
                                                                                           {
                                                                                               auto [ptr, len] = get_data(ij);
                                                                                               if (ptr == nullptr)
                                                                                               {
                                                                                                   continue;
                                                                                               }
                                                                                               if (!col_cache[ij].empty())
                                                                                               {
                                                                                                   result_record.set_val(col_cache[ij], ptr, len, 0);
                                                                                               }
                                                                                           }
                                                                                           effect_num++;
                                                                                           return false;// only fetch first row
                                                                                       });

            if (fetch_count == 0 && !sqlite_edit_conn->error_msg.empty())
            {
                mark_edit_failed(sqlite_edit_conn);
                co_return 0;
            }

            if (sqlite_edit_conn->isdebug)
            {
                sqlite_edit_conn->finish_time();
                auto &conn_mar    = get_orm_connect_mar();
                long long du_time = sqlite_edit_conn->count_time();
                conn_mar.push_log(rawsql, std::to_string(du_time));
            }
            if (!islock_conn)
            {
                conn_obj->back_sqlite_edit_conn(std::move(sqlite_edit_conn));
            }
            co_return effect_num;
        }
        catch (const std::exception &e)
        {
            error_msg = std::string(e.what());
        }

        co_return 0;
    }

    template <ResultHasSetVal T>
    asio::awaitable<unsigned int> async_edit_query(const std::string &rawsql, T &result_record)
    {
        if (db_type == DB_TYPE::MYSQL)
        {
            co_return co_await mysql_async_edit_query_single_impl(rawsql, result_record);
        }
        else if (db_type == DB_TYPE::SQLITE)
        {
            co_return co_await sqlite_async_edit_query_single_impl(rawsql, result_record);
        }
        co_return co_await pg_async_edit_query_single_impl(rawsql, result_record);
    }

    //// 事务从 begin_commit() 开始，必须在同一个 db_conn 对象上走完 commit() 或 rollback()。
    //// MySQL/PostgreSQL 的事务只属于这条 db_conn 借到的连接，别的调用方看不到。
    //// SQLite 一个数据库文件只有一条常驻连接：begin_commit() 开的是这条共享会话的事务，
    //// 期间其他调用方（含 ORM 模型自己借连接发出的写）也落在这个事务里，
    //// 由 hold 事务的那条线 commit 或 rollback 一起收尾。
    //// 因此 SQLite 侧要让模型写进同一个事务，必须 lock_conn(sqlite_edit_conn) 借这条连接，
    //// 且事务里只放必要的少量语句，尽快 commit 或 rollback。
    bool begin_commit();
    bool commit();
    void rollback();

    asio::awaitable<bool> async_begin_commit();
    asio::awaitable<bool> async_commit();
    asio::awaitable<void> async_rollback();

  private:
    //// transaction impl (mysql / pg / sqlite)
    bool mysql_begin_commit_impl();
    bool pg_begin_commit_impl();
    bool sqlite_begin_commit_impl();
    bool mysql_commit_impl();
    bool pg_commit_impl();
    bool sqlite_commit_impl();
    void mysql_rollback_impl();
    void pg_rollback_impl();
    void sqlite_rollback_impl();

    asio::awaitable<bool> mysql_async_begin_commit_impl();
    asio::awaitable<bool> pg_async_begin_commit_impl();
    asio::awaitable<bool> sqlite_async_begin_commit_impl();
    asio::awaitable<bool> mysql_async_commit_impl();
    asio::awaitable<bool> pg_async_commit_impl();
    asio::awaitable<bool> sqlite_async_commit_impl();
    asio::awaitable<void> mysql_async_rollback_impl();
    asio::awaitable<void> pg_async_rollback_impl();
    asio::awaitable<void> sqlite_async_rollback_impl();

    //// raw edit sql impl (mysql / pg / sqlite)
    unsigned int mysql_edit_query_impl(const std::string &rawsql);
    unsigned int pg_edit_query_impl(const std::string &rawsql);
    unsigned int sqlite_edit_query_impl(const std::string &rawsql);
    asio::awaitable<unsigned int> mysql_async_edit_query_impl(const std::string &rawsql);
    asio::awaitable<unsigned int> pg_async_edit_query_impl(const std::string &rawsql);
    asio::awaitable<unsigned int> sqlite_async_edit_query_impl(const std::string &rawsql);

    //// insert + 返回 {影响行数, 自增主键} impl（移植自各 *orm.hpp 的 save() INSERT 分支）
    std::tuple<unsigned int, unsigned long long> mysql_insert_query_impl(const std::string &rawsql);
    std::tuple<unsigned int, unsigned long long> pg_insert_query_impl(const std::string &rawsql);
    std::tuple<unsigned int, unsigned long long> sqlite_insert_query_impl(const std::string &rawsql);
    asio::awaitable<std::tuple<unsigned int, unsigned long long>> mysql_async_insert_query_impl(const std::string &rawsql);
    asio::awaitable<std::tuple<unsigned int, unsigned long long>> pg_async_insert_query_impl(const std::string &rawsql);
    asio::awaitable<std::tuple<unsigned int, unsigned long long>> sqlite_async_insert_query_impl(const std::string &rawsql);

    //// exec prepared DML-only impl (mysql / pg / sqlite)
    unsigned int mysql_exec_edit_query_impl(const std::string &rawsql, const std::vector<http::obj_val> &params);
    unsigned int pg_exec_edit_query_impl(const std::string &rawsql, const std::vector<http::obj_val> &params);
    unsigned int sqlite_exec_edit_query_impl(const std::string &rawsql, const std::vector<http::obj_val> &params);
    asio::awaitable<unsigned int> mysql_async_exec_edit_query_impl(const std::string &rawsql,
                                                                   const std::vector<http::obj_val> &params);
    asio::awaitable<unsigned int> pg_async_exec_edit_query_impl(const std::string &rawsql,
                                                                const std::vector<http::obj_val> &params);
    asio::awaitable<unsigned int> sqlite_async_exec_edit_query_impl(const std::string &rawsql,
                                                                    const std::vector<http::obj_val> &params);

  public:
    void clear()
    {
        iserror     = false;
        iscommit    = false;
        islock_conn = false;
        effect_num  = 0;
        error_msg.clear();
        mysql_select_conn.reset();
        mysql_edit_conn.reset();
        pg_select_conn.reset();
        pg_edit_conn.reset();
        sqlite_select_conn.reset();
        sqlite_edit_conn.reset();
    }

  public:
    unsigned int edit_query(const std::string &);
    asio::awaitable<unsigned int> async_edit_query(const std::string &);

    //// insert + 返回 {影响行数, 自增主键}，等价于各 *orm.hpp save() 的 INSERT 分支。
    //// 只吃裸 SQL、不耦合 ORM 对象；lastid 由调用方手动回填（如 user_m.setPK(lastid)）。
    //// - MySQL/SQLite：自增 id 来自连接隐式状态，rawsql 为普通 INSERT 即可。
    //// - PostgreSQL：rawsql 需自带 "RETURNING <pk>"（可用 commit_insert_returning()），
    ////               否则 lastid 返回 0，需调用方另行取回。
    std::tuple<unsigned int, unsigned long long> insert_query(const std::string &rawsql);
    asio::awaitable<std::tuple<unsigned int, unsigned long long>> async_insert_query(const std::string &rawsql);

  public:
    //// exec prepared DML-only（src/orm_query.cpp）
    unsigned int exec_edit_query(const std::string &rawsql, const std::vector<http::obj_val> &params);
    asio::awaitable<unsigned int> async_exec_edit_query(const std::string &rawsql,
                                                        const std::vector<http::obj_val> &params);

  public:
    //// iserror：最近一条语句执行失败（query/edit_query/exec_*）或事务 API 误用。
    //// 失败后本对象进入错误态，所有后续语句直接返回 0（不再发 SQL），
    //// 必须先处理：事务场景 rollback()，非事务场景 clear()。
    //// rollback() 执行成功后自动复位，典型写法：
    ////   ulink->begin_commit();
    ////   ulink->edit_query(sql);
    ////   if (ulink->iserror) { ulink->rollback(); } else { ulink->commit(); }
    bool iserror            = false;
    bool iscommit           = false;
    bool islock_conn        = false;
    unsigned int effect_num = 0;
    std::string dbtag;
    std::string error_msg;
    std::shared_ptr<mysql_conn_base> mysql_select_conn;
    std::shared_ptr<mysql_conn_base> mysql_edit_conn;
    std::shared_ptr<pg_conn_base> pg_select_conn;
    std::shared_ptr<pg_conn_base> pg_edit_conn;
    std::shared_ptr<sqlite_conn_base> sqlite_select_conn;
    std::shared_ptr<sqlite_conn_base> sqlite_edit_conn;
    std::shared_ptr<orm_conn_pool> conn_obj;
    DB_TYPE db_type = DB_TYPE::MYSQL;
};

}// namespace orm
#endif