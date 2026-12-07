#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <cstring>
#include <charconv>
#include "types/arena_json.h"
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


void json_encode(std::string &_out, const arena_rating_t &json_reflectobj, [[maybe_unused]] bool escape_json)
	{
_out += "{\"score\":";
{
    long long _iv = (long long)(json_reflectobj.score);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"count\":";
{
    long long _iv = (long long)(json_reflectobj.count);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}

    _out += "}";

	}


std::string json_encode(const arena_rating_t &json_reflectobj, bool escape_json)
	{
	std::string _out;
	_out.reserve(256);
	json_encode(_out, json_reflectobj, escape_json);
	return _out;
	}


void json_encode(std::string &_out, const std::vector<arena_rating_t> &json_reflectobj, bool escape_json)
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
            

std::string json_encode(const std::vector<arena_rating_t> &json_reflectobj, bool escape_json)
        {
        std::string _out;
        _out.reserve(64 + json_reflectobj.size() * 128);
        json_encode(_out, json_reflectobj, escape_json);
        return _out;
        }
              
     unsigned int json_decode(arena_rating_t &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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
                    if (http::str_casecmp(_json_key_name, "score"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.score);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.score = 0;
                                    }
                                }
                                 
                            }
                            			else if (http::str_casecmp(_json_key_name, "count"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.count);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.count = 0;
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
  
unsigned int json_decode(std::vector<arena_rating_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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
                    arena_rating_t temp;
                    _offset=json_decode(temp,_json_data,_offset);
                    json_reflectobj.push_back(temp);
                }

            }
            
        }
        else
        {
            arena_rating_t temp;
            _offset=json_decode(temp,_json_data,_offset);
            json_reflectobj.push_back(temp);
            
        }

        return _offset; 
    }
         

void json_encode(std::string &_out, const arena_item_t &json_reflectobj, [[maybe_unused]] bool escape_json)
	{
_out += "{\"id\":";
{
    long long _iv = (long long)(json_reflectobj.id);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"name\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.name);
}
else
{
    const std::string &_esc_v = (json_reflectobj.name);
    const char *_esc_p = _esc_v.data();
    const char *_esc_e = _esc_p + _esc_v.size();
    const char *_esc_s = _esc_p;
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
        if (_esc_h != 0ULL)
        {
            break;
        }
        _esc_p += 8;
    }
    for (; _esc_p != _esc_e; ++_esc_p)
    {
        unsigned char _esc_c = (unsigned char)(*_esc_p);
        if (jr_esc_tab.t[_esc_c] != 0)
        {
            _out.append(_esc_s, (std::size_t)(_esc_p - _esc_s));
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
            _esc_s = _esc_p + 1;
        }
    }
    _out.append(_esc_s, (std::size_t)(_esc_e - _esc_s));
}
_out += "\",\"category\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.category);
}
else
{
    const std::string &_esc_v = (json_reflectobj.category);
    const char *_esc_p = _esc_v.data();
    const char *_esc_e = _esc_p + _esc_v.size();
    const char *_esc_s = _esc_p;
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
        if (_esc_h != 0ULL)
        {
            break;
        }
        _esc_p += 8;
    }
    for (; _esc_p != _esc_e; ++_esc_p)
    {
        unsigned char _esc_c = (unsigned char)(*_esc_p);
        if (jr_esc_tab.t[_esc_c] != 0)
        {
            _out.append(_esc_s, (std::size_t)(_esc_p - _esc_s));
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
            _esc_s = _esc_p + 1;
        }
    }
    _out.append(_esc_s, (std::size_t)(_esc_e - _esc_s));
}
_out += "\",\"price\":";
{
    long long _iv = (long long)(json_reflectobj.price);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"quantity\":";
{
    long long _iv = (long long)(json_reflectobj.quantity);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"active\":";
_out += (json_reflectobj.active ? "true" : "false");
_out += ",\"tags\":";
_out += "[";
{
    const auto &_cv = json_reflectobj.tags;
    for (unsigned int i = 0; i < _cv.size(); i++)
    {
        if (i > 0)
        {
            _out += ",";
        }
        _out += '"';
if (escape_json)
{
    _out += http::utf8_to_jsonstring(_cv[i]);
}
else
{
    const std::string &_esc_v = (_cv[i]);
    const char *_esc_p = _esc_v.data();
    const char *_esc_e = _esc_p + _esc_v.size();
    const char *_esc_s = _esc_p;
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
        if (_esc_h != 0ULL)
        {
            break;
        }
        _esc_p += 8;
    }
    for (; _esc_p != _esc_e; ++_esc_p)
    {
        unsigned char _esc_c = (unsigned char)(*_esc_p);
        if (jr_esc_tab.t[_esc_c] != 0)
        {
            _out.append(_esc_s, (std::size_t)(_esc_p - _esc_s));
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
            _esc_s = _esc_p + 1;
        }
    }
    _out.append(_esc_s, (std::size_t)(_esc_e - _esc_s));
}
    _out += '"';
    }
}
_out += "]";
_out += ",\"rating\":";
json_encode(_out, json_reflectobj.rating, escape_json);
_out += ",\"total\":";
{
    long long _iv = (long long)(json_reflectobj.total);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}

    _out += "}";

	}


