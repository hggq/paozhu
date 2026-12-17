#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <cstring>
#include <charconv>
#include "types/json_ref_obj.h"
#include "json_reflect_headers.h"
#include "unicode.h"
#include "func.h"
//This file is automatically created, do not edit it

namespace json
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

static unsigned int _paozhu_json_skip_value(const std::string &_json_data, unsigned int _offset)
{
    _offset = http::json_string_trim(_json_data, _offset);
    if (_offset >= _json_data.size())
    {
        return _offset;
    }
    char _c = _json_data[_offset];
    if (_c == '"')
    {
        _offset += 1;
        for (; _offset < _json_data.size(); _offset++)
        {
            if (_json_data[_offset] == 0x5C)
            {
                _offset += 1;
                continue;
            }
            if (_json_data[_offset] == '"')
            {
                _offset += 1;
                break;
            }
        }
        return _offset;
    }
    if (_c == '{' || _c == '[')
    {
        int _depth = 0;
        bool _instr = false;
        for (; _offset < _json_data.size(); _offset++)
        {
            char _ch = _json_data[_offset];
            if (_instr)
            {
                if (_ch == 0x5C)
                {
                    _offset += 1;
                    continue;
                }
                if (_ch == '"')
                {
                    _instr = false;
                }
                continue;
            }
            if (_ch == '"')
            {
                _instr = true;
                continue;
            }
            if (_ch == '{' || _ch == '[')
            {
                _depth += 1;
            }
            else if (_ch == '}' || _ch == ']')
            {
                _depth -= 1;
                if (_depth <= 0)
                {
                    _offset += 1;
                    break;
                }
            }
        }
        return _offset;
    }
    for (; _offset < _json_data.size(); _offset++)
    {
        char _ch = _json_data[_offset];
        if (_ch == ',' || _ch == '}' || _ch == ']' || _ch == 0x20 || _ch == 0x0A || _ch == 0x0D || _ch == '\t')
        {
            break;
        }
    }
    return _offset;
}


void json_encode(std::string &_out, const json_ref_obj_recent_orders_t &json_reflectobj, [[maybe_unused]] bool escape_json)
	{
_out += "{\"id\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.id);
}
else
{
    const std::string &_esc_v = (json_reflectobj.id);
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
_out += "\",\"amount\":";
{
    std::string _ftemp;
    std::stringstream _floatstream;
    _floatstream.precision(15);
    _floatstream <<(json_reflectobj.amount);
    _ftemp = _floatstream.str();
    unsigned int _fi = 0;
    for (; _fi < _ftemp.length(); _fi++)
    {
        if (_ftemp[_fi] == '.')
        {
            break;
        }
    }
    if (_fi == _ftemp.length())
    {
        _ftemp.append(".0");
    }
    _out += _ftemp;
}
_out += ",\"items\":";
_out += "[";
{
    const auto &_cv = json_reflectobj.items;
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
    _out += '"';
    }
}
_out += "]";
_out += ",\"remark\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.remark);
}
else
{
    const std::string &_esc_v = (json_reflectobj.remark);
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

    _out += "\"}";

	}


std::string json_encode(const json_ref_obj_recent_orders_t &json_reflectobj, bool escape_json)
	{
	std::string _out;
	_out.reserve(256);
	json_encode(_out, json_reflectobj, escape_json);
	return _out;
	}


void json_encode(std::string &_out, const std::vector<json_ref_obj_recent_orders_t> &json_reflectobj, bool escape_json)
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
            

std::string json_encode(const std::vector<json_ref_obj_recent_orders_t> &json_reflectobj, bool escape_json)
        {
        std::string _out;
        _out.reserve(64 + json_reflectobj.size() * 128);
        json_encode(_out, json_reflectobj, escape_json);
        return _out;
        }
              
     unsigned int json_decode(json_ref_obj_recent_orders_t &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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
                
                                    json_reflectobj.items.push_back(_json_value_name); _json_value_name.clear();  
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

                                json_reflectobj.id=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "amount"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.amount);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.amount = 0;
                                    }
                                }
                                 
                            }
                            			else if (http::str_casecmp(_json_key_name, "remark"))
                            {

                                json_reflectobj.remark=_json_value_name;     
                            }
                            
                    ////////////////////////////////////////////////////////
                    //继续循环下一个键值
                    continue;
                }
            }
        }
        return _offset;
    }
  
unsigned int json_decode(std::vector<json_ref_obj_recent_orders_t> &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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
                    json_ref_obj_recent_orders_t temp;
                    _offset=json_decode(temp,_json_data,_offset);
                    json_reflectobj.push_back(temp);
                }

            }
            
        }
        else
        {
            json_ref_obj_recent_orders_t temp;
            _offset=json_decode(temp,_json_data,_offset);
            json_reflectobj.push_back(temp);
            
        }

        return _offset; 
    }
         

