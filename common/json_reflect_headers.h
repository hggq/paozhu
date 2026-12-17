#pragma once
#include <sstream>
#include <string>
#include <vector>
#include <map>

#include "types/topics_type.h"
#include "types/arena_json.h"
#include "types/techempower_json.h"
#include "department/department_type.h"
#include "img/editorupload_type.h"
#include "types/json_ref_obj.h"
#include "unicode.h"
#include "orm_col_value_variant.h"

namespace http
{
// sink 通用入口：结构体/容器经 ADL 命中生成的 void json_encode(std::string&, const T&, bool)
template <class T>
inline void json_encode_to(std::string &_out, const T &json_reflectobj, bool escape_json = true)
{
    json_encode(_out, json_reflectobj, escape_json);
}
inline void json_encode_to(std::string &_out, bool json_reflect_val, bool = true)
{
    _out += (json_reflect_val ? "true" : "false");
}
inline void json_encode_to(std::string &_out, int json_reflect_val, bool = true)
{
    _out += std::to_string(json_reflect_val);
}
inline void json_encode_to(std::string &_out, unsigned int json_reflect_val, bool = true)
{
    _out += std::to_string(json_reflect_val);
}
inline void json_encode_to(std::string &_out, long long json_reflect_val, bool = true)
{
    _out += std::to_string(json_reflect_val);
}
inline void json_encode_to(std::string &_out, unsigned long long json_reflect_val, bool = true)
{
    _out += std::to_string(json_reflect_val);
}
}

namespace psy
{


void json_encode(std::string &_out, const topics_tree_outjson_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const topics_tree_outjson_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<topics_tree_outjson_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<topics_tree_outjson_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(topics_tree_outjson_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<topics_tree_outjson_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(topics_tree_outjson_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(topics_tree_outjson_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(topics_tree_outjson_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);
}

namespace http
{


void json_encode(std::string &_out, const arena_rating_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const arena_rating_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<arena_rating_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<arena_rating_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(arena_rating_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<arena_rating_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(arena_rating_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(arena_rating_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(arena_rating_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);

void json_encode(std::string &_out, const arena_item_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const arena_item_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<arena_item_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<arena_item_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(arena_item_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<arena_item_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(arena_item_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(arena_item_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(arena_item_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);

struct arena_item_t_view_t
{
    const arena_item_t *src = nullptr;
    long long total{};
};


void json_encode(std::string &_out, const arena_item_t_view_t &v, bool escape_json = true);


template <class CALC>
inline void json_encode_view(std::string &_out, const std::vector<arena_item_t> &items, unsigned int len, CALC calc, bool escape_json = true)
{
    if (len > items.size())
    {
        len = static_cast<unsigned int>(items.size());
    }
    for (unsigned int i = 0; i < len; ++i)
    {
        if (i > 0)
        {
            _out += ",";
        }
        arena_item_t_view_t v;
        v.src = &items[i];
        calc(v);
        json_encode(_out, v, escape_json);
    }
}


void json_encode(std::string &_out, const arena_item_out_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const arena_item_out_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<arena_item_out_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<arena_item_out_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(arena_item_out_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<arena_item_out_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(arena_item_out_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(arena_item_out_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(arena_item_out_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);

void json_encode(std::string &_out, const arena_response_out_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const arena_response_out_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<arena_response_out_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<arena_response_out_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(arena_response_out_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<arena_response_out_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(arena_response_out_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(arena_response_out_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(arena_response_out_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);

void json_encode(std::string &_out, const arena_response_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const arena_response_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<arena_response_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<arena_response_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(arena_response_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<arena_response_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(arena_response_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(arena_response_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(arena_response_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);

void json_encode(std::string &_out, const arena_db_item_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const arena_db_item_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<arena_db_item_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<arena_db_item_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(arena_db_item_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<arena_db_item_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(arena_db_item_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(arena_db_item_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(arena_db_item_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);

void json_encode(std::string &_out, const arena_db_response_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const arena_db_response_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<arena_db_response_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<arena_db_response_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(arena_db_response_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<arena_db_response_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(arena_db_response_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(arena_db_response_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(arena_db_response_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);

void json_encode(std::string &_out, const fortune_row &json_reflectobj, bool escape_json = true);


std::string json_encode(const fortune_row &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<fortune_row> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<fortune_row> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(fortune_row &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<fortune_row> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(fortune_row &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(fortune_row &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(fortune_row &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);
}

namespace http
{


void json_encode(std::string &_out, const techempower_outjson_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const techempower_outjson_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<techempower_outjson_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<techempower_outjson_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(techempower_outjson_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<techempower_outjson_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(techempower_outjson_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(techempower_outjson_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(techempower_outjson_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);
}

namespace psy
{


void json_encode(std::string &_out, const department_outjson_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const department_outjson_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<department_outjson_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<department_outjson_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(department_outjson_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<department_outjson_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(department_outjson_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(department_outjson_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(department_outjson_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);

void json_encode(std::string &_out, const department_listoutjson_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const department_listoutjson_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<department_listoutjson_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<department_listoutjson_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(department_listoutjson_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<department_listoutjson_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(department_listoutjson_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(department_listoutjson_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(department_listoutjson_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);
}

namespace http
{


void json_encode(std::string &_out, const img_upload_list_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const img_upload_list_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<img_upload_list_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<img_upload_list_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(img_upload_list_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<img_upload_list_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(img_upload_list_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(img_upload_list_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(img_upload_list_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);

void json_encode(std::string &_out, const img_upload_outjson_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const img_upload_outjson_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<img_upload_outjson_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<img_upload_outjson_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(img_upload_outjson_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<img_upload_outjson_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(img_upload_outjson_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(img_upload_outjson_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(img_upload_outjson_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);
}

namespace json
{


void json_encode(std::string &_out, const json_ref_obj_recent_orders_t &json_reflectobj, bool escape_json = true);


std::string json_encode(const json_ref_obj_recent_orders_t &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<json_ref_obj_recent_orders_t> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<json_ref_obj_recent_orders_t> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(json_ref_obj_recent_orders_t &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<json_ref_obj_recent_orders_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(json_ref_obj_recent_orders_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(json_ref_obj_recent_orders_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(json_ref_obj_recent_orders_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);

void json_encode(std::string &_out, const json_ref_obj &json_reflectobj, bool escape_json = true);


std::string json_encode(const json_ref_obj &json_reflectobj, bool escape_json = true);


void json_encode(std::string &_out, const std::vector<json_ref_obj> &json_reflectobj, bool escape_json = true);


std::string json_encode(const std::vector<json_ref_obj> &json_reflectobj, bool escape_json = true);

unsigned int json_decode(json_ref_obj &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

unsigned int json_decode(std::vector<json_ref_obj> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);

void set_val(json_ref_obj &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void set_val(json_ref_obj &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype);

void row_fill(json_ref_obj &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);
}