std::string json_encode(const arena_item_t &json_reflectobj, bool escape_json)
	{
	std::string _out;
	_out.reserve(256);
	json_encode(_out, json_reflectobj, escape_json);
	return _out;
	}


void json_encode(std::string &_out, const std::vector<arena_item_t> &json_reflectobj, bool escape_json)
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
            

std::string json_encode(const std::vector<arena_item_t> &json_reflectobj, bool escape_json)
        {
        std::string _out;
        _out.reserve(64 + json_reflectobj.size() * 128);
        json_encode(_out, json_reflectobj, escape_json);
        return _out;
        }
            

void json_encode(std::string &_out, const arena_item_t_view_t &v, [[maybe_unused]] bool escape_json)
	{
_out += "{\"id\":";
{
    long long _iv = (long long)(v.src->id);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"name\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(v.src->name);
}
else
{
    const std::string &_esc_v = (v.src->name);
    const char *_esc_p = _esc_v.data();
    const char *_esc_e = _esc_p + _esc_v.size();
    const char *_esc_s = _esc_p;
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
        if (_esc_h != 0ULL)
        {
            break;
        }
        _esc_p += 8;
    }
    for (; _esc_p != _esc_e; ++_esc_p)
    {
        unsigned char _esc_c = (unsigned char)(*_esc_p);
        if (jr_esc_tab.t[_esc_c] != 0)
        {
            _out.append(_esc_s, (std::size_t)(_esc_p - _esc_s));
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
            _esc_s = _esc_p + 1;
        }
    }
    _out.append(_esc_s, (std::size_t)(_esc_e - _esc_s));
}
_out += "\",\"category\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(v.src->category);
}
else
{
    const std::string &_esc_v = (v.src->category);
    const char *_esc_p = _esc_v.data();
    const char *_esc_e = _esc_p + _esc_v.size();
    const char *_esc_s = _esc_p;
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
        if (_esc_h != 0ULL)
        {
            break;
        }
        _esc_p += 8;
    }
    for (; _esc_p != _esc_e; ++_esc_p)
    {
        unsigned char _esc_c = (unsigned char)(*_esc_p);
        if (jr_esc_tab.t[_esc_c] != 0)
        {
            _out.append(_esc_s, (std::size_t)(_esc_p - _esc_s));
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
            _esc_s = _esc_p + 1;
        }
    }
    _out.append(_esc_s, (std::size_t)(_esc_e - _esc_s));
}
_out += "\",\"price\":";
{
    long long _iv = (long long)(v.src->price);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"quantity\":";
{
    long long _iv = (long long)(v.src->quantity);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"active\":";
_out += (v.src->active ? "true" : "false");
_out += ",\"tags\":";
_out += "[";
{
    const auto &_cv = v.src->tags;
    for (unsigned int i = 0; i < _cv.size(); i++)
    {
        if (i > 0)
        {
            _out += ",";
        }
        _out += '"';
if (escape_json)
{
    _out += http::utf8_to_jsonstring(_cv[i]);
}
else
{
    const std::string &_esc_v = (_cv[i]);
    const char *_esc_p = _esc_v.data();
    const char *_esc_e = _esc_p + _esc_v.size();
    const char *_esc_s = _esc_p;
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
        if (_esc_h != 0ULL)
        {
            break;
        }
        _esc_p += 8;
    }
    for (; _esc_p != _esc_e; ++_esc_p)
    {
        unsigned char _esc_c = (unsigned char)(*_esc_p);
        if (jr_esc_tab.t[_esc_c] != 0)
        {
            _out.append(_esc_s, (std::size_t)(_esc_p - _esc_s));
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
            _esc_s = _esc_p + 1;
        }
    }
    _out.append(_esc_s, (std::size_t)(_esc_e - _esc_s));
}
    _out += '"';
    }
}
_out += "]";
_out += ",\"rating\":";
json_encode(_out, v.src->rating, escape_json);
_out += ",\"total\":";
{
    long long _iv = (long long)(v.total);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}

    _out += "}";

	}
  
     unsigned int json_decode(arena_item_t &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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
                    
                            if (http::str_casecmp(_json_key_name, "rating"))
                            {
                            _offset=json_decode(json_reflectobj.rating,_json_data,_offset);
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

                    
                            if (http::str_casecmp(_json_key_name, "tags"))
                            {  
            if(_json_data[_offset]==0x5B||_json_data[_offset]==0x7D)
            {
                _offset+=1;
            }

            for(;_offset<_json_data.size();_offset++)
            {
                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x5D||_json_data[_offset]==0x7D)
                {
                    _offset+=1;
                    break;
                }
                //直到引号
                if(_json_data[_offset]=='{')
                {   //还是一个对象，表示有嵌套对象
                    //_offset=psy::json_decode(_json_data,_offset);
                    //直接下一个，不用处理键值
                    //需要动态生成 std::stol bool string
                    //json_reflectobj.children.push_back(_json_key_name,_json_value_name);
                    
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
                          
                    if(_offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                    {
                        _offset-=1;
                    }
                    continue;    
                }
                else if(_json_data[_offset]=='[')
                {   //表示有数组 
                    ///////////////////////////////////////////////////////
                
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
                          
                    ///////////////////////////////////////////////////////
                    //直接下一个，不用处理键值
                    if(_offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                    {
                        _offset-=1;
                    }
                    continue;    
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
                    //json_reflectobj.children.push_back(_json_key_name,_json_value_name);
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
                    //让前面循环退出或返回 主要与对象不同这里是中括号
                    if(_offset < _json_data.size() && _json_data[_offset]==']')
                    {
                        _offset-=1;
                    }
                }
                // 数字  bool std::string 列表
                //直接下一个，不用处理键值
                /////////////////////////////
                
                                    json_reflectobj.tags.push_back(_json_value_name);  
                /////////////////////////////
                continue;   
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
                            			else if (http::str_casecmp(_json_key_name, "name"))
                            {

                                json_reflectobj.name=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "category"))
                            {

                                json_reflectobj.category=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "price"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.price);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.price = 0;
                                    }
                                }
                                 
                            }
                            			else if (http::str_casecmp(_json_key_name, "quantity"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.quantity);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.quantity = 0;
                                    }
                                }
                                 
                            }
                            			else if (http::str_casecmp(_json_key_name, "active"))
                            {
                                json_reflectobj.active = (_json_value_name=="true"||_json_value_name=="1"||_json_value_name=="TRUE"||_json_value_name=="True");     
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
                            
                    ////////////////////////////////////////////////////////
                    //继续循环下一个键值
                    continue;
                }
            }
        }
        return _offset;
    }
  