// 数据库列名 -> 字段填充：orm::pramas_query_to_results 的行结构体入口。
// 列名忽略大小写全等匹配；带点列名（"rating.score"）落到同名嵌套 reflect 字段。
void set_val(json_ref_obj_recent_orders_t &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype)
{
    if (_cbuf == nullptr || _clen == 0) { return; }  // NULL / 空列：字段留默认值
    const char *_rcs = reinterpret_cast<const char *>(_cbuf);
    const std::string_view _match_name = _cname;
    if (http::str_colname_casecmp(_match_name, "id"))
    {
        json_setobj.id.assign(_rcs, _clen);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "amount"))
    {
        double _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.amount = static_cast<double>(_rv);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "items"))
    {
        json_setobj.items.clear(); http::json_string_array(std::string_view(_rcs, _clen), json_setobj.items);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "remark"))
    {
        json_setobj.remark.assign(_rcs, _clen);
        return;
    }
}


// 数据库列序 -> 成员下标填充：列序模式不比列名，要求 SELECT 列序与成员序一致。
// 嵌套 reflect 成员按它自己的成员数占下标（rating 占 2 格），整段转发给它自己的 set_val。
void set_val(json_ref_obj_recent_orders_t &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype)
{
    if (_cbuf == nullptr || _clen == 0) { return; }  // NULL / 空列：字段留默认值
    const char *_rcs = reinterpret_cast<const char *>(_cbuf);
    switch (_cidx)
    {
        case 0: { json_setobj.id.assign(_rcs, _clen); return; }
        case 1: { double _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.amount = static_cast<double>(_rv); return; }
        case 2: { json_setobj.items.clear(); http::json_string_array(std::string_view(_rcs, _clen), json_setobj.items); return; }
        case 3: { json_setobj.remark.assign(_rcs, _clen); return; }
        default: break;  // 多出来的列 / 无填充分支的成员
    }
}


// 数据库行值 -> 整行落地：orm::pramas_query_to_results_at 的行结构体入口（经 ADL 命中）。
// 下标即 SELECT 列序，直接 std::get 写成员：不比列名、不把数值往返成文本、不校验类型。
// 分支：整型/bool <- int64（无符号整型额外接 uint64），浮点 <- double，字符串/rawjson/字符串数组 <- string_view。
// 列数少于成员数时越界的成员留默认值（_jrn = 本结构体起始下标之后的可用列数）；多出来的列忽略。
// 接不到的分支该成员留默认值；嵌套 reflect 成员按自身成员数占段，带基址转发给它自己的 row_fill。
void row_fill(json_ref_obj_recent_orders_t &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase)
{
    const std::size_t _jrn = json_values.size() > static_cast<std::size_t>(_jrobase)
                             ? json_values.size() - static_cast<std::size_t>(_jrobase) : 0ULL;
    if (0ULL < _jrn) { if (const auto *_rfv = std::get_if<std::string_view>(&json_values[_jrobase + 0ULL])) { json_setobj.id.assign(_rfv->data(), _rfv->size()); } }
    if (1ULL < _jrn) { if (const auto *_rfv = std::get_if<double>(&json_values[_jrobase + 1ULL])) { json_setobj.amount = static_cast<double>(*_rfv); } }
    if (2ULL < _jrn) { if (const auto *_rfv = std::get_if<std::string_view>(&json_values[_jrobase + 2ULL])) { json_setobj.items.clear(); http::json_string_array(*_rfv, json_setobj.items); } }
    if (3ULL < _jrn) { if (const auto *_rfv = std::get_if<std::string_view>(&json_values[_jrobase + 3ULL])) { json_setobj.remark.assign(_rfv->data(), _rfv->size()); } }
}


