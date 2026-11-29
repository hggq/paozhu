
#include <string>
#include "http2_huffman.h"

/*
 * this table form nghttp2 and Nginx
 */
namespace http
{
    int http_huffman_decode(unsigned char *state, unsigned char *src, size_t len, std::string &outstr, unsigned int last)
    {
        unsigned char *end, ch, ending;

        ch = 0;
        ending = 1;
        const unsigned char initial_state = *state;
        size_t consumed_bits = 0;

        end = src + len;

        // Each Huffman symbol is at least 5 bits, so the decoded output is at
        // most len*8/5 bytes. Reserve up front to avoid repeated reallocations
        // during the per-nibble push_back below.
        if (len > 0)
        {
            outstr.reserve(outstr.size() + len * 2);
        }

        while (src != end)
        {
            ch = *src++;

            if (http_huffman_decode_bits(state, &ending, ch >> 4, outstr, &consumed_bits) != HUFFMAN_OK)
            {
                return HUFFMAN_ERROR;
            }

            if (http_huffman_decode_bits(state, &ending, ch & 0xf, outstr, &consumed_bits) != HUFFMAN_OK)
            {
                return HUFFMAN_ERROR;
            }
        }

        if (last)
        {
            if (!ending)
            {
                return HUFFMAN_ERROR;
            }
            // RFC 7541 §5.2：EOS 前缀最多 7 位。完整字符串从初始状态开始解码时，
            // 用输入总位数减去已输出符号的码长即可得到尾部填充位数。
            if (initial_state == 0)
            {
                if (len > (static_cast<size_t>(-1) - consumed_bits) / 8)
                {
                    return HUFFMAN_ERROR;
                }
                const size_t input_bits = len * 8;
                if (consumed_bits > input_bits || input_bits - consumed_bits > 7)
                {
                    return HUFFMAN_ERROR;
                }
            }
            *state = 0;
        }

        return HUFFMAN_OK;
    }

    int http_huffman_decode_bits(unsigned char *state, unsigned char *ending, unsigned int bits, std::string &outstr, size_t *consumed_bits)
    {
        http_huffman_decode_code_t code;

        code = http_huffman_decode_tables[*state][bits];

        if (code.next == *state)
        {
            return HUFFMAN_ERROR;
        }

        if (code.emit)
        {
            outstr.push_back(code.sym);
            if (consumed_bits != nullptr)
            {
                *consumed_bits += huffman_encode_table[code.sym].nbits;
            }
        }

        *ending = code.ending;
        *state = code.next;

        return HUFFMAN_OK;
    }

    int http_huffman_encode(unsigned char *src, unsigned int len, std::string &outstr)
    {

        huffman_static_encode_t temp;
        unsigned int subchar_int, new_char;
        unsigned char temp_char = 0x00, pre_char_length = 0, cur_char_length = 0;

        //上一个 预留多少位 每满8位 送一个字符到outstr
        for (unsigned int i = 0; i < len; i++)
        {

            temp = huffman_encode_table[src[i]];
            ;
            subchar_int = temp.code; //转为int
            cur_char_length = temp.nbits;
            if (pre_char_length > 0)
            {
                // pre_char_length 不是码长，是上一条码发完后未对齐到字节边界的剩余位数
                // （码长 <8 时等于码长，≥8 时等于码长 mod 8，取值 1-7）。
                // 表里最短码 5 位，也存在 10 位码（! " ( ) ?），发满 1 字节剩 2 位，
                // 接一条 5 位码就是 2+5<8 —— 这条分支会命中，不是 dead code。
                if ((pre_char_length + cur_char_length) < 8)
                {
                    // 剩余位数 + 当前码长凑不满一个字节，当前码一个字节都发不出去，
                    // 只能继续攒进 new_char。码字左对齐在 32 位高位，接到已攒的
                    // pre_char_length 位之后要【右移】pre 位；改成左移会让每个走
                    // 这条分支的头名/头值都编码出错。
                    new_char = subchar_int >> pre_char_length | new_char;
                    pre_char_length = pre_char_length + cur_char_length;
                    continue;
                }

                unsigned char subchar_length = 8 - pre_char_length;
                temp_char = (unsigned char)((new_char >> 24) & 0xFF);
                unsigned char a = 0x00;
                for (int j = 0; j < subchar_length; j++)
                {

                    if ((subchar_int & 0x80000000) == 0x80000000)
                    {
                        a = (a << 1) | 0x01;
                    }
                    else
                    {
                        a = a << 1;
                    }
                    subchar_int = subchar_int << 1;
                }
                temp_char = temp_char | a;
                outstr.push_back(temp_char);
                // 能走到这里说明 pre + cur >= 8（凑不满的情况已在上面 continue），
                // 所以这次减法不会下溢。上面那个 <8 的分支不能删：删掉后 cur 在
                // cur < 8-pre 时下溢成接近 255 的 unsigned char，紧接着按 8 递减
                // 的发送循环会多跑 30 多轮，输出成倍变长且字节全错。
                cur_char_length -= subchar_length;
            }

            if (cur_char_length >= 8)
            {
                for (; cur_char_length >= 8; cur_char_length -= 8)
                {
                    temp_char = (unsigned char)((subchar_int >> 24) & 0xFF);
                    outstr.push_back(temp_char);
                    subchar_int = subchar_int << 8;
                }
            }
            if (cur_char_length > 0)
            {
                new_char = subchar_int;
                pre_char_length = cur_char_length;
            }
            else
            {
                new_char = 0x00;
                pre_char_length = 0x00;
            }
        }

        if (pre_char_length > 0)
        {
            unsigned char codes = 0xFF;
            temp_char = (unsigned char)((new_char >> 24) & 0xFF);
            temp_char |= (unsigned char)(codes >> pre_char_length);
            outstr.push_back(temp_char);
        }
        return 0;
    }
}