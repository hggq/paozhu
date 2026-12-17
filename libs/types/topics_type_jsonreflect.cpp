#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <cstring>
#include <charconv>
#include "types/topics_type.h"
#include "json_reflect_headers.h"
#include "unicode.h"
#include "func.h"
//This file is automatically created, do not edit it

namespace psy
{

// escape_json=false 最小转义扫描表：1 = 需要转义（" \ 及 <0x20 控制符）
static constexpr struct jr_esc_tab_t
{
    unsigned char t[256];
    constexpr jr_esc_tab_t() : t()
    {
        for (int c = 0; c < 0x20; ++c)
        {
            t[c] = 1;
        }
        t[0x22] = 1;
        t[0x5C] = 1;
    }
} jr_esc_tab{};


void json_encode(std::string &_out, const topics_tree_outjson_t &json_reflectobj, [[maybe_unused]] bool escape_json)
	{
_out += "{\"id\":";
{
    unsigned long long _iv = (unsigned long long)(json_reflectobj.id);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    do { *(--_ip) = (char)('0' + (_iv % 10ULL)); _iv /= 10ULL; } while (_iv != 0ULL);
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"parentid\":";
{
    unsigned long long _iv = (unsigned long long)(json_reflectobj.parentid);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    do { *(--_ip) = (char)('0' + (_iv % 10ULL)); _iv /= 10ULL; } while (_iv != 0ULL);
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"cateid\":";
{
    unsigned long long _iv = (unsigned long long)(json_reflectobj.cateid);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    do { *(--_ip) = (char)('0' + (_iv % 10ULL)); _iv /= 10ULL; } while (_iv != 0ULL);
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"sortid\":";
{
    unsigned long long _iv = (unsigned long long)(json_reflectobj.sortid);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    do { *(--_ip) = (char)('0' + (_iv % 10ULL)); _iv /= 10ULL; } while (_iv != 0ULL);
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"value\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.value);
}
else
{
    const std::string &_esc_v = (json_reflectobj.value);
    const char *_esc_p = _esc_v.data();
    const char *_esc_e = _esc_p + _esc_v.size();
    const char *_esc_s = _esc_p;
    for (;;)
    {
        while ((std::size_t)(_esc_e - _esc_p) >= 8)
        {
            unsigned long long _esc_w;
            std::memcpy(&_esc_w, _esc_p, 8);
            const unsigned long long _esc_r01 = 0x0101010101010101ULL;
            const unsigned long long _esc_r80 = 0x8080808080808080ULL;
            unsigned long long _esc_t = _esc_w & 0xE0E0E0E0E0E0E0E0ULL;
            unsigned long long _esc_q = _esc_w ^ 0x2222222222222222ULL;
            unsigned long long _esc_b = _esc_w ^ 0x5C5C5C5C5C5C5C5CULL;
            unsigned long long _esc_h = ((_esc_t - _esc_r01) & ~_esc_t & _esc_r80)
                | ((_esc_q - _esc_r01) & ~_esc_q & _esc_r80)
                | ((_esc_b - _esc_r01) & ~_esc_b & _esc_r80);
            if (_esc_h != 0ULL) { break; }
            _esc_p += 8;
        }
        while (_esc_p != _esc_e && jr_esc_tab.t[(unsigned char)*_esc_p] == 0) { ++_esc_p; }
        if (_esc_p == _esc_e) { break; }
        _out.append(_esc_s, (std::size_t)(_esc_p - _esc_s));
        unsigned char _esc_c = (unsigned char)(*_esc_p);
        if (_esc_c == 0x22) { _out += "\\\""; }
        else if (_esc_c == 0x5C) { _out += "\\\\"; }
        else if (_esc_c == 0x08) { _out += "\\b"; }
        else if (_esc_c == 0x0C) { _out += "\\f"; }
        else if (_esc_c == 0x0A) { _out += "\\n"; }
        else if (_esc_c == 0x0D) { _out += "\\r"; }
        else if (_esc_c == 0x09) { _out += "\\t"; }
        else
        {
            static const char _esc_hex[17] = "0123456789abcdef";
            _out += "\\u00";
            _out.push_back(_esc_hex[(_esc_c >> 4) & 0x0F]);
            _out.push_back(_esc_hex[_esc_c & 0x0F]);
        }
        ++_esc_p;
        _esc_s = _esc_p;
    }
    _out.append(_esc_s, (std::size_t)(_esc_e - _esc_s));
}
_out += "\",\"urlpath\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.urlpath);
}
else
{
    const std::string &_esc_v = (json_reflectobj.urlpath);
    const char *_esc_p = _esc_v.data();
    const char *_esc_e = _esc_p + _esc_v.size();
    const char *_esc_s = _esc_p;
    for (;;)
    {
        while ((std::size_t)(_esc_e - _esc_p) >= 8)
        {
            unsigned long long _esc_w;
            std::memcpy(&_esc_w, _esc_p, 8);
            const unsigned long long _esc_r01 = 0x0101010101010101ULL;
            const unsigned long long _esc_r80 = 0x8080808080808080ULL;
            unsigned long long _esc_t = _esc_w & 0xE0E0E0E0E0E0E0E0ULL;
            unsigned long long _esc_q = _esc_w ^ 0x2222222222222222ULL;
            unsigned long long _esc_b = _esc_w ^ 0x5C5C5C5C5C5C5C5CULL;
            unsigned long long _esc_h = ((_esc_t - _esc_r01) & ~_esc_t & _esc_r80)
                | ((_esc_q - _esc_r01) & ~_esc_q & _esc_r80)
                | ((_esc_b - _esc_r01) & ~_esc_b & _esc_r80);
            if (_esc_h != 0ULL) { break; }
            _esc_p += 8;
        }
        while (_esc_p != _esc_e && jr_esc_tab.t[(unsigned char)*_esc_p] == 0) { ++_esc_p; }
        if (_esc_p == _esc_e) { break; }
        _out.append(_esc_s, (std::size_t)(_esc_p - _esc_s));
        unsigned char _esc_c = (unsigned char)(*_esc_p);
        if (_esc_c == 0x22) { _out += "\\\""; }
        else if (_esc_c == 0x5C) { _out += "\\\\"; }
        else if (_esc_c == 0x08) { _out += "\\b"; }
        else if (_esc_c == 0x0C) { _out += "\\f"; }
        else if (_esc_c == 0x0A) { _out += "\\n"; }
        else if (_esc_c == 0x0D) { _out += "\\r"; }
        else if (_esc_c == 0x09) { _out += "\\t"; }
        else
        {
            static const char _esc_hex[17] = "0123456789abcdef";
            _out += "\\u00";
            _out.push_back(_esc_hex[(_esc_c >> 4) & 0x0F]);
            _out.push_back(_esc_hex[_esc_c & 0x0F]);
        }
        ++_esc_p;
        _esc_s = _esc_p;
    }
    _out.append(_esc_s, (std::size_t)(_esc_e - _esc_s));
}
_out += "\",\"isview\":";
_out += (json_reflectobj.isview ? "true" : "false");
_out += ",\"children\":";
_out += "[";
for (unsigned int i = 0; i < json_reflectobj.children.size(); i++)
{
    if (i > 0)
    {
        _out += ",";
    }
    json_encode(_out, json_reflectobj.children[i], escape_json);
}
_out += "]";

    _out += "}";

	}


std::string json_encode(const topics_tree_outjson_t &json_reflectobj, bool escape_json)
	{
	std::string _out;
	_out.reserve(256);
	json_encode(_out, json_reflectobj, escape_json);
	return _out;
	}


void json_encode(std::string &_out, const std::vector<topics_tree_outjson_t> &json_reflectobj, bool escape_json)
        {
        _out += "[";

            for(unsigned int i=0;i<json_reflectobj.size();i++)
            {
                if(i>0)
                {
                    _out += ",";
                }
                json_encode(_out, json_reflectobj[i], escape_json);
            }

        _out += "]";
        }
            

std::string json_encode(const std::vector<topics_tree_outjson_t> &json_reflectobj, bool escape_json)
        {
        std::string _out;
        _out.reserve(64 + json_reflectobj.size() * 128);
        json_encode(_out, json_reflectobj, escape_json);
        return _out;
        }
              
     unsigned int json_decode(topics_tree_outjson_t &json_reflectobj,const std::string &_json_data,unsigned int _offset)
     {           
             bool _isarray=false;
        for(;_offset<_json_data.size();_offset++)
        {
            if(_json_data[_offset]=='{')
            {
                break;
            }
            if(_json_data[_offset]=='[')
            {
                _isarray=true;
                break;
            }
        }

        if(_isarray)
        {
            for(;_offset<_json_data.size();_offset++)
            {
                if(_json_data[_offset]=='{')
                {
                    _isarray=false;
                    break;
                }   
            }
        }

        if(_isarray==false)
        {
            if(_json_data[_offset]=='{')
            {
                _offset++;
            }
            std::string _json_key_name,_json_value_name;
            for(;_offset<_json_data.size();_offset++)
            {

                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x7D)
                {
                    return _offset;
                }
                //直到引号
                if(_json_data[_offset]==0x22)
                {
                    unsigned int temp_offset=_offset;
                    _json_value_name.clear();
                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);

                    _offset=temp_offset;
                    if(_offset < _json_data.size() &&_json_data[_offset]==0x22)
                    {
                        _offset+=1;
                    }
                    //键名 后就是键值类型 循环去除空格
                    _offset=http::json_string_trim(_json_data,_offset);
                    if(_offset < _json_data.size() &&_json_data[_offset]!=':')
                    {
                        return _offset; 
                    }
                    _offset++;
                    _offset=http::json_string_trim(_json_data,_offset);
                    
                    
                    if(_offset < _json_data.size() &&_json_data[_offset]=='{')
                    {   //还是一个对象，表示有嵌套对象
                        //1 内置 struct map<std::string,*>
                        //递归代码
                    
                            _offset++;
                            for ( ; _offset < _json_data.size(); _offset++)
                            {
                                if (_json_data[_offset] == '}')
                                {
                                    //offset++;
                                    break;
                                }
                                if (_json_data[_offset] == '"')
                                {
                                    _offset++;
                                    for ( ; _offset < _json_data.size(); _offset++)
                                    {
                                        if (_json_data[_offset] == '"'&&_json_data[_offset-1]!=0x5C)
                                        {
                                            break;
                                        }
                                    }
                                }
                            }
                                                

                        if(_offset < _json_data.size() && _json_data[_offset]==']')
                        {
                            _offset-=1;
                        }
                        //嵌套对象收尾的 `}` 子级已停在原地，交给 continue 后的 ++ 越过它，回到父层继续后续字段
                        continue;   
                    }
                    else if(_json_data[_offset]=='[')
                    {   //表示有数组 
                        //////////////////////////////////////////////////////////////////////
                        //begin level1 []
                        //vector<std::string> vector<std::pair<std::string,*>>   vector<vector<int|long|float|double>>
                        //如果是非内置类型 直接使用json_decode<>

                        //递归代码     

                    
                            if (http::str_casecmp(_json_key_name, "children"))
                            {
                                _offset=json_decode(json_reflectobj.children,_json_data,_offset);
                                 
                            }
                            
                        //直接下一个，不用处理键值
                        if(_offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                        {
                            _offset-=1;
                        }
                        continue;    
                        //end level1[]
                        ////////////////////////////////////////////////////////////////////
                    }
                    else if(_json_data[_offset]==0x22)
                    {
                        //如果键值也是字符串
                        temp_offset=_offset;
                        _json_value_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
                        _offset=temp_offset;
                        if(_json_data[_offset]==0x22)
                        {
                            if((_offset+1)<_json_data.size())
                            {
                                if(_json_data[_offset+1]!=']'&&_json_data[_offset+1]!='}')
                                {
                                    _offset+=1;
                                }
                            }
                        }
                    }
                    else
                    {
                        //表示是数字 bool NULL
                        for(;_offset<_json_data.size();_offset++)
                        {
                            //结束条件
                            if(_json_data[_offset]==','||_json_data[_offset]==']'||_json_data[_offset]=='}'||_json_data[_offset]==0x20||_json_data[_offset]==0x0A||_json_data[_offset]==0x0D||_json_data[_offset]=='\t')
                            {
                                break;
                            }
                            _json_value_name.push_back(_json_data[_offset]);
                        }
                        //让前面循环退出或返回
                        if(_offset < _json_data.size() && _json_data[_offset]=='}')
                        {
                            _offset-=1;
                        }
                    }
                    ////////////////////////////////////////////////////////
                    // level1
                    //处理对象赋值
                    if (http::str_casecmp(_json_key_name, "id"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.id);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.id = 0;
                                    }
                                }
                                 
                            }
                            else if (http::str_casecmp(_json_key_name, "parentid"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.parentid);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.parentid = 0;
                                    }
                                }
                                 
                            }
                            else if (http::str_casecmp(_json_key_name, "cateid"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.cateid);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.cateid = 0;
                                    }
                                }
                                 
                            }
                            else if (http::str_casecmp(_json_key_name, "sortid"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.sortid);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.sortid = 0;
                                    }
                                }
                                 
                            }
                            			else if (http::str_casecmp(_json_key_name, "value"))
                            {

                                json_reflectobj.value=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "urlpath"))
                            {

                                json_reflectobj.urlpath=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "isview"))
                            {
                                json_reflectobj.isview = (_json_value_name=="true"||_json_value_name=="1"||_json_value_name=="TRUE"||_json_value_name=="True");     
                            }
                            			else if (http::str_casecmp(_json_key_name, "_is_use"))
                            {
                                json_reflectobj._is_use = (_json_value_name=="true"||_json_value_name=="1"||_json_value_name=="TRUE"||_json_value_name=="True");     
                            }
                            else if (http::str_casecmp(_json_key_name, "_level"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj._level);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj._level = 0;
                                    }
                                }
                                 
                            }
                            
                    ////////////////////////////////////////////////////////
                    //继续循环下一个键值
                    continue;
                }
            }
        }
        return _offset;
    }
  