void json_encode(std::string &_out, const json_ref_obj &json_reflectobj, [[maybe_unused]] bool escape_json)
	{
_out += "{\"status\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.status);
}
else
{
    const std::string &_esc_v = (json_reflectobj.status);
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
_out += "\",\"code\":";
{
    long long _iv = (long long)(json_reflectobj.code);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"api_version\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.api_version);
}
else
{
    const std::string &_esc_v = (json_reflectobj.api_version);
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
_out += "\",\"config\":";
_out += "{\"debug\":";
_out += (json_reflectobj.config.debug ? "true" : "false");
_out += ",\"timeout\":";
{
    std::string _ftemp;
    std::stringstream _floatstream;
    _floatstream.precision(15);
    _floatstream <<(json_reflectobj.config.timeout);
    _ftemp = _floatstream.str();
    unsigned int _fi = 0;
    for (; _fi < _ftemp.length(); _fi++)
    {
        if (_ftemp[_fi] == '.')
        {
            break;
        }
    }
    if (_fi == _ftemp.length())
    {
        _ftemp.append(".0");
    }
    _out += _ftemp;
}
_out += ",\"retry\":";
{
    long long _iv = (long long)(json_reflectobj.config.retry);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"nullable_field\":";
if ((json_reflectobj.config.nullable_field).empty())
{
    _out += "null";
}
else
{
    _out += json_reflectobj.config.nullable_field;
}

    _out += "}";
_out += ",\"user\":";
_out += "{\"id\":";
{
    long long _iv = (long long)(json_reflectobj.user.id);
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
_out += ",\"name\":";
_out += "{\"zh\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.user.name.zh);
}
else
{
    const std::string &_esc_v = (json_reflectobj.user.name.zh);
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
_out += "\",\"en\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.user.name.en);
}
else
{
    const std::string &_esc_v = (json_reflectobj.user.name.en);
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
_out += "\",\"ar\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.user.name.ar);
}
else
{
    const std::string &_esc_v = (json_reflectobj.user.name.ar);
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

    _out += "\"}";
_out += ",\"bio\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.user.bio);
}
else
{
    const std::string &_esc_v = (json_reflectobj.user.bio);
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
_out += "\",\"address\":";
_out += "{\"street\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.user.address.street);
}
else
{
    const std::string &_esc_v = (json_reflectobj.user.address.street);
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
_out += "\",\"city\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.user.address.city);
}
else
{
    const std::string &_esc_v = (json_reflectobj.user.address.city);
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
_out += "\",\"geo\":";
_out += "{\"lat\":";
{
    std::string _ftemp;
    std::stringstream _floatstream;
    _floatstream.precision(15);
    _floatstream <<(json_reflectobj.user.address.geo.lat);
    _ftemp = _floatstream.str();
    unsigned int _fi = 0;
    for (; _fi < _ftemp.length(); _fi++)
    {
        if (_ftemp[_fi] == '.')
        {
            break;
        }
    }
    if (_fi == _ftemp.length())
    {
        _ftemp.append(".0");
    }
    _out += _ftemp;
}
_out += ",\"lng\":";
{
    std::string _ftemp;
    std::stringstream _floatstream;
    _floatstream.precision(15);
    _floatstream <<(json_reflectobj.user.address.geo.lng);
    _ftemp = _floatstream.str();
    unsigned int _fi = 0;
    for (; _fi < _ftemp.length(); _fi++)
    {
        if (_ftemp[_fi] == '.')
        {
            break;
        }
    }
    if (_fi == _ftemp.length())
    {
        _ftemp.append(".0");
    }
    _out += _ftemp;
}

    _out += "}";

    _out += "}";
_out += ",\"tags\":";
_out += "[";
{
    const auto &_cv = json_reflectobj.user.tags;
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
    _out += '"';
    }
}
_out += "]";
_out += ",\"settings\":";
_out += "{\"notifications\":";
_out += (json_reflectobj.user.settings.notifications ? "true" : "false");
_out += ",\"language\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.user.settings.language);
}
else
{
    const std::string &_esc_v = (json_reflectobj.user.settings.language);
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

    _out += "\"}";

    _out += "}";
_out += ",\"recent_orders\":";
_out += "[";
for (unsigned int i = 0; i < json_reflectobj.recent_orders.size(); i++)
{
    if (i > 0)
    {
        _out += ",";
    }
    json_encode(_out, json_reflectobj.recent_orders[i], escape_json);
}
_out += "]";
_out += ",\"escape_sequence_test\":";
_out += "{\"quotes\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.escape_sequence_test.quotes);
}
else
{
    const std::string &_esc_v = (json_reflectobj.escape_sequence_test.quotes);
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
_out += "\",\"backslash\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.escape_sequence_test.backslash);
}
else
{
    const std::string &_esc_v = (json_reflectobj.escape_sequence_test.backslash);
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
_out += "\",\"json_boundary\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.escape_sequence_test.json_boundary);
}
else
{
    const std::string &_esc_v = (json_reflectobj.escape_sequence_test.json_boundary);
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
_out += "\",\"unicode_emoji_raw\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.escape_sequence_test.unicode_emoji_raw);
}
else
{
    const std::string &_esc_v = (json_reflectobj.escape_sequence_test.unicode_emoji_raw);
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

    _out += "\"}";
_out += ",\"nested_arrays_test\":";
if ((json_reflectobj.nested_arrays_test).empty())
{
    _out += "null";
}
else
{
    _out += json_reflectobj.nested_arrays_test;
}
_out += ",\"metadata\":";
_out += "{\"generated_at\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.metadata.generated_at);
}
else
{
    const std::string &_esc_v = (json_reflectobj.metadata.generated_at);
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
_out += "\",\"source\":\"";
if (escape_json)
{
    _out += http::utf8_to_jsonstring(json_reflectobj.metadata.source);
}
else
{
    const std::string &_esc_v = (json_reflectobj.metadata.source);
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
_out += "\",\"rnd_seed\":";
{
    std::string _ftemp;
    std::stringstream _floatstream;
    _floatstream.precision(15);
    _floatstream <<(json_reflectobj.metadata.rnd_seed);
    _ftemp = _floatstream.str();
    unsigned int _fi = 0;
    for (; _fi < _ftemp.length(); _fi++)
    {
        if (_ftemp[_fi] == '.')
        {
            break;
        }
    }
    if (_fi == _ftemp.length())
    {
        _ftemp.append(".0");
    }
    _out += _ftemp;
}

    _out += "}";

    _out += "}";

	}


std::string json_encode(const json_ref_obj &json_reflectobj, bool escape_json)
	{
	std::string _out;
	_out.reserve(256);
	json_encode(_out, json_reflectobj, escape_json);
	return _out;
	}


void json_encode(std::string &_out, const std::vector<json_ref_obj> &json_reflectobj, bool escape_json)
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
            

std::string json_encode(const std::vector<json_ref_obj> &json_reflectobj, bool escape_json)
        {
        std::string _out;
        _out.reserve(64 + json_reflectobj.size() * 128);
        json_encode(_out, json_reflectobj, escape_json);
        return _out;
        }
              
     unsigned int json_decode(json_ref_obj &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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
                    
                    
                    if (http::str_casecmp(_json_key_name, "nested_arrays_test"))
                    {
                        unsigned int _raw_begin=_offset;
                        unsigned int _raw_end=_paozhu_json_skip_value(_json_data,_offset);
                        if(_raw_end>_raw_begin && _raw_end<=_json_data.size())
                        {
                            json_reflectobj.nested_arrays_test.assign(_json_data,_raw_begin,_raw_end-_raw_begin);
                        }
                        _offset=_raw_end;
                        if(_offset>0){_offset-=1;}
                        continue;
                    }
                    
                    if(_offset < _json_data.size() &&_json_data[_offset]=='{')
                    {   //还是一个对象，表示有嵌套对象
                        //1 内置 struct map<std::string,*>
                        //递归代码
                    
                            if (http::str_casecmp(_json_key_name, "config"))
                            {  

            for(;_offset<_json_data.size();_offset++)
            {
                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x7D)
                {
                    _offset+=1;
                    break;
                }

                //直到引号
                if(_json_data[_offset]==0x22)
                {
                    temp_offset=_offset;
                    _json_value_name.clear();
                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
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
                    //键名 后就是键值类型 循环去除空格
                    _offset=http::json_string_trim(_json_data,_offset);
                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                    {
                        return _offset; 
                    }
                    _offset++;
                    _offset=http::json_string_trim(_json_data,_offset);

                    
                    if (http::str_casecmp(_json_key_name, "nullable_field"))
                    {
                        unsigned int _raw_begin=_offset;
                        unsigned int _raw_end=_paozhu_json_skip_value(_json_data,_offset);
                        if(_raw_end>_raw_begin && _raw_end<=_json_data.size())
                        {
                            json_reflectobj.config.nullable_field.assign(_json_data,_raw_begin,_raw_end-_raw_begin);
                        }
                        _offset=_raw_end;
                        if(_offset>0){_offset-=1;}
                        continue;
                    }
                    
                    if(_offset < _json_data.size() && _json_data[_offset]=='{')
                    {   //还是一个对象，表示有嵌套对象
                    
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
                        
                        if( _offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                        {
                            _offset-=1;
                        }  
                        continue;    
                    }
                    else if(_json_data[_offset]=='[')
                    {   //表示有数组 
                    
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
                          
                        if(_offset < _json_data.size() && _json_data[_offset]==']')
                        {
                            _offset-=1;
                        }
                        //嵌套对象收尾的 `}` 子级已停在原地，交给 continue 后的 ++ 越过它，回到父层继续后续字段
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
                        //让前面循环退出或返回 主要与数组不同这里是大括号
                        if(_offset < _json_data.size() && _json_data[_offset]=='}')
                        {
                            _offset-=1;
                        }
                    }
                    if (http::str_casecmp(_json_key_name, "debug"))
                            {
                                json_reflectobj.config.debug = (_json_value_name=="true"||_json_value_name=="1"||_json_value_name=="TRUE"||_json_value_name=="True");     
                            }
                            			else if (http::str_casecmp(_json_key_name, "timeout"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.config.timeout);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.config.timeout = 0;
                                    }
                                }
                                 
                            }
                            			else if (http::str_casecmp(_json_key_name, "retry"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.config.retry);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.config.retry = 0;
                                    }
                                }
                                 
                            }
                              
                    //直接下一个，不用处理键值
                    continue;   

                }
            }

                 
                            }
                            
                            if (http::str_casecmp(_json_key_name, "user"))
                            {  

            for(;_offset<_json_data.size();_offset++)
            {
                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x7D)
                {
                    _offset+=1;
                    break;
                }

                //直到引号
                if(_json_data[_offset]==0x22)
                {
                    temp_offset=_offset;
                    _json_value_name.clear();
                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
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
                    //键名 后就是键值类型 循环去除空格
                    _offset=http::json_string_trim(_json_data,_offset);
                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                    {
                        return _offset; 
                    }
                    _offset++;
                    _offset=http::json_string_trim(_json_data,_offset);

                    
                    if(_offset < _json_data.size() && _json_data[_offset]=='{')
                    {   //还是一个对象，表示有嵌套对象
                    
                            if (http::str_casecmp(_json_key_name, "name"))
                            {  

            for(;_offset<_json_data.size();_offset++)
            {
                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x7D)
                {
                    _offset+=1;
                    break;
                }

                //直到引号
                if(_json_data[_offset]==0x22)
                {
                    temp_offset=_offset;
                    _json_value_name.clear();
                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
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
                    //键名 后就是键值类型 循环去除空格
                    _offset=http::json_string_trim(_json_data,_offset);
                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                    {
                        return _offset; 
                    }
                    _offset++;
                    _offset=http::json_string_trim(_json_data,_offset);

                    
                    if(_offset < _json_data.size() && _json_data[_offset]=='{')
                    {   //还是一个对象，表示有嵌套对象
                    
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
                        
                        if( _offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                        {
                            _offset-=1;
                        }  
                        continue;    
                    }
                    else if(_json_data[_offset]=='[')
                    {   //表示有数组 
                    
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
                          
                        if(_offset < _json_data.size() && _json_data[_offset]==']')
                        {
                            _offset-=1;
                        }
                        //嵌套对象收尾的 `}` 子级已停在原地，交给 continue 后的 ++ 越过它，回到父层继续后续字段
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
                        //让前面循环退出或返回 主要与数组不同这里是大括号
                        if(_offset < _json_data.size() && _json_data[_offset]=='}')
                        {
                            _offset-=1;
                        }
                    }
                    if (http::str_casecmp(_json_key_name, "zh"))
                            {

                                json_reflectobj.user.name.zh=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "en"))
                            {

                                json_reflectobj.user.name.en=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "ar"))
                            {

                                json_reflectobj.user.name.ar=_json_value_name;     
                            }
                              
                    //直接下一个，不用处理键值
                    continue;   

                }
            }

                 
                            }
                            
                            if (http::str_casecmp(_json_key_name, "address"))
                            {  

            for(;_offset<_json_data.size();_offset++)
            {
                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x7D)
                {
                    _offset+=1;
                    break;
                }

                //直到引号
                if(_json_data[_offset]==0x22)
                {
                    temp_offset=_offset;
                    _json_value_name.clear();
                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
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
                    //键名 后就是键值类型 循环去除空格
                    _offset=http::json_string_trim(_json_data,_offset);
                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                    {
                        return _offset; 
                    }
                    _offset++;
                    _offset=http::json_string_trim(_json_data,_offset);

                    
                    if(_offset < _json_data.size() && _json_data[_offset]=='{')
                    {   //还是一个对象，表示有嵌套对象
                    
                            if (http::str_casecmp(_json_key_name, "geo"))
                            {  

            for(;_offset<_json_data.size();_offset++)
            {
                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x7D)
                {
                    _offset+=1;
                    break;
                }

                //直到引号
                if(_json_data[_offset]==0x22)
                {
                    temp_offset=_offset;
                    _json_value_name.clear();
                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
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
                    //键名 后就是键值类型 循环去除空格
                    _offset=http::json_string_trim(_json_data,_offset);
                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                    {
                        return _offset; 
                    }
                    _offset++;
                    _offset=http::json_string_trim(_json_data,_offset);

                    
                    if(_offset < _json_data.size() && _json_data[_offset]=='{')
                    {   //还是一个对象，表示有嵌套对象
                    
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
                        
                        if( _offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                        {
                            _offset-=1;
                        }  
                        continue;    
                    }
                    else if(_json_data[_offset]=='[')
                    {   //表示有数组 
                    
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
                          
                        if(_offset < _json_data.size() && _json_data[_offset]==']')
                        {
                            _offset-=1;
                        }
                        //嵌套对象收尾的 `}` 子级已停在原地，交给 continue 后的 ++ 越过它，回到父层继续后续字段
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
                        //让前面循环退出或返回 主要与数组不同这里是大括号
                        if(_offset < _json_data.size() && _json_data[_offset]=='}')
                        {
                            _offset-=1;
                        }
                    }
                    if (http::str_casecmp(_json_key_name, "lat"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.user.address.geo.lat);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.user.address.geo.lat = 0;
                                    }
                                }
                                 
                            }
                            			else if (http::str_casecmp(_json_key_name, "lng"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.user.address.geo.lng);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.user.address.geo.lng = 0;
                                    }
                                }
                                 
                            }
                              
                    //直接下一个，不用处理键值
                    continue;   

                }
            }

                 
                            }
                            
                        if( _offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                        {
                            _offset-=1;
                        }  
                        continue;    
                    }
                    else if(_json_data[_offset]=='[')
                    {   //表示有数组 
                    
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
                          
                        if(_offset < _json_data.size() && _json_data[_offset]==']')
                        {
                            _offset-=1;
                        }
                        //嵌套对象收尾的 `}` 子级已停在原地，交给 continue 后的 ++ 越过它，回到父层继续后续字段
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
                        //让前面循环退出或返回 主要与数组不同这里是大括号
                        if(_offset < _json_data.size() && _json_data[_offset]=='}')
                        {
                            _offset-=1;
                        }
                    }
                    if (http::str_casecmp(_json_key_name, "street"))
                            {

                                json_reflectobj.user.address.street=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "city"))
                            {

                                json_reflectobj.user.address.city=_json_value_name;     
                            }
                              
                    //直接下一个，不用处理键值
                    continue;   

                }
            }

                 
                            }
                            
                            if (http::str_casecmp(_json_key_name, "settings"))
                            {  

            for(;_offset<_json_data.size();_offset++)
            {
                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x7D)
                {
                    _offset+=1;
                    break;
                }

                //直到引号
                if(_json_data[_offset]==0x22)
                {
                    temp_offset=_offset;
                    _json_value_name.clear();
                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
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
                    //键名 后就是键值类型 循环去除空格
                    _offset=http::json_string_trim(_json_data,_offset);
                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                    {
                        return _offset; 
                    }
                    _offset++;
                    _offset=http::json_string_trim(_json_data,_offset);

                    
                    if(_offset < _json_data.size() && _json_data[_offset]=='{')
                    {   //还是一个对象，表示有嵌套对象
                    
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
                        
                        if( _offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                        {
                            _offset-=1;
                        }  
                        continue;    
                    }
                    else if(_json_data[_offset]=='[')
                    {   //表示有数组 
                    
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
                          
                        if(_offset < _json_data.size() && _json_data[_offset]==']')
                        {
                            _offset-=1;
                        }
                        //嵌套对象收尾的 `}` 子级已停在原地，交给 continue 后的 ++ 越过它，回到父层继续后续字段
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
                        //让前面循环退出或返回 主要与数组不同这里是大括号
                        if(_offset < _json_data.size() && _json_data[_offset]=='}')
                        {
                            _offset-=1;
                        }
                    }
                    if (http::str_casecmp(_json_key_name, "notifications"))
                            {
                                json_reflectobj.user.settings.notifications = (_json_value_name=="true"||_json_value_name=="1"||_json_value_name=="TRUE"||_json_value_name=="True");     
                            }
                            			else if (http::str_casecmp(_json_key_name, "language"))
                            {

                                json_reflectobj.user.settings.language=_json_value_name;     
                            }
                              
                    //直接下一个，不用处理键值
                    continue;   

                }
            }

                 
                            }
                            
                        if( _offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                        {
                            _offset-=1;
                        }  
                        continue;    
                    }
                    else if(_json_data[_offset]=='[')
                    {   //表示有数组 
                    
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
                
                                    json_reflectobj.user.tags.push_back(_json_value_name); _json_value_name.clear();  
                /////////////////////////////
                continue;   
            }
             
                            }
                              
                        if(_offset < _json_data.size() && _json_data[_offset]==']')
                        {
                            _offset-=1;
                        }
                        //嵌套对象收尾的 `}` 子级已停在原地，交给 continue 后的 ++ 越过它，回到父层继续后续字段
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
                        //让前面循环退出或返回 主要与数组不同这里是大括号
                        if(_offset < _json_data.size() && _json_data[_offset]=='}')
                        {
                            _offset-=1;
                        }
                    }
                    if (http::str_casecmp(_json_key_name, "id"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.user.id);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.user.id = 0;
                                    }
                                }
                                 
                            }
                            			else if (http::str_casecmp(_json_key_name, "bio"))
                            {

                                json_reflectobj.user.bio=_json_value_name;     
                            }
                              
                    //直接下一个，不用处理键值
                    continue;   

                }
            }

                 
                            }
                            
                            if (http::str_casecmp(_json_key_name, "escape_sequence_test"))
                            {  

            for(;_offset<_json_data.size();_offset++)
            {
                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x7D)
                {
                    _offset+=1;
                    break;
                }

                //直到引号
                if(_json_data[_offset]==0x22)
                {
                    temp_offset=_offset;
                    _json_value_name.clear();
                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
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
                    //键名 后就是键值类型 循环去除空格
                    _offset=http::json_string_trim(_json_data,_offset);
                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                    {
                        return _offset; 
                    }
                    _offset++;
                    _offset=http::json_string_trim(_json_data,_offset);

                    
                    if(_offset < _json_data.size() && _json_data[_offset]=='{')
                    {   //还是一个对象，表示有嵌套对象
                    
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
                        
                        if( _offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                        {
                            _offset-=1;
                        }  
                        continue;    
                    }
                    else if(_json_data[_offset]=='[')
                    {   //表示有数组 
                    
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
                          
                        if(_offset < _json_data.size() && _json_data[_offset]==']')
                        {
                            _offset-=1;
                        }
                        //嵌套对象收尾的 `}` 子级已停在原地，交给 continue 后的 ++ 越过它，回到父层继续后续字段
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
                        //让前面循环退出或返回 主要与数组不同这里是大括号
                        if(_offset < _json_data.size() && _json_data[_offset]=='}')
                        {
                            _offset-=1;
                        }
                    }
                    if (http::str_casecmp(_json_key_name, "quotes"))
                            {

                                json_reflectobj.escape_sequence_test.quotes=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "backslash"))
                            {

                                json_reflectobj.escape_sequence_test.backslash=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "json_boundary"))
                            {

                                json_reflectobj.escape_sequence_test.json_boundary=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "unicode_emoji_raw"))
                            {

                                json_reflectobj.escape_sequence_test.unicode_emoji_raw=_json_value_name;     
                            }
                              
                    //直接下一个，不用处理键值
                    continue;   

                }
            }

                 
                            }
                            
                            if (http::str_casecmp(_json_key_name, "metadata"))
                            {  

            for(;_offset<_json_data.size();_offset++)
            {
                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x7D)
                {
                    _offset+=1;
                    break;
                }

                //直到引号
                if(_json_data[_offset]==0x22)
                {
                    temp_offset=_offset;
                    _json_value_name.clear();
                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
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
                    //键名 后就是键值类型 循环去除空格
                    _offset=http::json_string_trim(_json_data,_offset);
                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                    {
                        return _offset; 
                    }
                    _offset++;
                    _offset=http::json_string_trim(_json_data,_offset);

                    
                    if(_offset < _json_data.size() && _json_data[_offset]=='{')
                    {   //还是一个对象，表示有嵌套对象
                    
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
                        
                        if( _offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                        {
                            _offset-=1;
                        }  
                        continue;    
                    }
                    else if(_json_data[_offset]=='[')
                    {   //表示有数组 
                    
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
                          
                        if(_offset < _json_data.size() && _json_data[_offset]==']')
                        {
                            _offset-=1;
                        }
                        //嵌套对象收尾的 `}` 子级已停在原地，交给 continue 后的 ++ 越过它，回到父层继续后续字段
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
                        //让前面循环退出或返回 主要与数组不同这里是大括号
                        if(_offset < _json_data.size() && _json_data[_offset]=='}')
                        {
                            _offset-=1;
                        }
                    }
                    if (http::str_casecmp(_json_key_name, "generated_at"))
                            {

                                json_reflectobj.metadata.generated_at=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "source"))
                            {

                                json_reflectobj.metadata.source=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "rnd_seed"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.metadata.rnd_seed);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.metadata.rnd_seed = 0;
                                    }
                                }
                                 
                            }
                              
                    //直接下一个，不用处理键值
                    continue;   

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

                    
                            if (http::str_casecmp(_json_key_name, "recent_orders"))
                            {
                                _offset=json_decode(json_reflectobj.recent_orders,_json_data,_offset);
                                 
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
                    if (http::str_casecmp(_json_key_name, "status"))
                            {

                                json_reflectobj.status=_json_value_name;     
                            }
                            			else if (http::str_casecmp(_json_key_name, "code"))
                            {
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), json_reflectobj.code);
                                    if (_fcres.ec != std::errc())
                                    {
                                        json_reflectobj.code = 0;
                                    }
                                }
                                 
                            }
                            			else if (http::str_casecmp(_json_key_name, "api_version"))
                            {

                                json_reflectobj.api_version=_json_value_name;     
                            }
                            
                    ////////////////////////////////////////////////////////
                    //继续循环下一个键值
                    continue;
                }
            }
        }
        return _offset;
    }
  
