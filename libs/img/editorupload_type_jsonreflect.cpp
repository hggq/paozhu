#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <cstring>
#include <charconv>
#include "img/editorupload_type.h"
#include "json_reflect_headers.h"
#include "unicode.h"
#include "func.h"
//This file is automatically created, do not edit it

namespace http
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


void json_encode(std::string &_out, const img_upload_list_t &json_reflectobj, [[maybe_unused]] bool escape_json)
	{
_out += "{\"url\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.url);
}
else
{
    const std::string &_esc_v = (json_reflectobj.url);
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
_out += "\",\"mtime\":";
{
    unsigned long long _iv = (unsigned long long)(json_reflectobj.mtime);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    do { *(--_ip) = (char)('0' + (_iv % 10ULL)); _iv /= 10ULL; } while (_iv != 0ULL);
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}

    _out += "}";

	}


std::string json_encode(const img_upload_list_t &json_reflectobj, bool escape_json)
	{
	std::string _out;
	_out.reserve(256);
	json_encode(_out, json_reflectobj, escape_json);
	return _out;
	}


void json_encode(std::string &_out, const std::vector<img_upload_list_t> &json_reflectobj, bool escape_json)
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
            

std::string json_encode(const std::vector<img_upload_list_t> &json_reflectobj, bool escape_json)
        {
        std::string _out;
        _out.reserve(64 + json_reflectobj.size() * 128);
        json_encode(_out, json_reflectobj, escape_json);
        return _out;
        }
              
     unsigned int json_decode(img_upload_list_t &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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

                    
                            _offset++;
                            for ( ; _offset < _json_data.size(); _offset++)
                            {
                                if (_json_data[_offset] == ']')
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
                    if (http::str_casecmp(_json_key_name, "url"))
                            {

                                json_reflectobj.url=_json_value_name;     
                            }
                            else if (http::str_casecmp(_json_key_name, "mtime"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.mtime);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.mtime = 0;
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
  
unsigned int json_decode(std::vector<img_upload_list_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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
                    img_upload_list_t temp;
                    _offset=json_decode(temp,_json_data,_offset);
                    json_reflectobj.push_back(temp);
                }

            }
            
        }
        else
        {
            img_upload_list_t temp;
            _offset=json_decode(temp,_json_data,_offset);
            json_reflectobj.push_back(temp);
            
        }

        return _offset; 
    }
         

// 数据库列名 -> 字段填充：orm::pramas_query_to_results 的行结构体入口。
// 列名忽略大小写全等匹配；带点列名（"rating.score"）落到同名嵌套 reflect 字段。
void set_val(img_upload_list_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype)
{
    if (_cbuf == nullptr || _clen == 0) { return; }  // NULL / 空列：字段留默认值
    const char *_rcs = reinterpret_cast<const char *>(_cbuf);
    const std::string_view _match_name = _cname;
    if (http::str_colname_casecmp(_match_name, "url"))
    {
        json_setobj.url.assign(_rcs, _clen);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "mtime"))
    {
        unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.mtime = static_cast<unsigned long long>(_rv);
        return;
    }
}


// 数据库列序 -> 成员下标填充：列序模式不比列名，要求 SELECT 列序与成员序一致。
// 嵌套 reflect 成员按它自己的成员数占下标（rating 占 2 格），整段转发给它自己的 set_val。
void set_val(img_upload_list_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype)
{
    if (_cbuf == nullptr || _clen == 0) { return; }  // NULL / 空列：字段留默认值
    const char *_rcs = reinterpret_cast<const char *>(_cbuf);
    switch (_cidx)
    {
        case 0: { json_setobj.url.assign(_rcs, _clen); return; }
        case 1: { unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.mtime = static_cast<unsigned long long>(_rv); return; }
        default: break;  // 多出来的列 / 无填充分支的成员
    }
}


