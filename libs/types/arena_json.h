#ifndef LIBS_TYPES_ARENA_JSON_H
#define LIBS_TYPES_ARENA_JSON_H

#include <string>
#include <vector>
#include "orm_query.h"

namespace http
{
//@reflect json to_json from_json
struct arena_rating_t
{
    int score = 0;
    int count = 0;
};

// total 是 per-request 计算字段（price * qty * m），dataset.json 里不存在，
// handler 里原地写 thread_local 后再 encode。
//@reflect json to_json from_json view(total)
struct arena_item_t
{
    int id = 0;
    std::string name;
    std::string category;
    int price = 0;
    int quantity = 0;
    bool active = false;
    std::vector<std::string> tags;
    arena_rating_t rating;
    // Per-request computed field: price * quantity * multiplier.
    // Not present in dataset.json; decode leaves it at 0, caller fills it before encode.
    long long total = 0;
};

//@reflect json to_json
struct arena_item_out_t
{
    int id = 0;
    std::string_view name;
    std::string_view category;
    int price = 0;
    int quantity = 0;
    bool active = false;
    std::vector<std::string> *tags;
    arena_rating_t rating;
    // Per-request computed field: price * quantity * multiplier.
    // Not present in dataset.json; decode leaves it at 0, caller fills it before encode.
    long long total = 0;
};

//@reflect json to_json
struct arena_response_out_t
{
    std::vector<arena_item_t *> items;
    int count = 0;
};

//@reflect json to_json from_json
struct arena_response_t
{
    std::vector<arena_item_t> items;
    int count = 0;
};

// Zero-copy response wrapper: holds a pointer to the immutable dataset vector
// plus a per-request slice size. Encode callback (CALC) fills the per-item
// computed field (e.g. total = price * quantity * multiplier) without copying.
struct arena_response_view_t
{
    const std::vector<arena_item_t> *items = nullptr;
    unsigned int count = 0;
};

// async-db item — same shape as arena_item_t but WITHOUT total.
// async-db has no multiplier so its schema never carried the field.
// tags 直接放数据库 jsonb 列的原文，编码时原样吐出不加引号（rawjson）
//@reflect json to_json from_json rawjson(tags)
struct arena_db_item_t
{
    int id = 0;
    std::string name;
    std::string category;
    int price = 0;
    int quantity = 0;
    bool active = false;
    std::string tags;
    arena_rating_t rating;
};

//@reflect json to_json from_json
struct arena_db_response_t
{
    std::vector<arena_db_item_t> items;
    int count = 0;
};

// Fortunes endpoint DB row — SELECT id,message：两列正好对两个成员。
// 和 arena_db_item_t 同形状：不继承 orm::Base、不写 ORM_NAMES。
// 列名模式由生成的自由 set_val 接（按 id/message 比名），列序模式由生成的 row_fill 接（按下标）。
//@reflect json to_json from_json
struct fortune_row
{
    int id = 0;
    std::string message;
};

// 零拷贝行视图：用于 sort / 渲染，message 是 string_view 指向 fortune_row::message。
// sort 时比较/swap 都是指针级，不深拷贝 std::string。
// Zero-copy row view for sort/render: message is a string_view pointing into
// fortune_row::message. Sort compares and swaps at pointer level, no deep copy.
struct fortune_view
{
    long long id = 0;
    std::string_view message;
};

}  // namespace http

#endif
