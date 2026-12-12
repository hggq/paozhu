#ifndef _ORM_COL_VALUE_VARIANT_H
#define _ORM_COL_VALUE_VARIANT_H

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <variant>

// prepared 查询单行的列值载体。独立成头：paozhu_cli json 生成的 row_fill 声明需要这个类型，
// 但 json_reflect_headers.h 不能为此把 asio / request 整条链拉进来。
// orm_common.h 引入本头并在其后定义 VI_* 下标常量。
namespace orm
{
using col_value_variant = std::variant<
    std::monostate,
    int64_t,
    uint64_t,
    double,
    std::string_view>;
}  // namespace orm

#endif