unsigned int json_decode(std::vector<json_ref_obj> &json_reflectobj,const std::string &_json_data,unsigned int _offset)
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
                    json_ref_obj temp;
                    _offset=json_decode(temp,_json_data,_offset);
                    json_reflectobj.push_back(temp);
                }

            }
            
        }
        else
        {
            json_ref_obj temp;
            _offset=json_decode(temp,_json_data,_offset);
            json_reflectobj.push_back(temp);
            
        }

        return _offset; 
    }
         

// 数据库列名 -> 字段填充：orm::pramas_query_to_results 的行结构体入口。
// 列名忽略大小写全等匹配；带点列名（"rating.score"）落到同名嵌套 reflect 字段。
// 无填充分支的字段（对应列被跳过）：json_ref_obj_config_t : struct, json_ref_obj_user_t : struct, recent_orders : std::vector<json_ref_obj_recent_orders_t>, json_ref_obj_escape_sequence_test_t : struct, json_ref_obj_metadata_t : struct
void set_val(json_ref_obj &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype)
{
    if (_cbuf == nullptr || _clen == 0) { return; }  // NULL / 空列：字段留默认值
    const char *_rcs = reinterpret_cast<const char *>(_cbuf);
    const std::string_view _match_name = _cname;
    if (http::str_colname_casecmp(_match_name, "status"))
    {
        json_setobj.status.assign(_rcs, _clen);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "code"))
    {
        long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.code = static_cast<long long>(_rv);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "api_version"))
    {
        json_setobj.api_version.assign(_rcs, _clen);
        return;
    }
    else if (http::str_colname_casecmp(_match_name, "nested_arrays_test"))
    {
        json_setobj.nested_arrays_test.assign(_rcs, _clen);
        return;
    }
}