unsigned int json_decode(std::vector<arena_item_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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
                    arena_item_t temp;
                    _offset=json_decode(temp,_json_data,_offset);
                    json_reflectobj.push_back(temp);
                }

            }
            
        }
        else
        {
            arena_item_t temp;
            _offset=json_decode(temp,_json_data,_offset);
            json_reflectobj.push_back(temp);
            
        }

        return _offset; 
    }
         

void json_encode(std::string &_out, const arena_response_t &json_reflectobj, [[maybe_unused]] bool escape_json)
	{
_out += "{\"items\":";
_out += "[";
for (unsigned int i = 0; i < json_reflectobj.items.size(); i++)
{
    if (i > 0)
    {
        _out += ",";
    }
    json_encode(_out, json_reflectobj.items[i], escape_json);
}
_out += "]";
_out += ",\"count\":";
{
    long long _iv = (long long)(json_reflectobj.count);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}

    _out += "}";

	}


std::string json_encode(const arena_response_t &json_reflectobj, bool escape_json)
	{
	std::string _out;
	_out.reserve(256);
	json_encode(_out, json_reflectobj, escape_json);
	return _out;
	}


void json_encode(std::string &_out, const std::vector<arena_response_t> &json_reflectobj, bool escape_json)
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
            

std::string json_encode(const std::vector<arena_response_t> &json_reflectobj, bool escape_json)
        {
        std::string _out;
        _out.reserve(64 + json_reflectobj.size() * 128);
        json_encode(_out, json_reflectobj, escape_json);
        return _out;
        }
              
     unsigned int json_decode(arena_response_t &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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

                    
                            if (http::str_casecmp(_json_key_name, "items"))
                            {
                                _offset=json_decode(json_reflectobj.items,_json_data,_offset);
                                 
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
                    if (http::str_casecmp(_json_key_name, "count"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.count);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.count = 0;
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
  
unsigned int json_decode(std::vector<arena_response_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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
                    arena_response_t temp;
                    _offset=json_decode(temp,_json_data,_offset);
                    json_reflectobj.push_back(temp);
                }

            }
            
        }
        else
        {
            arena_response_t temp;
            _offset=json_decode(temp,_json_data,_offset);
            json_reflectobj.push_back(temp);
            
        }

        return _offset; 
    }
         
}