unsigned int json_decode(std::vector<topics_tree_outjson_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset)
      {          
             json_reflectobj.clear();
             bool _isarray=false;
        for(;_offset<_json_data.size();_offset++)
        {
            if(_json_data[_offset]=='{')
            {
                break;
            }
            if(_json_data[_offset]=='[')
            {
                _isarray=true;
                break;
            }
        }

        if(_isarray)
        {
            if(_json_data[_offset]=='[')
            {
                _offset+=1;
            }
            for(;_offset<_json_data.size();_offset++)
            {
                _offset=http::json_string_trim(_json_data,_offset);
                //直接返回，这样可以防插入空的对象
                if(_json_data[_offset]==0x5D)
                {
                    return _offset;
                }else if(_json_data[_offset]=='{')
                {
                    topics_tree_outjson_t temp;
                    _offset=json_decode(temp,_json_data,_offset);
                    json_reflectobj.push_back(temp);
                }

            }
            
        }
        else
        {
            topics_tree_outjson_t temp;
            _offset=json_decode(temp,_json_data,_offset);
            json_reflectobj.push_back(temp);
            
        }

        return _offset; 
    }
         

// 数据库列名 -> 字段填充：orm::pramas_query_to_results 的行结构体入口。
// 列名忽略大小写全等匹配；带点列名（"rating.score"）落到同名嵌套 reflect 字段。
// 无填充分支的字段（对应列被跳过）：children : std::vector<topics_tree_outjson_t>
void set_val(topics_tree_outjson_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype)
{
    if (_cbuf == nullptr || _clen == 0) { return; }  // NULL / 空列：字段留默认值
    const char *_rcs = reinterpret_cast<const char *>(_cbuf);
    const std::string_view _match_name = _cname;
    if (http::str_colname_casecmp(_match_name, "id"))
    {
        unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.id = static_cast<unsigned int>(_rv);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "parentid"))
    {
        unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.parentid = static_cast<unsigned int>(_rv);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "cateid"))
    {
        unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.cateid = static_cast<unsigned int>(_rv);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "sortid"))
    {
        unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.sortid = static_cast<unsigned int>(_rv);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "value"))
    {
        json_setobj.value.assign(_rcs, _clen);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "urlpath"))
    {
        json_setobj.urlpath.assign(_rcs, _clen);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "isview"))
    {
        json_setobj.isview = (_rcs[0] == 't' || _rcs[0] == 'T' || _rcs[0] == '1');
        return;
    }
}