// 数据库行值 -> 整行落地：orm::pramas_query_to_results_at 的行结构体入口（经 ADL 命中）。
// 下标即 SELECT 列序，直接 std::get 写成员：不比列名、不把数值往返成文本、不校验类型。
// 分支：整型/bool <- int64（无符号整型额外接 uint64），浮点 <- double，字符串/rawjson/字符串数组 <- string_view。
// 列数少于成员数时越界的成员留默认值（_jrn = 本结构体起始下标之后的可用列数）；多出来的列忽略。
// 接不到的分支该成员留默认值；嵌套 reflect 成员按自身成员数占段，带基址转发给它自己的 row_fill。
void row_fill(img_upload_list_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase)
{
    const std::size_t _jrn = json_values.size() > static_cast<std::size_t>(_jrobase)
                             ? json_values.size() - static_cast<std::size_t>(_jrobase) : 0ULL;
    if (0ULL < _jrn) { if (const auto *_rfv = std::get_if<std::string_view>(&json_values[_jrobase + 0ULL])) { json_setobj.url.assign(_rfv->data(), _rfv->size()); } }
    if (1ULL < _jrn) { if (const auto *_rfv = std::get_if<std::int64_t>(&json_values[_jrobase + 1ULL])) { json_setobj.mtime = static_cast<unsigned long long>(*_rfv); } else if (const auto *_rfuv = std::get_if<std::uint64_t>(&json_values[_jrobase + 1ULL])) { json_setobj.mtime = static_cast<unsigned long long>(*_rfuv); } }
}


void json_encode(std::string &_out, const img_upload_outjson_t &json_reflectobj, [[maybe_unused]] bool escape_json)
	{
_out += "{\"state\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.state);
}
else
{
    const std::string &_esc_v = (json_reflectobj.state);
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
_out += "\",\"list\":";
_out += "[";
for (unsigned int i = 0; i < json_reflectobj.list.size(); i++)
{
    if (i > 0)
    {
        _out += ",";
    }
    json_encode(_out, json_reflectobj.list[i], escape_json);
}
_out += "]";
_out += ",\"total\":";
{
    unsigned long long _iv = (unsigned long long)(json_reflectobj.total);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    do { *(--_ip) = (char)('0' + (_iv % 10ULL)); _iv /= 10ULL; } while (_iv != 0ULL);
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"start\":";
{
    unsigned long long _iv = (unsigned long long)(json_reflectobj.start);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    do { *(--_ip) = (char)('0' + (_iv % 10ULL)); _iv /= 10ULL; } while (_iv != 0ULL);
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}

    _out += "}";

	}


std::string json_encode(const img_upload_outjson_t &json_reflectobj, bool escape_json)
	{
	std::string _out;
	_out.reserve(256);
	json_encode(_out, json_reflectobj, escape_json);
	return _out;
	}


void json_encode(std::string &_out, const std::vector<img_upload_outjson_t> &json_reflectobj, bool escape_json)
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
            

std::string json_encode(const std::vector<img_upload_outjson_t> &json_reflectobj, bool escape_json)
        {
        std::string _out;
        _out.reserve(64 + json_reflectobj.size() * 128);
        json_encode(_out, json_reflectobj, escape_json);
        return _out;
        }
              
     unsigned int json_decode(img_upload_outjson_t &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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

                    
                            if (http::str_casecmp(_json_key_name, "list"))
                            {
                                _offset=json_decode(json_reflectobj.list,_json_data,_offset);
                                 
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
                    if (http::str_casecmp(_json_key_name, "state"))
                            {

                                json_reflectobj.state=_json_value_name;     
                            }
                            else if (http::str_casecmp(_json_key_name, "total"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.total);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.total = 0;
                                    }
                                }
                                 
                            }
                            else if (http::str_casecmp(_json_key_name, "start"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.start);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.start = 0;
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
  
unsigned int json_decode(std::vector<img_upload_outjson_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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
                    img_upload_outjson_t temp;
                    _offset=json_decode(temp,_json_data,_offset);
                    json_reflectobj.push_back(temp);
                }

            }
            
        }
        else
        {
            img_upload_outjson_t temp;
            _offset=json_decode(temp,_json_data,_offset);
            json_reflectobj.push_back(temp);
            
        }

        return _offset; 
    }
         

