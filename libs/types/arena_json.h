#ifndef LIBS_TYPES_ARENA_JSON_H
#define LIBS_TYPES_ARENA_JSON_H

#include <string>
#include <vector>

namespace http
{
//@reflect json to_json from_json
struct arena_rating_t
{
    int score = 0;
    int count = 0;
};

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
    int total = 0;
};

//@reflect json to_json from_json
struct arena_response_t
{
    std::vector<arena_item_t> items;
    int count = 0;
};

}  // namespace http

#endif