// 数据库列序 -> 成员下标填充：列序模式不比列名，要求 SELECT 列序与成员序一致。
// 嵌套 reflect 成员按它自己的成员数占下标（rating 占 2 格），整段转发给它自己的 set_val。
// 这些成员占下标但没有填充分支（该列被跳过）：children[7] : std::vector<topics_tree_outjson_t>
void set_val(topics_tree_outjson_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype)
{
    if (_cbuf == nullptr || _clen == 0) { return; }  // NULL / 空列：字段留默认值
    const char *_rcs = reinterpret_cast<const char *>(_cbuf);
    switch (_cidx)
    {
        case 0: { unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.id = static_cast<unsigned int>(_rv); return; }
        case 1: { unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.parentid = static_cast<unsigned int>(_rv); return; }
        case 2: { unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.cateid = static_cast<unsigned int>(_rv); return; }
        case 3: { unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.sortid = static_cast<unsigned int>(_rv); return; }
        case 4: { json_setobj.value.assign(_rcs, _clen); return; }
        case 5: { json_setobj.urlpath.assign(_rcs, _clen); return; }
        case 6: { json_setobj.isview = (_rcs[0] == 't' || _rcs[0] == 'T' || _rcs[0] == '1'); return; }
        default: break;  // 多出来的列 / 无填充分支的成员
    }
}