// 数据库列名 -> 字段填充：orm::pramas_query_to_results 的行结构体入口。
// 列名忽略大小写全等匹配；带点列名（"rating.score"）落到同名嵌套 reflect 字段。
// 无填充分支的字段（对应列被跳过）：list : std::vector<img_upload_list_t>
void set_val(img_upload_outjson_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype)
{
    if (_cbuf == nullptr || _clen == 0) { return; }  // NULL / 空列：字段留默认值
    const char *_rcs = reinterpret_cast<const char *>(_cbuf);
    const std::string_view _match_name = _cname;
    if (http::str_colname_casecmp(_match_name, "state"))
    {
        json_setobj.state.assign(_rcs, _clen);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "total"))
    {
        unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.total = static_cast<unsigned int>(_rv);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "start"))
    {
        unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.start = static_cast<unsigned int>(_rv);
        return;
    }
}


// 数据库列序 -> 成员下标填充：列序模式不比列名，要求 SELECT 列序与成员序一致。
// 嵌套 reflect 成员按它自己的成员数占下标（rating 占 2 格），整段转发给它自己的 set_val。
// 这些成员占下标但没有填充分支（该列被跳过）：list[1] : std::vector<img_upload_list_t>
void set_val(img_upload_outjson_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype)
{
    if (_cbuf == nullptr || _clen == 0) { return; }  // NULL / 空列：字段留默认值
    const char *_rcs = reinterpret_cast<const char *>(_cbuf);
    switch (_cidx)
    {
        case 0: { json_setobj.state.assign(_rcs, _clen); return; }
        case 2: { unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.total = static_cast<unsigned int>(_rv); return; }
        case 3: { unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.start = static_cast<unsigned int>(_rv); return; }
        default: break;  // 多出来的列 / 无填充分支的成员
    }
}


// 数据库行值 -> 整行落地：orm::pramas_query_to_results_at 的行结构体入口（经 ADL 命中）。
// 下标即 SELECT 列序，直接 std::get 写成员：不比列名、不把数值往返成文本、不校验类型。
// 分支：整型/bool <- int64（无符号整型额外接 uint64），浮点 <- double，字符串/rawjson/字符串数组 <- string_view。
// 列数少于成员数时越界的成员留默认值（_jrn = 本结构体起始下标之后的可用列数）；多出来的列忽略。
// 接不到的分支该成员留默认值；嵌套 reflect 成员按自身成员数占段，带基址转发给它自己的 row_fill。
// 这些成员占下标但没有落地分支（对应列被跳过）：list[1] : std::vector<img_upload_list_t>
void row_fill(img_upload_outjson_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase)
{
    const std::size_t _jrn = json_values.size() > static_cast<std::size_t>(_jrobase)
                             ? json_values.size() - static_cast<std::size_t>(_jrobase) : 0ULL;
    if (0ULL < _jrn) { if (const auto *_rfv = std::get_if<std::string_view>(&json_values[_jrobase + 0ULL])) { json_setobj.state.assign(_rfv->data(), _rfv->size()); } }
    if (2ULL < _jrn) { if (const auto *_rfv = std::get_if<std::int64_t>(&json_values[_jrobase + 2ULL])) { json_setobj.total = static_cast<unsigned int>(*_rfv); } else if (const auto *_rfuv = std::get_if<std::uint64_t>(&json_values[_jrobase + 2ULL])) { json_setobj.total = static_cast<unsigned int>(*_rfuv); } }
    if (3ULL < _jrn) { if (const auto *_rfv = std::get_if<std::int64_t>(&json_values[_jrobase + 3ULL])) { json_setobj.start = static_cast<unsigned int>(*_rfv); } else if (const auto *_rfuv = std::get_if<std::uint64_t>(&json_values[_jrobase + 3ULL])) { json_setobj.start = static_cast<unsigned int>(*_rfuv); } }
}

}