// 数据库列序 -> 成员下标填充：列序模式不比列名，要求 SELECT 列序与成员序一致。
// 嵌套 reflect 成员按它自己的成员数占下标（rating 占 2 格），整段转发给它自己的 set_val。
// 这些成员占下标但没有填充分支（该列被跳过）：json_ref_obj_config_t[3] : struct, json_ref_obj_user_t[4] : struct, recent_orders[5] : std::vector<json_ref_obj_recent_orders_t>, json_ref_obj_escape_sequence_test_t[6] : struct, json_ref_obj_metadata_t[8] : struct
void set_val(json_ref_obj &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, [[maybe_unused]] unsigned char _ctype)
{
    if (_cbuf == nullptr || _clen == 0) { return; }  // NULL / 空列：字段留默认值
    const char *_rcs = reinterpret_cast<const char *>(_cbuf);
    switch (_cidx)
    {
        case 0: { json_setobj.status.assign(_rcs, _clen); return; }
        case 1: { long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); json_setobj.code = static_cast<long long>(_rv); return; }
        case 2: { json_setobj.api_version.assign(_rcs, _clen); return; }
        case 7: { json_setobj.nested_arrays_test.assign(_rcs, _clen); return; }
        default: break;  // 多出来的列 / 无填充分支的成员
    }
}


