/**
 *  @copyright copyright 2026, huang ziquan  All rights reserved.
 *  @author huang ziquan
 *  @author 黄自权
 *  @file rpc_response.cpp
 */
#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include "common/cost_define.h"
#include "datetime.h"
#include "http_rpcclient.h"
#include "server_localvar.h"
#include "func.h"
#include "pz_fileio.h"

namespace http
{
namespace
{
enum response_state : unsigned char
{
    field_name   = 0,
    length_low   = 1,
    length_high  = 2,
    field_value  = 10,
    field_end    = 11,
    status_start = 20,
    status_text  = 21
};

constexpr unsigned long long max_body_size = 68719476735ULL;// 64 GiB - 1

bool write_body_file(rpc_client &client, const unsigned char *bytes, unsigned int count)
{
    auto &file = client.uprawfile;
    auto &page = client.page;
    if (!file)
    {
        // httpwatch 按 pzraw_ 前缀识别框架自己的临时文件。
        page.tempfile = get_server_global_var().temp_path;
        page.tempfile.append(make_http_temp_raw_name());
        const int fd = pz_fd_open(page.tempfile.c_str(), O_WRONLY | O_CREAT | O_EXCL | PZ_O_BINARY, 0600);
        if (fd < 0)
        {
            return false;
        }
#ifdef _WIN32
        file.reset(::_fdopen(fd, "wb"));
#else
        file.reset(::fdopen(fd, "wb"));
#endif
        if (!file)
        {
            pz_fd_close(fd);
            std::remove(page.tempfile.c_str());
            return false;
        }
        page.isfile = true;
        // 分块响应到达阈值前可能已积累正文，先写入这部分再续写当前片。
        if (!page.content.empty())
        {
            if (std::fwrite(page.content.data(), 1, page.content.size(), file.get()) != page.content.size())
            {
                return false;
            }
            page.content.clear();
            page.content.shrink_to_fit();
        }
    }
    return std::fwrite(bytes, 1, count, file.get()) == count && !std::ferror(file.get());
}

void file_error(rpc_client &client)
{
    client.uprawfile.reset();
    if (client.page.isfile)
    {
        std::remove(client.page.tempfile.c_str());
        client.page.isfile = false;
    }
    client.page.tempfile.clear();
    client.error_msg = "RPC response file write failed";
    client.iserror   = true;
}

void finish_response(rpc_client &client)
{
    // 最后一批缓冲数据可能在 fclose 时才写入。
    if (client.uprawfile && std::fclose(client.uprawfile.release()) != 0)
    {
        file_error(client);
        return;
    }
    client.isfinish = true;
}
}// namespace

void rpc_client::reset_response()
{
    uprawfile.reset();
    iserror          = false;
    isfinish         = false;
    isbody           = false;
    cur_process_type = status_start;
    offsetnum        = 0;
    val_size         = 0;
    kv_num           = 0;
    kv_bytes         = 0;
    chunk_head_high  = false;
    chunk_head_byte  = 0;
    content_size     = -1;
    error_msg.clear();
    read_key.clear();
    read_value.clear();

    page.isfile         = false;
    page.ischunked      = false;
    page.status_code    = 0;
    page.page_size      = 0;
    page.content_length = 0;
    page.read_size      = 0;
    page.status_msg.clear();
    page.header.clear();
    page.cookie.clear();
    page.tempfile.clear();
    page.content_type.clear();
    page.encode_type.clear();
    page.content.clear();
    if (page.content.capacity() > CONST_PEER_BUFFER_SHRINK_SIZE)
    {
        page.content.shrink_to_fit();
    }
}

void rpc_client::process_headkv()
{
    ++kv_num;
    kv_bytes += read_key.size() + read_value.size();
    if (kv_num > CONST_RPC_KV_MAX_ITEMS || kv_bytes > CONST_RPC_KV_MAX_BYTES)
    {
        iserror = true;
        return;
    }
    if (read_key == "cookie")
    {
        const auto pos = read_value.find('=');
        if (pos != std::string::npos && pos != 0)
        {
            page.cookie.emplace_back(read_value.substr(0, pos), read_value.substr(pos + 1));
        }
    }
    else if (read_key == "type")
    {
        page.content_type.swap(read_value);
    }
    else if (read_key == "encode")
    {
        page.encode_type.swap(read_value);
    }
    else if (read_key == "chunk")
    {
        // 头部阶段用此标志记住 chunk 声明（包括 none），空行后才开始读块长。
        if (chunk_head_high)
        {
            iserror = true;
            return;
        }
        chunk_head_high = true;
        page.ischunked  = !read_value.empty() && read_value != "none";
    }
    else if (read_key == "size")
    {
        if (content_size >= 0 || read_value.empty() || read_value.size() > 8)
        {
            iserror = true;
            return;
        }
        unsigned long long size = 0;
        for (unsigned char c : read_value)
        {
            size = (size << 8) | c;
        }
        if (size > max_body_size)
        {
            iserror = true;
            return;
        }
        content_size   = static_cast<long long>(size);
        page.page_size = size;
        page.read_size = size;
    }
    else
    {
        page.header.emplace_back(std::move(read_key), std::move(read_value));
    }
}

void rpc_client::process(const unsigned char *buffer, unsigned int readnum)
{
    if (isfinish)
    {
        reset_response();
    }
    cur_process_type = status_start;
    val_size         = 0;
    content_size     = -1;
    process_append(buffer, readnum);
}

void rpc_client::process_append(const unsigned char *buffer, unsigned int readnum)
{
    offsetnum = 0;
    if (iserror || isfinish)
    {
        return;
    }
    if (!isbody)
    {
        process_parameter(buffer, readnum);
        if (!isbody || iserror)
        {
            return;
        }
    }
    if (page.ischunked)
    {
        process_body_chunk(buffer, readnum);
    }
    else
    {
        process_body(buffer, readnum);
    }
}

void rpc_client::process_value(const unsigned char *buffer, unsigned int readnum)
{
    if (offsetnum > readnum)
    {
        iserror = true;
        return;
    }
    const auto count = (std::min)(val_size, readnum - offsetnum);
    if (read_value.size() + count > CONST_RPC_KV_MAX_BYTES)
    {
        iserror = true;
        return;
    }
    if (count != 0)
    {
        read_value.append(reinterpret_cast<const char *>(buffer + offsetnum), count);
        offsetnum += count;
        val_size -= count;
    }
    if (val_size == 0)
    {
        cur_process_type = field_end;
    }
}

void rpc_client::process_parameter(const unsigned char *buffer, unsigned int readnum)
{
    while (offsetnum < readnum)
    {
        if (cur_process_type == field_value)
        {
            process_value(buffer, readnum);
            if (iserror)
            {
                return;
            }
            continue;
        }
        const unsigned char c = buffer[offsetnum++];
        switch (cur_process_type)
        {
        case status_start:
        {
            // 首行定长部分只需保存进度；三位状态码直接累加到最终字段。
            constexpr std::string_view pattern = "rpc ### ";
            const char expected                = pattern[val_size++];
            if (expected == '#' && c >= '0' && c <= '9')
            {
                page.status_code = page.status_code * 10 + (c - '0');
            }
            else if (expected == '#' || c != expected)
            {
                error_msg = "header info error";
                iserror   = true;
                return;
            }
            if (val_size == pattern.size())
            {
                val_size         = 0;
                cur_process_type = status_text;
            }
            break;
        }
        case status_text:
            if (c == '\n')
            {
                cur_process_type = field_name;
            }
            else if (page.status_msg.size() >= CONST_RPC_LINE_MAX)
            {
                iserror = true;
                return;
            }
            else
            {
                page.status_msg.push_back(static_cast<char>(c));
            }
            break;
        case field_name:
            if (c == '\n')
            {
                // 必须恰有一种定界方式：有效 size（含零）或分块到零长度块。
                if (!read_key.empty() || page.ischunked == (content_size >= 0))
                {
                    error_msg = "invalid RPC response framing";
                    iserror   = true;
                    return;
                }
                chunk_head_high = false;
                isbody          = true;
                return;
            }
            if (c == ' ' && !read_key.empty())
            {
                cur_process_type = length_high;
            }
            else if (c == ' ' || c == '\r' || read_key.size() >= 128)
            {
                iserror = true;
                return;
            }
            else
            {
                read_key.push_back(static_cast<char>(c));
            }
            break;
        case length_high:
            val_size         = static_cast<unsigned int>(c) << 8;
            cur_process_type = length_low;
            break;
        case length_low:
            val_size |= c;
            cur_process_type = val_size ? field_value : field_end;
            break;
        case field_end:
            if (c != '\n')
            {
                iserror = true;
                return;
            }
            process_headkv();
            if (iserror)
            {
                return;
            }
            read_key.clear();
            read_value.clear();
            cur_process_type = field_name;
            break;
        default:
            iserror = true;
            return;
        }
    }
}

void rpc_client::process_body_chunk(const unsigned char *buffer, unsigned int readnum)
{
    if (offsetnum > readnum)
    {
        iserror = true;
        return;
    }
    while (offsetnum < readnum && !iserror && !isfinish)
    {
        if (page.read_size == 0)
        {
            if (!chunk_head_high)
            {
                chunk_head_byte = buffer[offsetnum++];
                if (offsetnum == readnum)
                {
                    chunk_head_high = true;
                    return;
                }
            }
            page.read_size  = (static_cast<unsigned int>(chunk_head_byte) << 8) | buffer[offsetnum++];
            chunk_head_high = false;
            if (page.read_size == 0)
            {
                finish_response(*this);
                return;
            }
            if (page.content_length + page.read_size > max_body_size)
            {
                iserror = true;
                uprawfile.reset();
                return;
            }
            if (offsetnum == readnum)
            {
                return;
            }
        }
        process_body(buffer, readnum);
        if (!iserror && chunk_process)
        {
            chunk_process(shared_from_this());
        }
    }
}

void rpc_client::process_body(const unsigned char *buffer, unsigned int readnum)
{
    if (iserror || isfinish)
    {
        return;
    }
    if (offsetnum > readnum)
    {
        iserror = true;
        return;
    }
    const auto count = static_cast<unsigned int>((std::min<unsigned long long>)(page.read_size, readnum - offsetnum));
    if (count != 0)
    {
        if (page.isfile || page.page_size > CONST_RPC_BODY_MEM_LIMIT || page.content.size() + count > CONST_RPC_BODY_MEM_LIMIT)
        {
            if (!write_body_file(*this, buffer + offsetnum, count))
            {
                file_error(*this);
                return;
            }
        }
        else
        {
            // 已实际收到分片正文才按声明大小预留；整片到齐时 append 自身只需一次分配。
            if (page.content_length == 0 && count < page.page_size && page.content.capacity() < page.page_size)
            {
                page.content.reserve(static_cast<std::size_t>(page.page_size));
            }
            page.content.append(reinterpret_cast<const char *>(buffer + offsetnum), count);
        }
        offsetnum += count;
        page.read_size -= count;
        page.content_length += count;
    }
    if (!page.ischunked && page.read_size == 0)
    {
        finish_response(*this);
    }
}
}// namespace http
