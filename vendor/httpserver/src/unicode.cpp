#include <string>
#include <cstdlib>
#include <charconv>
#include <cstring>
#include <string_view>
#include <vector>
#include "unicode.h"

namespace http
{

/*
 *   消除空格
 */
unsigned int json_string_trim(std::string_view _json_data, unsigned int _offset)
{
    for (; _offset < _json_data.size(); _offset++)
    {
        //去除空格
        if (_json_data[_offset] == 0x20 || _json_data[_offset] == 0x0A || _json_data[_offset] == 0x0D || _json_data[_offset] == '\t')
        {
            continue;
        }
        break;
    }
    return _offset;
}
/*
 *  utf-16转utf8
 */
std::string unicode_to_utf8(std::string &source)
{
    //默认大端在前
    bool isbig       = true;
    unsigned int pos = 0;
    unsigned short big_char;//大端高位
    unsigned short low_char;//低位
    unsigned int code;
    unsigned char c[5] = {0x00};
    if (source.size() > 3)
    {
        c[0] = (unsigned char)source[0];
        c[1] = (unsigned char)source[1];
    }
    std::string obj;

    if (c[0] == 0xFF && c[1] == 0xFE)
    {
        isbig = false;
        pos   = 2;
    }
    else if (c[0] == 0xFE && c[1] == 0xFF)
    {
        isbig = true;
        pos   = 2;
    }
    for (; pos + 1 < source.size(); pos++)
    {
        //读取顺序
        if (isbig)
        {
            big_char = ((unsigned char)source[pos]) << 8 | (unsigned char)source[pos + 1];
        }
        else
        {
            big_char = ((unsigned char)source[pos + 1]) << 8 | (unsigned char)source[pos];
        }
        pos += 1;
        //从U+D800到U+DFFF的码位（代理区）
        //其中0xD800——0xDBFF是前导代理(lead surrogates).0xDC00——0xDFFF是后尾代理(trail surrogates)
        if (big_char < 0xD800 || big_char > 0xDFFF)
        {

            if (big_char < 0x80)
            {
                c[0] = big_char & 0x7F;
                obj.push_back(c[0]);
            }
            else if (big_char < 0x7FF)
            {
                // c[2]='\0';
                c[1] = (big_char & 0x3F) | 0x80;
                c[0] = ((big_char >> 6) & 0x3F) | 0x80;
                obj.push_back(c[0]);
                obj.push_back(c[1]);
            }
            else
            {
                // c[3]='\0';
                c[2] = (big_char & 0x3F) | 0x80;
                c[1] = ((big_char >> 6) & 0x3F) | 0x80;
                c[0] = ((big_char >> 12) & 0x0F) | 0xE0;
                obj.push_back(c[0]);
                obj.push_back(c[1]);
                obj.push_back(c[2]);
            }
        }
        else
        {
            if (pos + 2 >= source.size())
                break;
            // 低位码元绝对落点: lead+2..lead+3 (进分支时 pos 已停在 lead 末字节)
            unsigned int trail_pos = pos + 1;
            if (isbig)
            {
                low_char = ((unsigned char)source[trail_pos]) << 8 | (unsigned char)source[trail_pos + 1];
            }
            else
            {
                low_char = ((unsigned char)source[trail_pos + 1]) << 8 | (unsigned char)source[trail_pos];
            }
            if (low_char >= 0xDC00 && low_char <= 0xDFFF)
            {
                // 合法代理对: 消费 lead+trail 共 4 字节, 循环尾 pos++ 落在下一码元首字节
                pos += 2;
                code = 0x10000 | ((big_char - 0xD800) << 10) | (low_char - 0xDC00);
                c[3] = (code & 0x3F) | 0x80;
                c[2] = ((code >> 6) & 0x3F) | 0x80;
                c[1] = ((code >> 12) & 0x3F) | 0x80;
                c[0] = ((code >> 18) & 0x07) | 0xF0;
                // c[4]='\0';
                obj.push_back(c[0]);
                obj.push_back(c[1]);
                obj.push_back(c[2]);
                obj.push_back(c[3]);
            }
            else
            {
                // 高位后非低位代理: 出 U+FFFD, 只消费 lead 2 字节, 低位码元下轮独立解码
                obj.push_back('\xEF');
                obj.push_back('\xBF');
                obj.push_back('\xBD');
            }
        }
    }
    return obj;
}
/*
 *  utf8转unicode
 */
std::string utf8_to_unicode(std::string &source)
{
    unsigned int pos = 0;
    unsigned short big_char;//大端高位
    unsigned short low_char;//低位
    unsigned int code;
    unsigned char c[5] = {0x00};
    std::string obj;
    if (source.size() > 3)
    {

        c[0] = (unsigned char)source[0];
        c[1] = (unsigned char)source[1];
        c[2] = (unsigned char)source[2];
    }
    if (c[0] == 0xEF && c[1] == 0xBB && c[2] == 0xBF)
    {
        pos = 3;
    }
    for (; pos < source.size(); pos++)
    {
        c[0] = (unsigned char)source[pos];
        if (c[0] < 0x80)
        {
            obj.push_back(0x00);
            obj.push_back(c[0]);
        }
        else if (c[0] < 0xC0)
        {
            //原装ascii
            // obj.push_back(c[0]);
        }
        else if (c[0] >= 0xC0 && c[0] < 0xE0)
        {
            //两个utf8
            if (pos + 1 >= source.size())
                break;
            c[1] = (unsigned char)source[pos + 1];
            pos += 1;
            c[0]     = c[0] & 0x1F;
            c[1]     = c[1] & 0x3F;
            big_char = c[0] << 6 | c[1];
            //取两个字符
            c[1] = big_char & 0xFF;
            c[0] = (big_char & 0xFF00) >> 8;

            obj.push_back(c[0]);
            obj.push_back(c[1]);
        }
        else if (c[0] >= 0xE0 && c[0] < 0xF0)
        {
            //三个utf8
            if (pos + 2 >= source.size())
                break;
            c[1] = (unsigned char)source[pos + 1];
            c[2] = (unsigned char)source[pos + 2];
            pos += 2;

            c[0] = c[0] & 0x0F;
            c[1] = c[1] & 0x3F;
            c[2] = c[2] & 0x3F;

            //取两个字符
            big_char = c[0] << 6 | c[1];
            big_char = big_char << 6 | c[2];

            //取两个字符
            c[1] = big_char & 0xFF;
            c[0] = (big_char & 0xFF00) >> 8;

            obj.push_back(c[0]);
            obj.push_back(c[1]);
        }
        else if (c[0] >= 0xF0 && c[0] < 0xF8)
        {
            //四个utf8
            if (pos + 3 >= source.size())
                break;
            c[1] = (unsigned char)source[pos + 1];
            c[2] = (unsigned char)source[pos + 2];
            c[3] = (unsigned char)source[pos + 3];
            pos += 3;

            c[0] = c[0] & 0x07;
            c[1] = c[1] & 0x3F;
            c[2] = c[2] & 0x3F;
            c[3] = c[3] & 0x3F;

            code = c[0] << 6 | c[1];
            code = code << 6 | c[2];
            code = code << 6 | c[3];

            big_char = ((code - 0x10000) >> 10) | 0xD800;
            low_char = ((code - 0x10000) & 0x3FF) | 0xDC00;
            //其中0xD800——0xDBFF是前导代理(lead surrogates).0xDC00——0xDFFF是后尾代理(trail surrogates)
            // code=(((((code - 0x10000) >>10) | 0xD800) << 16)  | (((code-0x10000) & 0x3FF) | 0xDC00));

            c[1] = big_char & 0xFF;
            c[0] = big_char >> 8 & 0xFF;

            c[3] = low_char & 0xFF;
            c[2] = low_char >> 8 & 0xFF;

            obj.push_back(c[0]);
            obj.push_back(c[1]);
            obj.push_back(c[2]);
            obj.push_back(c[3]);
        }
        else
        {
            // obj.push_back(c[0]);
        }
    }

    return obj;
}
/*
 *  utf8转unicodestring
 */
std::string utf8_to_unicodestring(std::string &source)
{
    unsigned int pos = 0;
    unsigned short big_char;//大端高位
    unsigned short low_char;//低位
    unsigned int code;
    unsigned char c[5]  = {0x00};
    unsigned char str[] = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'};
    std::string obj;
    if (source.size() > 3)
    {

        c[0] = (unsigned char)source[0];
        c[1] = (unsigned char)source[1];
        c[2] = (unsigned char)source[2];
    }
    if (c[0] == 0xEF && c[1] == 0xBB && c[2] == 0xBF)
    {
        pos = 3;
    }
    for (; pos < source.size(); pos++)
    {
        c[0] = (unsigned char)source[pos];
        if (c[0] < 0x80)
        {

            obj.push_back('0');
            obj.push_back('0');
            c[3] = c[0] & 0x0F;
            c[2] = c[0] >> 4 & 0x0F;
            obj.push_back(str[c[2]]);
            obj.push_back(str[c[3]]);
        }
        else if (c[0] < 0xC0)
        {
            //原装ascii
            // obj.push_back(c[0]);
        }
        else if (c[0] >= 0xC0 && c[0] < 0xE0)
        {
            //两个utf8
            if (pos + 1 >= source.size())
                break;
            c[1] = (unsigned char)source[pos + 1];
            pos += 1;
            c[0]     = c[0] & 0x1F;
            c[1]     = c[1] & 0x3F;
            big_char = c[0] << 6 | c[1];
            //取两个字符
            // c[1]=big_char&0xFF;
            // c[0]=(big_char&0xFF00)>>8;

            // 1
            c[0] = big_char >> 12 & 0x0F;
            obj.push_back(str[c[0]]);
            // 2
            c[0] = big_char >> 8 & 0x0F;
            obj.push_back(str[c[0]]);

            // 3
            c[0] = big_char >> 4 & 0x0F;
            obj.push_back(str[c[0]]);

            // 4
            c[0] = big_char & 0x0F;
            obj.push_back(str[c[0]]);
        }
        else if (c[0] >= 0xE0 && c[0] < 0xF0)
        {
            //三个utf8
            if (pos + 2 >= source.size())
                break;
            c[1] = (unsigned char)source[pos + 1];
            c[2] = (unsigned char)source[pos + 2];
            pos += 2;

            c[0] = c[0] & 0x0F;
            c[1] = c[1] & 0x3F;
            c[2] = c[2] & 0x3F;

            //取两个字符
            big_char = c[0] << 6 | c[1];
            big_char = big_char << 6 | c[2];

            //取两个字符
            //   c[1]=big_char&0xFF;
            //   c[0]=(big_char&0xFF00)>>8;

            c[0] = big_char & 0x0F;
            c[1] = big_char >> 4 & 0x0F;
            c[2] = big_char >> 8 & 0x0F;
            c[3] = big_char >> 12 & 0x0F;

            obj.push_back(str[c[3]]);
            obj.push_back(str[c[2]]);
            obj.push_back(str[c[1]]);
            obj.push_back(str[c[0]]);
        }
        else if (c[0] >= 0xF0 && c[0] < 0xF8)
        {
            //四个utf8
            if (pos + 3 >= source.size())
                break;
            c[1] = (unsigned char)source[pos + 1];
            c[2] = (unsigned char)source[pos + 2];
            c[3] = (unsigned char)source[pos + 3];
            pos += 3;

            c[0] = c[0] & 0x07;
            c[1] = c[1] & 0x3F;
            c[2] = c[2] & 0x3F;
            c[3] = c[3] & 0x3F;

            code = c[0] << 6 | c[1];
            code = code << 6 | c[2];
            code = code << 6 | c[3];

            big_char = ((code - 0x10000) >> 10) | 0xD800;
            low_char = ((code - 0x10000) & 0x3FF) | 0xDC00;
            //其中0xD800——0xDBFF是前导代理(lead surrogates).0xDC00——0xDFFF是后尾代理(trail surrogates)
            // code=(((((code - 0x10000) >>10) | 0xD800) << 16)  | (((code-0x10000) & 0x3FF) | 0xDC00));

            c[0] = big_char & 0x0F;
            c[1] = big_char >> 4 & 0x0F;
            c[2] = big_char >> 8 & 0x0F;
            c[3] = big_char >> 12 & 0x0F;

            obj.push_back(str[c[3]]);
            obj.push_back(str[c[2]]);
            obj.push_back(str[c[1]]);
            obj.push_back(str[c[0]]);

            c[0] = low_char & 0x0F;
            c[1] = low_char >> 4 & 0x0F;
            c[2] = low_char >> 8 & 0x0F;
            c[3] = low_char >> 12 & 0x0F;

            obj.push_back(str[c[3]]);
            obj.push_back(str[c[2]]);
            obj.push_back(str[c[1]]);
            obj.push_back(str[c[0]]);
        }
        else
        {
            // obj.push_back(c[0]);
        }
    }

    return obj;
}

/*
 *  utf8转jsonstring
 */
// std::string utf8_to_jsonstring(std::string &source)
// {
//     unsigned int pos = 0;
//     unsigned short big_char;//大端高位
//     unsigned short low_char;//低位
//     unsigned int code;
//     unsigned char c[5];
//     unsigned char str[] = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
//     std::string obj;

//     for (; pos < source.size(); pos++)
//     {
//         c[0] = (unsigned char)source[pos];
//         if (c[0] < 0x80)
//         {

//             switch (c[0])
//             {
//             case 0x22://"
//                 obj.push_back(0x5c);
//                 obj.push_back(0x22);
//                 break;
//             case 0x60://''
//                 obj.push_back(0x60);
//                 break;
//             case 0x27://'\'
//                 obj.push_back(0x27);
//                 break;
//             case 0x2f://\/
//                 obj.push_back(0x2f);
//                 break;
//             case 0x08://\b
//                 break;
//             case 0x0c://\f
//                 break;
//             case 0x0a://\n
//                 obj.push_back(0x5c);
//                 obj.push_back('n');
//                 break;
//             case 0x0d://\r
//                 obj.push_back(0x5c);
//                 obj.push_back('r');
//                 break;
//             case 0x09://\t
//                 obj.push_back(0x5c);
//                 obj.push_back('t');
//                 break;
//             case 0x5c://
//                 obj.push_back(0x5c);
//                 obj.push_back(0x5c);
//                 break;
//             default:
//                 obj.push_back(c[0]);
//             }
//         }
//         else if (c[0] < 0xC0)
//         {
//             //原装ascii
//             // obj.push_back(c[0]);
//         }
//         else if (c[0] >= 0xC0 && c[0] < 0xE0)
//         {
//             //两个utf8
//             c[1] = (unsigned char)source[pos + 1];
//             pos += 1;
//             c[0]     = c[0] & 0x1F;
//             c[1]     = c[1] & 0x3F;
//             big_char = c[0] << 6 | c[1];
//             //取两个字符
//             // c[1]=big_char&0xFF;
//             // c[0]=(big_char&0xFF00)>>8;

//             obj.push_back(0x5c);
//             obj.push_back('u');
//             // 1
//             c[0] = big_char & 0xF000 >> 12;
//             obj.push_back(str[c[0]]);
//             // 2
//             c[0] = big_char & 0xF00 >> 8;
//             obj.push_back(str[c[0]]);

//             // 3
//             c[0] = big_char & 0xF0 >> 4;
//             obj.push_back(str[c[0]]);

//             // 4
//             c[0] = big_char & 0x0F;
//             obj.push_back(str[c[0]]);
//         }
//         else if (c[0] >= 0xE0 && c[0] < 0xF0)
//         {
//             //三个utf8
//             c[1] = (unsigned char)source[pos + 1];
//             c[2] = (unsigned char)source[pos + 2];
//             pos += 2;

//             c[0] = c[0] & 0x0F;
//             c[1] = c[1] & 0x3F;
//             c[2] = c[2] & 0x3F;

//             //取两个字符
//             big_char = c[0] << 6 | c[1];
//             big_char = big_char << 6 | c[2];

//             //取两个字符
//             //   c[1]=big_char&0xFF;
//             //   c[0]=(big_char&0xFF00)>>8;

//             c[0] = big_char & 0x0F;
//             c[1] = big_char >> 4 & 0x0F;
//             c[2] = big_char >> 8 & 0x0F;
//             c[3] = big_char >> 12 & 0x0F;

//             obj.push_back(0x5c);
//             obj.push_back('u');

//             obj.push_back(str[c[3]]);
//             obj.push_back(str[c[2]]);
//             obj.push_back(str[c[1]]);
//             obj.push_back(str[c[0]]);
//         }
//         else if (c[0] >= 0xF0 && c[0] < 0xF8)
//         {
//             //四个utf8
//             c[1] = (unsigned char)source[pos + 1];
//             c[2] = (unsigned char)source[pos + 2];
//             c[3] = (unsigned char)source[pos + 3];
//             pos += 3;

//             c[0] = c[0] & 0x0F;
//             c[1] = c[1] & 0x3F;
//             c[2] = c[2] & 0x3F;
//             c[3] = c[3] & 0x3F;

//             code = c[0] << 6 | c[1];
//             code = code << 6 | c[2];
//             code = code << 6 | c[3];

//             big_char = ((code - 0x10000) >> 10) | 0xD800;
//             low_char = ((code - 0x10000) & 0x3FF) | 0xDC00;
//             //其中0xD800——0xDBFF是前导代理(lead surrogates).0xDC00——0xDFFF是后尾代理(trail surrogates)
//             // code=(((((code - 0x10000) >>10) | 0xD800) << 16)  | (((code-0x10000) & 0x3FF) | 0xDC00));

//             c[0] = big_char & 0x0F;
//             c[1] = big_char >> 4 & 0x0F;
//             c[2] = big_char >> 8 & 0x0F;
//             c[3] = big_char >> 12 & 0x0F;

//             obj.push_back(0x5c);
//             obj.push_back('u');

//             obj.push_back(str[c[3]]);
//             obj.push_back(str[c[2]]);
//             obj.push_back(str[c[1]]);
//             obj.push_back(str[c[0]]);

//             c[0] = low_char & 0x0F;
//             c[1] = low_char >> 4 & 0x0F;
//             c[2] = low_char >> 8 & 0x0F;
//             c[3] = low_char >> 12 & 0x0F;

//             obj.push_back(0x5c);
//             obj.push_back('u');

//             obj.push_back(str[c[3]]);
//             obj.push_back(str[c[2]]);
//             obj.push_back(str[c[1]]);
//             obj.push_back(str[c[0]]);
//         }
//         else
//         {
//             // obj.push_back(c[0]);
//         }
//     }

//     return obj;
// }
std::string utf8_to_jsonstring(const std::string &source)
{
    unsigned int pos = 0;
    unsigned short big_char;//大端高位
    unsigned short low_char;//低位
    unsigned int code;
    unsigned char c[5];
    unsigned char str[] = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
    std::string obj;

    for (; pos < source.size(); pos++)
    {
        c[0] = (unsigned char)source[pos];
        if (c[0] < 0x80)
        {

            switch (c[0])
            {
            case 0x22://"
                obj.push_back(0x5c);
                obj.push_back(0x22);
                break;
            case 0x60://''
                obj.push_back(0x60);
                break;
            case 0x27://'\'
                obj.push_back(0x27);
                break;
            case 0x2f://\/
                obj.push_back(0x2f);
                break;
            case 0x08://\b
                obj.push_back(0x5c);
                obj.push_back('b');
                break;
            case 0x0c://\f
                obj.push_back(0x5c);
                obj.push_back('f');
                break;
            case 0x0a://\n
                obj.push_back(0x5c);
                obj.push_back('n');
                break;
            case 0x0d://\r
                obj.push_back(0x5c);
                obj.push_back('r');
                break;
            case 0x09://\t
                obj.push_back(0x5c);
                obj.push_back('t');
                break;
            case 0x5c://
                obj.push_back(0x5c);
                obj.push_back(0x5c);
                break;
            default:
            {
                if (c[0] < 0x20)
                {
                    static const char _hex[17] = "0123456789abcdef";
                    obj.push_back(0x5c);
                    obj.push_back('u');
                    obj.push_back('0');
                    obj.push_back('0');
                    obj.push_back(_hex[(c[0] >> 4) & 0x0F]);
                    obj.push_back(_hex[c[0] & 0x0F]);
                }
                else
                {
                    obj.push_back(c[0]);
                }
                break;
            }
            }
        }
        else if (c[0] < 0xC0)
        {
            //原装ascii
            // obj.push_back(c[0]);
        }
        else if (c[0] >= 0xC0 && c[0] < 0xE0)
        {
            //两个utf8
            if ((pos + 1) >= source.size())
            {
                return obj;
            }
            c[1] = (unsigned char)source[pos + 1];
            pos += 1;
            c[0]     = c[0] & 0x1F;
            c[1]     = c[1] & 0x3F;
            big_char = c[0] << 6 | c[1];
            //取两个字符
            // c[1]=big_char&0xFF;
            // c[0]=(big_char&0xFF00)>>8;

            obj.push_back(0x5c);
            obj.push_back('u');
            // 1
            c[0] = big_char >> 12 & 0x0F;
            obj.push_back(str[c[0]]);
            // 2
            c[0] = big_char >> 8 & 0x0F;
            obj.push_back(str[c[0]]);

            // 3
            c[0] = big_char >> 4 & 0x0F;
            obj.push_back(str[c[0]]);

            // 4
            c[0] = big_char & 0x0F;
            obj.push_back(str[c[0]]);
        }
        else if (c[0] >= 0xE0 && c[0] < 0xF0)
        {
            //三个utf8
            if ((pos + 2) >= source.size())
            {
                return obj;
            }
            c[1] = (unsigned char)source[pos + 1];
            c[2] = (unsigned char)source[pos + 2];
            pos += 2;

            c[0] = c[0] & 0x0F;
            c[1] = c[1] & 0x3F;
            c[2] = c[2] & 0x3F;

            //取两个字符
            big_char = c[0] << 6 | c[1];
            big_char = big_char << 6 | c[2];

            //取两个字符
            //   c[1]=big_char&0xFF;
            //   c[0]=(big_char&0xFF00)>>8;

            c[0] = big_char & 0x0F;
            c[1] = big_char >> 4 & 0x0F;
            c[2] = big_char >> 8 & 0x0F;
            c[3] = big_char >> 12 & 0x0F;

            obj.push_back(0x5c);
            obj.push_back('u');

            obj.push_back(str[c[3]]);
            obj.push_back(str[c[2]]);
            obj.push_back(str[c[1]]);
            obj.push_back(str[c[0]]);
        }
        else if (c[0] >= 0xF0 && c[0] < 0xF8)
        {
            //四个utf8
            if ((pos + 3) >= source.size())
            {
                return obj;
            }
            c[1] = (unsigned char)source[pos + 1];
            c[2] = (unsigned char)source[pos + 2];
            c[3] = (unsigned char)source[pos + 3];
            pos += 3;

            c[0] = c[0] & 0x07;
            c[1] = c[1] & 0x3F;
            c[2] = c[2] & 0x3F;
            c[3] = c[3] & 0x3F;

            code = c[0] << 6 | c[1];
            code = code << 6 | c[2];
            code = code << 6 | c[3];

            big_char = ((code - 0x10000) >> 10) | 0xD800;
            low_char = ((code - 0x10000) & 0x3FF) | 0xDC00;
            //其中0xD800——0xDBFF是前导代理(lead surrogates).0xDC00——0xDFFF是后尾代理(trail surrogates)
            // code=(((((code - 0x10000) >>10) | 0xD800) << 16)  | (((code-0x10000) & 0x3FF) | 0xDC00));

            c[0] = big_char & 0x0F;
            c[1] = big_char >> 4 & 0x0F;
            c[2] = big_char >> 8 & 0x0F;
            c[3] = big_char >> 12 & 0x0F;

            obj.push_back(0x5c);
            obj.push_back('u');

            obj.push_back(str[c[3]]);
            obj.push_back(str[c[2]]);
            obj.push_back(str[c[1]]);
            obj.push_back(str[c[0]]);

            c[0] = low_char & 0x0F;
            c[1] = low_char >> 4 & 0x0F;
            c[2] = low_char >> 8 & 0x0F;
            c[3] = low_char >> 12 & 0x0F;

            obj.push_back(0x5c);
            obj.push_back('u');

            obj.push_back(str[c[3]]);
            obj.push_back(str[c[2]]);
            obj.push_back(str[c[1]]);
            obj.push_back(str[c[0]]);
        }
        else
        {
            // obj.push_back(c[0]);
        }
    }

    return obj;
}
/*
 *  jsonstring 转 utf8
 */
std::string jsonstring_to_utf8(const char *jsonstr, unsigned int str_length, unsigned int &offset_length)
{
    std::string str;
    unsigned int j = 0;

    if (str_length == 0 || jsonstr == nullptr)
        return str;

    str.reserve(str_length);
    if (jsonstr[j] == 0x22)
        j++;

    unsigned int seg_start = j;

    auto hex4 = [&](unsigned int p, unsigned int &cp) -> bool {
        if (p + 4 > str_length) return false;
        cp = 0;
        for (unsigned int k = 0; k < 4; ++k)
        {
            unsigned char h = (unsigned char)jsonstr[p + k];
            unsigned int v = 0;
            if (h >= '0' && h <= '9') { v = h - '0'; }
            else if (h >= 'a' && h <= 'f') { v = h - 'a' + 10; }
            else if (h >= 'A' && h <= 'F') { v = h - 'A' + 10; }
            else { return false; }
            cp = (cp << 4) | v;
        }
        return true;
    };
    auto append_utf8 = [&](unsigned int cp) {
        if (cp < 0x80)
            str.push_back((char)(unsigned char)cp);
        else if (cp < 0x800)
        {
            str.push_back((char)(unsigned char)(0xC0 | ((cp >> 6) & 0x1F)));
            str.push_back((char)(unsigned char)(0x80 | (cp & 0x3F)));
        }
        else if (cp < 0x10000)
        {
            str.push_back((char)(unsigned char)(0xE0 | ((cp >> 12) & 0x0F)));
            str.push_back((char)(unsigned char)(0x80 | ((cp >> 6) & 0x3F)));
            str.push_back((char)(unsigned char)(0x80 | (cp & 0x3F)));
        }
        else
        {
            str.push_back((char)(unsigned char)(0xF0 | ((cp >> 18) & 0x07)));
            str.push_back((char)(unsigned char)(0x80 | ((cp >> 12) & 0x3F)));
            str.push_back((char)(unsigned char)(0x80 | ((cp >> 6) & 0x3F)));
            str.push_back((char)(unsigned char)(0x80 | (cp & 0x3F)));
        }
    };

    for (; j < str_length; j++)
    {
        if (jsonstr[j] == 0x5c)  // '\\' escape
        {
            if ((j + 1) >= str_length)
            {
                if (j > seg_start)
                    str.append(jsonstr + seg_start, j - seg_start);
                offset_length += j;
                return str;
            }
            // flush 前面的普通 ASCII 段
            if (j > seg_start)
                str.append(jsonstr + seg_start, j - seg_start);

            switch (jsonstr[j + 1])
            {
            case 0x22:  str += 0x22; j += 1; seg_start = j + 1; continue;
            case 0x5c:  str += 0x5c; j += 1; seg_start = j + 1; continue;
            case 0x2f:  str += 0x2f; j += 1; seg_start = j + 1; continue;
            case 0x62:  str += 0x08; j += 1; seg_start = j + 1; continue;
            case 0x66:  str += 0x0c; j += 1; seg_start = j + 1; continue;
            case 0x6e:  str += 0x0a; j += 1; seg_start = j + 1; continue;
            case 0x72:  str += 0x0d; j += 1; seg_start = j + 1; continue;
            case 0x74:  str += 0x09; j += 1; seg_start = j + 1; continue;
            case 'u':
            {
                unsigned int cp = 0;
                if (!hex4(j + 2, cp))
                {
                    offset_length += j;
                    return str;
                }
                if (cp >= 0xD800 && cp <= 0xDBFF)
                {
                    // 高位代理必须整段消费: 紧跟 \uXXXX 时无论低位合法与否都吃掉这 12 字符,
                    // 否则第二个转义被独立解码, \uD83D\uFFFF 这类会拼出非法 UTF-8(ef bf bf)
                    if (j + 6 < str_length && jsonstr[j + 6] == 0x5C && jsonstr[j + 7] == 'u')
                    {
                        unsigned int low = 0;
                        if (j + 12 > str_length || !hex4(j + 8, low))
                        {
                            // 低位不完整/非 hex: 只消费高位, 交由既有截断/非法分支处理
                            append_utf8(0xFFFD);
                            j += 5;
                        }
                        else if (low >= 0xDC00 && low <= 0xDFFF)
                        {
                            append_utf8(0x10000U + ((cp - 0xD800U) << 10) + (low - 0xDC00U));
                            j += 11;
                        }
                        else
                        {
                            // 合法 hex 但非低位代理: 两个转义各出一个 U+FFFD
                            append_utf8(0xFFFD);
                            append_utf8(0xFFFD);
                            j += 11;
                        }
                    }
                    else
                    {
                        append_utf8(0xFFFD);
                        j += 5;
                    }
                }
                else if (cp >= 0xDC00 && cp <= 0xDFFF)
                {
                    append_utf8(0xFFFD);
                    j += 5;
                }
                else
                {
                    append_utf8(cp);
                    j += 5;
                }
                seg_start = j + 1;
                continue;
            }
            default:
                str += jsonstr[j + 1];
                j += 1;
                seg_start = j + 1;
                continue;
            }
        }
        if (jsonstr[j] == 0x22)  // '"' 闭合
        {
            if (j > seg_start)
                str.append(jsonstr + seg_start, j - seg_start);
            offset_length += j;
            return str;
        }
        // 普通字符让 j++ 走, 不 flush
    }

    // 没遇到闭合引号的尾部
    if (str_length > seg_start)
        str.append(jsonstr + seg_start, str_length - seg_start);
    offset_length += j;
    return str;
}

/*
 *  jsonstring 转 utf8
 */
std::string json_str_to_utf8(std::string_view jsonstr)
{
    std::string str;
    unsigned int j = 0, str_length = jsonstr.size();

    str.reserve(str_length);
    j = json_string_trim(jsonstr, j);
    if (j < str_length && jsonstr[j] == 0x22)
        j++;

    unsigned int seg_start = j;

    auto hex4 = [&](unsigned int p, unsigned int &cp) -> bool {
        if (p + 4 > str_length) return false;
        cp = 0;
        for (unsigned int k = 0; k < 4; ++k)
        {
            unsigned char h = (unsigned char)jsonstr[p + k];
            unsigned int v = 0;
            if (h >= '0' && h <= '9') { v = h - '0'; }
            else if (h >= 'a' && h <= 'f') { v = h - 'a' + 10; }
            else if (h >= 'A' && h <= 'F') { v = h - 'A' + 10; }
            else { return false; }
            cp = (cp << 4) | v;
        }
        return true;
    };
    auto append_utf8 = [&](unsigned int cp) {
        if (cp < 0x80)
            str.push_back((char)(unsigned char)cp);
        else if (cp < 0x800)
        {
            str.push_back((char)(unsigned char)(0xC0 | ((cp >> 6) & 0x1F)));
            str.push_back((char)(unsigned char)(0x80 | (cp & 0x3F)));
        }
        else if (cp < 0x10000)
        {
            str.push_back((char)(unsigned char)(0xE0 | ((cp >> 12) & 0x0F)));
            str.push_back((char)(unsigned char)(0x80 | ((cp >> 6) & 0x3F)));
            str.push_back((char)(unsigned char)(0x80 | (cp & 0x3F)));
        }
        else
        {
            str.push_back((char)(unsigned char)(0xF0 | ((cp >> 18) & 0x07)));
            str.push_back((char)(unsigned char)(0x80 | ((cp >> 12) & 0x3F)));
            str.push_back((char)(unsigned char)(0x80 | ((cp >> 6) & 0x3F)));
            str.push_back((char)(unsigned char)(0x80 | (cp & 0x3F)));
        }
    };

    for (; j < str_length; j++)
    {
        if (jsonstr[j] == 0x5c)
        {
            if ((j + 1) >= str_length)
            {
                if (j > seg_start)
                    str.append(jsonstr.data() + seg_start, j - seg_start);
                return str;
            }
            if (j > seg_start)
                str.append(jsonstr.data() + seg_start, j - seg_start);

            switch (jsonstr[j + 1])
            {
            case 0x22:  str += 0x22; j += 1; seg_start = j + 1; continue;
            case 0x5c:  str += 0x5c; j += 1; seg_start = j + 1; continue;
            case 0x2f:  str += 0x2f; j += 1; seg_start = j + 1; continue;
            case 0x62:  str += 0x08; j += 1; seg_start = j + 1; continue;
            case 0x66:  str += 0x0c; j += 1; seg_start = j + 1; continue;
            case 0x6e:  str += 0x0a; j += 1; seg_start = j + 1; continue;
            case 0x72:  str += 0x0d; j += 1; seg_start = j + 1; continue;
            case 0x74:  str += 0x09; j += 1; seg_start = j + 1; continue;
            case 'u':
            {
                unsigned int cp = 0;
                // switch 前已 flush 过 [seg_start, j)，此处只回退，不能再补一段
                if (!hex4(j + 2, cp))
                    return str;
                if (cp >= 0xD800 && cp <= 0xDBFF)
                {
                    // 高位代理必须整段消费: 紧跟 \uXXXX 时无论低位合法与否都吃掉这 12 字符,
                    // 否则第二个转义被独立解码, \uD83D\uFFFF 这类会拼出非法 UTF-8(ef bf bf)
                    if (j + 6 < str_length && jsonstr[j + 6] == 0x5C && jsonstr[j + 7] == 'u')
                    {
                        unsigned int low = 0;
                        if (j + 12 > str_length || !hex4(j + 8, low))
                        {
                            // 低位不完整/非 hex: 只消费高位, 交由既有截断/非法分支处理
                            append_utf8(0xFFFD);
                            j += 5;
                        }
                        else if (low >= 0xDC00 && low <= 0xDFFF)
                        {
                            append_utf8(0x10000U + ((cp - 0xD800U) << 10) + (low - 0xDC00U));
                            j += 11;
                        }
                        else
                        {
                            // 合法 hex 但非低位代理: 两个转义各出一个 U+FFFD
                            append_utf8(0xFFFD);
                            append_utf8(0xFFFD);
                            j += 11;
                        }
                    }
                    else
                    {
                        append_utf8(0xFFFD);
                        j += 5;
                    }
                }
                else if (cp >= 0xDC00 && cp <= 0xDFFF)
                {
                    append_utf8(0xFFFD);
                    j += 5;
                }
                else
                {
                    append_utf8(cp);
                    j += 5;
                }
                seg_start = j + 1;
                continue;
            }
            default:
                str += jsonstr[j + 1];
                j += 1;
                seg_start = j + 1;
                continue;
            }
        }
        if (jsonstr[j] == 0x22)
        {
            if (j > seg_start)
                str.append(jsonstr.data() + seg_start, j - seg_start);
            return str;
        }
    }

    if (str_length > seg_start)
        str.append(jsonstr.data() + seg_start, str_length - seg_start);
    return str;
}

/*
 *  扁平 json 字符串数组 ["a","b"] 直接解码进 out（追加语义，调用方负责 clear）
 *  字符串元素经 jsonstring_to_utf8 转码；非字符串标量跳过；
 *  嵌套数组/对象按深度整体跳过（内部引号感知），不递归解析
 */
void json_string_array(std::string_view json, std::vector<std::string> &out)
{
    unsigned int off = 0;
    const unsigned int n = static_cast<unsigned int>(json.size());

    off = json_string_trim(json, off);
    if (off >= n || json[off] != 0x5B)//'['
    {
        return;
    }
    off++;

    for (; off < n; off++)
    {
        off = json_string_trim(json, off);
        if (off >= n)
        {
            break;
        }
        const char c = json[off];
        if (c == 0x5D)//']'
        {
            break;
        }
        else if (c == 0x22)//'"'
        {
            out.push_back(jsonstring_to_utf8(json.data() + off, n - off, off));
            // 解码落在闭引号上，补进一步
            if (off < n && json[off] == 0x22)
            {
                off++;
            }
            if (off < n && json[off] == 0x5D)
            {
                break;
            }
        }
        else if (c == 0x5B || c == 0x7B)//'[' '{' 嵌套结构按深度跳过
        {
            unsigned int depth = 1;
            off++;
            for (; off < n && depth > 0; off++)
            {
                if (json[off] == 0x5B || json[off] == 0x7B)
                {
                    depth++;
                }
                else if (json[off] == 0x5D || json[off] == 0x7D)
                {
                    depth--;
                }
                else if (json[off] == 0x22)
                {
                    // 字符串整体跳过，内部括号不计深度
                    off++;
                    for (; off < n; off++)
                    {
                        if (json[off] == 0x5c)
                        {
                            off++;
                        }
                        else if (json[off] == 0x22)
                        {
                            break;
                        }
                    }
                }
            }
            off--; // 外层 for 的 ++ 抵掉闭合括号这一格
        }
        else if (c == 0x2C)//','
        {
            continue;
        }
        else // 数字/bool/null 等标量，跳到元素边界
        {
            while (off < n && json[off] != 0x2C && json[off] != 0x5D)
            {
                off++;
            }
            if (off < n && json[off] == 0x5D)
            {
                break;
            }
        }
    }
}
/*
 *  扁平 json bool 数组 [true,false] 解码进 out，见 unicode.h 注释
 */
void json_bool_array(std::string_view json, std::vector<bool> &out)
{
    unsigned int off = 0;
    const unsigned int n = static_cast<unsigned int>(json.size());

    off = json_string_trim(json, off);
    if (off >= n || json[off] != 0x5B)//'['
    {
        return;
    }
    off++;

    for (; off < n; off++)
    {
        off = json_string_trim(json, off);
        if (off >= n)
        {
            break;
        }
        const char c = json[off];
        if (c == 0x5D)//']'
        {
            break;
        }
        else if (c == 0x22 || c == 0x5B || c == 0x7B)//'"' '[' '{' 跳过，不猜值
        {
            if (c == 0x22)
            {
                off++;
                for (; off < n; off++)
                {
                    if (json[off] == 0x5c)
                    {
                        off++;
                    }
                    else if (json[off] == 0x22)
                    {
                        break;
                    }
                }
            }
            else
            {
                unsigned int depth = 1;
                off++;
                for (; off < n && depth > 0; off++)
                {
                    if (json[off] == 0x5B || json[off] == 0x7B)
                    {
                        depth++;
                    }
                    else if (json[off] == 0x5D || json[off] == 0x7D)
                    {
                        depth--;
                    }
                    else if (json[off] == 0x22)
                    {
                        off++;
                        for (; off < n; off++)
                        {
                            if (json[off] == 0x5c)
                            {
                                off++;
                            }
                            else if (json[off] == 0x22)
                            {
                                break;
                            }
                        }
                    }
                }
                off--; // 外层 for 的 ++ 抵掉闭合括号这一格
            }
        }
        else if (c == 0x2C)//','
        {
            continue;
        }
        else // 标量词元，只认 true / false
        {
            const unsigned int start = off;
            while (off < n && json[off] != 0x2C && json[off] != 0x5D &&
                   json[off] != 0x20 && json[off] != 0x0A && json[off] != 0x0D && json[off] != 0x09)
            {
                off++;
            }
            const unsigned int len = off - start;
            const char *p = json.data() + start;
            if (len == 4 && std::memcmp(p, "true", 4) == 0)
            {
                out.push_back(true);
            }
            else if (len == 5 && std::memcmp(p, "false", 5) == 0)
            {
                out.push_back(false);
            }
            if (off < n && json[off] == 0x5D)
            {
                break;
            }
        }
    }
}
/*
 *  unicode转unicodestring
 */
std::string unicode_to_unicodestring(std::string &source)
{
    unsigned int pos          = 0;
    unsigned char c[3]        = {0x00};
    const unsigned char str[] = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'};
    std::string obj;
    for (; pos < source.size(); pos++)
    {
        c[0] = (unsigned char)source[pos];
        c[2] = c[0] & 0x0F;
        c[1] = c[0] >> 4 & 0x0F;

        obj.push_back(str[c[1]]);
        obj.push_back(str[c[2]]);
    }
    return obj;
}
/*
 *  unicode转unicodestring
 */
std::string utf8_to_string(std::string &source)
{
    unsigned int pos          = 0;
    unsigned char c[3]        = {0x00};
    const unsigned char str[] = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
    std::string obj;
    for (; pos < source.size(); pos++)
    {
        c[0] = (unsigned char)source[pos];
        c[2] = c[0] & 0x0F;
        c[1] = c[0] >> 4 & 0x0F;

        obj.push_back(str[c[1]]);
        obj.push_back(str[c[2]]);
    }
    return obj;
}
/*
 *  long转hexstring
 */
std::string to_hexstring(unsigned long long soucr)
{
    int pos                          = 0;
    unsigned char c[18]              = {0x00};
    static const unsigned char str[] = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
    std::string obj;
    bool isbegin = false;

    for (; pos < 16; pos++)
    {
        c[pos] = str[soucr & 0x0F];
        soucr  = soucr >> 4;
    }
    pos--;
    for (; pos >= 0; pos--)
    {
        if (c[pos] != '0')
        {
            isbegin = true;
        }
        if (isbegin)
        {
            obj.push_back(c[pos]);
        }
    }
    return obj;
}
/*
 * unicode 数字字符转utf8
 */

std::string stringunicode_to_utf8(std::string &source)
{
    unsigned int pos   = 0;
    unsigned char c[2] = {0x00};
    unsigned char zi   = 0;
    std::string obj;
    for (; pos < source.size(); pos++)
    {
        if (pos >= source.size())
            break;
        zi = (unsigned char)source[pos];
        pos += 1;
        if (zi > 0x60)
        {
            c[1] = zi - 'a' + 10;
        }
        else if (zi > 0x40)
        {
            c[1] = zi - 'A' + 10;
        }
        else
        {
            c[1] = zi - '0';
        }
        if (pos >= source.size())
            break;
        zi = (unsigned char)source[pos];

        if (zi > 0x60)
        {
            c[0] = zi - 'a' + 10;
        }
        else if (zi > 0x40)
        {
            c[0] = zi - 'A' + 10;
        }
        else
        {
            c[0] = zi - '0';
        }

        zi = c[1] << 4 | c[0];
        obj.push_back(zi);
    }
    return unicode_to_utf8(obj);
}

std::string utf8_to_json_string(const std::string &source)
{
    // 一遍扫描 + seg_start: 和 request.cpp::append_json_raw 完全同构
    // 非 ASCII(>=0x80) 统一转 \uXXXX surrogate pair; ASCII 按规范转义或原样输出
    static constexpr char _hex[17] = "0123456789abcdef";
    std::string obj;
    obj.reserve(source.size() + 2);
    obj.push_back('"');

    unsigned int pos = 0;
    unsigned int seg_start = 0;  // 当前连续可原样输出的 ASCII 段起点
    unsigned short big_char;
    unsigned short low_char;
    unsigned int code;

    for (; pos < source.size(); pos++)
    {
        unsigned char c = static_cast<unsigned char>(source[pos]);

        if (c < 0x80)
        {
            // ── ASCII 路径 ──
            switch (c)
            {
            case 0x22:  // "
            case 0x5c:  // 反斜杠
            case 0x2f:  // /  注意: JSON 允许转义 /, 保持和 utf8_to_jsonstring 一致
            case 0x08:  // \b
            case 0x0c:  // \f
            case 0x0a:  // \n
            case 0x0d:  // \r
            case 0x09:  // \t
            {
                // 先 flush 前面的可原样段
                if (pos > seg_start)
                    obj.append(source, seg_start, pos - seg_start);
                // 写转义
                const char *esc = nullptr;
                switch (c)
                {
                case 0x22: esc = "\\\""; break;
                case 0x5c: esc = "\\\\"; break;
                case 0x2f: esc = "\\/";  break;
                case 0x08: esc = "\\b";  break;
                case 0x0c: esc = "\\f";  break;
                case 0x0a: esc = "\\n";  break;
                case 0x0d: esc = "\\r";  break;
                case 0x09: esc = "\\t";  break;
                }
                if (esc) obj += esc;
                seg_start = pos + 1;
                continue;
            }
            default:
            {
                if (c < 0x20)
                {
                    // 控制字符 → \u00XX
                    if (pos > seg_start)
                        obj.append(source, seg_start, pos - seg_start);
                    obj += "\\u00";
                    obj.push_back(_hex[(c >> 4) & 0x0F]);
                    obj.push_back(_hex[c & 0x0F]);
                    seg_start = pos + 1;
                    continue;
                }
                // 普通可打印 ASCII 让 seg_start 留着, 继续走
            }
            }
        }
        else
        {
            // ── 非 ASCII (>=0x80) → 转 \uXXXX surrogate pair ──
            if (pos > seg_start)
                obj.append(source, seg_start, pos - seg_start);

            unsigned char c2 = 0, c3 = 0, c4 = 0;

            if (c < 0xC0)
            {
                // continuation byte 在首位 → 丢弃
                seg_start = pos + 1;
                continue;
            }
            else if (c < 0xE0)
            {
                if (pos + 1 >= source.size()) { obj.push_back('"'); return obj; }
                c2 = static_cast<unsigned char>(source[pos + 1]);
                big_char = ((c & 0x1F) << 6) | (c2 & 0x3F);
                pos += 1;
            }
            else if (c < 0xF0)
            {
                if (pos + 2 >= source.size()) { obj.push_back('"'); return obj; }
                c2 = static_cast<unsigned char>(source[pos + 1]);
                c3 = static_cast<unsigned char>(source[pos + 2]);
                big_char = ((c & 0x0F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F);
                pos += 2;
            }
            else
            {
                if (pos + 3 >= source.size()) { obj.push_back('"'); return obj; }
                c2 = static_cast<unsigned char>(source[pos + 1]);
                c3 = static_cast<unsigned char>(source[pos + 2]);
                c4 = static_cast<unsigned char>(source[pos + 3]);
                code = ((c & 0x07) << 18) | ((c2 & 0x3F) << 12) | ((c3 & 0x3F) << 6) | (c4 & 0x3F);
                big_char = ((code - 0x10000) >> 10) | 0xD800;
                low_char = ((code - 0x10000) & 0x3FF) | 0xDC00;
                pos += 3;

                // 高代理: \uXXXX
                obj += "\\u";
                obj.push_back(_hex[(big_char >> 12) & 0x0F]);
                obj.push_back(_hex[(big_char >> 8) & 0x0F]);
                obj.push_back(_hex[(big_char >> 4) & 0x0F]);
                obj.push_back(_hex[big_char & 0x0F]);
                // 低代理: \uXXXX
                obj += "\\u";
                obj.push_back(_hex[(low_char >> 12) & 0x0F]);
                obj.push_back(_hex[(low_char >> 8) & 0x0F]);
                obj.push_back(_hex[(low_char >> 4) & 0x0F]);
                obj.push_back(_hex[low_char & 0x0F]);
                seg_start = pos + 1;
                continue;
            }

            // 2/3 字节 UTF-8 → 单个 \uXXXX
            obj += "\\u";
            obj.push_back(_hex[(big_char >> 12) & 0x0F]);
            obj.push_back(_hex[(big_char >> 8) & 0x0F]);
            obj.push_back(_hex[(big_char >> 4) & 0x0F]);
            obj.push_back(_hex[big_char & 0x0F]);
            seg_start = pos + 1;
            continue;
        }
    }

    // flush 最后一段可原样 ASCII
    if (source.size() > seg_start)
        obj.append(source, seg_start, source.size() - seg_start);
    obj.push_back('"');
    return obj;
}

bool str_colname_casecmp(std::string_view str1, std::string_view str2)
{
    if (str1.size() != str2.size())
    {
        return false;
    }
    for (unsigned int i = 0; i < str1.size(); i++)
    {
        if (str1[i] != str2[i])
        {
            if (str1[i] < 91 && str1[i] > 64)
            {
                if ((str1[i] + 32) == str2[i])
                {
                    continue;
                }
            }
            else if (str2[i] < 91 && str2[i] > 64)
            {
                if (str1[i] == (str2[i] + 32))
                {
                    continue;
                }
            }
            return false;
        }
    }
    return true;
}

}// namespace http