// 数据库行值 -> 整行落地：orm::pramas_query_to_results_at 的行结构体入口（经 ADL 命中）。
// 下标即 SELECT 列序，直接 std::get 写成员：不比列名、不把数值往返成文本、不校验类型。
// 分支：整型/bool <- int64（无符号整型额外接 uint64），浮点 <- double，字符串/rawjson/字符串数组 <- string_view。
// 列数少于成员数时越界的成员留默认值（_jrn = 本结构体起始下标之后的可用列数）；多出来的列忽略。
// 接不到的分支该成员留默认值；嵌套 reflect 成员按自身成员数占段，带基址转发给它自己的 row_fill。
// 这些成员占下标但没有落地分支（对应列被跳过）：json_ref_obj_config_t[3] : struct, json_ref_obj_user_t[4] : struct, recent_orders[5] : std::vector<json_ref_obj_recent_orders_t>, json_ref_obj_escape_sequence_test_t[6] : struct, json_ref_obj_metadata_t[8] : struct
void row_fill(json_ref_obj &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase)
{
    const std::size_t _jrn = json_values.size() > static_cast<std::size_t>(_jrobase)
                             ? json_values.size() - static_cast<std::size_t>(_jrobase) : 0ULL;
    if (0ULL < _jrn) { if (const auto *_rfv = std::get_if<std::string_view>(&json_values[_jrobase + 0ULL])) { json_setobj.status.assign(_rfv->data(), _rfv->size()); } }
    if (1ULL < _jrn) { if (const auto *_rfv = std::get_if<std::int64_t>(&json_values[_jrobase + 1ULL])) { json_setobj.code = static_cast<long long>(*_rfv); } }
    if (2ULL < _jrn) { if (const auto *_rfv = std::get_if<std::string_view>(&json_values[_jrobase + 2ULL])) { json_setobj.api_version.assign(_rfv->data(), _rfv->size()); } }
    if (7ULL < _jrn) { if (const auto *_rfv = std::get_if<std::string_view>(&json_values[_jrobase + 7ULL])) { json_setobj.nested_arrays_test.assign(_rfv->data(), _rfv->size()); } }
}

}