// 数据库行值 -> 整行落地：orm::pramas_query_to_results_at 的行结构体入口（经 ADL 命中）。
// 下标即 SELECT 列序，直接 std::get 写成员：不比列名、不把数值往返成文本、不校验类型。
// 分支：整型/bool <- int64（无符号整型额外接 uint64），浮点 <- double，字符串/rawjson/字符串数组 <- string_view。
// 列数少于成员数时越界的成员留默认值（_jrn = 本结构体起始下标之后的可用列数）；多出来的列忽略。
// 接不到的分支该成员留默认值；嵌套 reflect 成员按自身成员数占段，带基址转发给它自己的 row_fill。
// 这些成员占下标但没有落地分支（对应列被跳过）：children[7] : std::vector<topics_tree_outjson_t>
void row_fill(topics_tree_outjson_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase)
{
    const std::size_t _jrn = json_values.size() > static_cast<std::size_t>(_jrobase)
                             ? json_values.size() - static_cast<std::size_t>(_jrobase) : 0ULL;
    if (0ULL < _jrn) { if (const auto *_rfv = std::get_if<std::int64_t>(&json_values[_jrobase + 0ULL])) { json_setobj.id = static_cast<unsigned int>(*_rfv); } else if (const auto *_rfuv = std::get_if<std::uint64_t>(&json_values[_jrobase + 0ULL])) { json_setobj.id = static_cast<unsigned int>(*_rfuv); } }
    if (1ULL < _jrn) { if (const auto *_rfv = std::get_if<std::int64_t>(&json_values[_jrobase + 1ULL])) { json_setobj.parentid = static_cast<unsigned int>(*_rfv); } else if (const auto *_rfuv = std::get_if<std::uint64_t>(&json_values[_jrobase + 1ULL])) { json_setobj.parentid = static_cast<unsigned int>(*_rfuv); } }
    if (2ULL < _jrn) { if (const auto *_rfv = std::get_if<std::int64_t>(&json_values[_jrobase + 2ULL])) { json_setobj.cateid = static_cast<unsigned int>(*_rfv); } else if (const auto *_rfuv = std::get_if<std::uint64_t>(&json_values[_jrobase + 2ULL])) { json_setobj.cateid = static_cast<unsigned int>(*_rfuv); } }
    if (3ULL < _jrn) { if (const auto *_rfv = std::get_if<std::int64_t>(&json_values[_jrobase + 3ULL])) { json_setobj.sortid = static_cast<unsigned int>(*_rfv); } else if (const auto *_rfuv = std::get_if<std::uint64_t>(&json_values[_jrobase + 3ULL])) { json_setobj.sortid = static_cast<unsigned int>(*_rfuv); } }
    if (4ULL < _jrn) { if (const auto *_rfv = std::get_if<std::string_view>(&json_values[_jrobase + 4ULL])) { json_setobj.value.assign(_rfv->data(), _rfv->size()); } }
    if (5ULL < _jrn) { if (const auto *_rfv = std::get_if<std::string_view>(&json_values[_jrobase + 5ULL])) { json_setobj.urlpath.assign(_rfv->data(), _rfv->size()); } }
    if (6ULL < _jrn) { if (const auto *_rfv = std::get_if<std::int64_t>(&json_values[_jrobase + 6ULL])) { json_setobj.isview = (*_rfv != 0); } }
}

}
