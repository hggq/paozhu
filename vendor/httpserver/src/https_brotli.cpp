#include <string>
#include <array>
#include "https_brotli.h"
#include "cost_define.h"

namespace http
{
    namespace
    {
// 动态档 level 来自 common/cost_define.h（PAOZHU_BROTLI_DYNAMIC_QUALITY / _LGWIN）：
// 正常部署与压测都走同一低延迟档，不再按 BENCHMARK 分流；保留 -D 覆盖能力。
#ifndef PAOZHU_BROTLI_DYNAMIC_QUALITY
#define PAOZHU_BROTLI_DYNAMIC_QUALITY 1
#endif
#ifndef PAOZHU_BROTLI_DYNAMIC_LGWIN
#define PAOZHU_BROTLI_DYNAMIC_LGWIN 20
#endif

        // 每请求生成、无法缓存的动态响应用低延迟档；静态资源走
        // brotli_encode() / brotli_encode_file() 的静态档（PAOZHU_BROTLI_STATIC_QUALITY），
        // 一次压缩长期复用，压缩率比单请求延迟更重要。
        BrotliEncoderState *create_dynamic_encoder()
        {
            BrotliEncoderState *instance = BrotliEncoderCreateInstance(nullptr, nullptr, nullptr);
            if (!instance)
            {
                return nullptr;
            }
            if (!BrotliEncoderSetParameter(instance, BROTLI_PARAM_QUALITY, PAOZHU_BROTLI_DYNAMIC_QUALITY) ||
                !BrotliEncoderSetParameter(instance, BROTLI_PARAM_LGWIN, PAOZHU_BROTLI_DYNAMIC_LGWIN))
            {
                BrotliEncoderDestroyInstance(instance);
                return nullptr;
            }
            return instance;
        }
    } // namespace

    // 动态输出专用：一次性 FINISH，输出缓冲 2KB，每请求新建/销毁实例。
    // 实测实例创建销毁仅 0.1us，成本几乎全在 quality，故降档即是全部收益。
    bool brotli_encode_dynamic(const std::string &data, std::string &out_data)
    {
        std::array<unsigned char, 2048> buffer;
        BrotliEncoderState *instance = create_dynamic_encoder();
        if (!instance)
        {
            return false;
        }

        // 与通用 brotli_encode() 保持同样的 append 语义，不清空 out_data，
        // 这样两档除编码器参数外的行为逐字一致。
        size_t available_in = data.length(), available_out = buffer.size();
        const unsigned char *next_in = reinterpret_cast<const unsigned char *>(data.c_str());
        unsigned char *next_out = buffer.data();
        bool ok = true;

        do
        {
            if (!BrotliEncoderCompressStream(
                    instance, BROTLI_OPERATION_FINISH,
                    &available_in, &next_in, &available_out, &next_out, nullptr))
            {
                ok = false;
                break;
            }
            out_data.append(reinterpret_cast<const char *>(buffer.data()), buffer.size() - available_out);
            available_out = buffer.size();
            next_out = buffer.data();
        } while (!(available_in == 0 && BrotliEncoderIsFinished(instance)));

        BrotliEncoderDestroyInstance(instance);
        if (!ok)
        {
            out_data.clear();
            return false;
        }
        return true;
    }

    bool brotli_encode(const std::string &data, std::string &out_data, int quality)
    {
        std::array<unsigned char, 2048> buffer;
        auto instance = BrotliEncoderCreateInstance(nullptr, nullptr, nullptr);
        if (!instance)
            return false;
        // quality 0-11, 1=最快, 11=最佳压缩
        BrotliEncoderSetParameter(instance, BROTLI_PARAM_QUALITY, static_cast<uint32_t>(quality));

        size_t available_in = data.length(), available_out = buffer.size();
        const unsigned char *next_in = reinterpret_cast<const unsigned char *>(data.c_str());
        unsigned char *next_out = buffer.data();
        bool ok = true;

        do
        {
            if (!BrotliEncoderCompressStream(
                    instance, BROTLI_OPERATION_FINISH,
                    &available_in, &next_in, &available_out, &next_out, nullptr))
            {
                ok = false;
                break;
            }
            out_data.append(reinterpret_cast<const char *>(buffer.data()), buffer.size() - available_out);
            available_out = buffer.size();
            next_out = buffer.data();
        } while (!(available_in == 0 && BrotliEncoderIsFinished(instance)));

        BrotliEncoderDestroyInstance(instance);
        if (!ok)
        {
            out_data.clear();
            return false;
        }
        return true;
    }

    bool brotli_encode(const std::string &data, std::string &out_data, unsigned char *buffer, unsigned int buffer_size)
    {
        auto instance = BrotliEncoderCreateInstance(nullptr, nullptr, nullptr);
        if (!instance)
            return false;

        size_t available_in = data.length(), available_out = buffer_size;
        const unsigned char *next_in = reinterpret_cast<const unsigned char *>(data.c_str());
        unsigned char *next_out = buffer;
        bool ok = true;

        do
        {
            if (!BrotliEncoderCompressStream(
                    instance, BROTLI_OPERATION_FINISH,
                    &available_in, &next_in, &available_out, &next_out, nullptr))
            {
                ok = false;
                break;
            }
            out_data.append(reinterpret_cast<const char *>(buffer), buffer_size - available_out);
            available_out = buffer_size;
            next_out = buffer;
        } while (!(available_in == 0 && BrotliEncoderIsFinished(instance)));

        BrotliEncoderDestroyInstance(instance);
        if (!ok)
        {
            out_data.clear();
            return false;
        }
        return true;
    }

    bool brotli_encode_file(std::FILE *fp, long long file_size, std::string &out_data)
    {
        if (!fp || file_size <= 0)
            return false;

        constexpr unsigned int CHUNK = 16384;
        unsigned char in[CHUNK];
        unsigned char out[CHUNK];

        auto instance = BrotliEncoderCreateInstance(nullptr, nullptr, nullptr);
        if (!instance)
            return false;

        // 静态档不再依赖库默认，显式吃 cost_define.h 的宏（与 brotli_encode 缺省参数同源）。
        BrotliEncoderSetParameter(instance, BROTLI_PARAM_QUALITY, static_cast<uint32_t>(PAOZHU_BROTLI_STATIC_QUALITY));

        long long remaining = file_size;
        BrotliEncoderOperation op = BROTLI_OPERATION_PROCESS;
        bool ok = true;

        do
        {
            size_t chunk = (remaining > (long long)CHUNK) ? CHUNK : (size_t)remaining;
            size_t nread = fread(in, 1, chunk, fp);
            // 短读＝文件在 stat 之后被截断或读错误。绝不能把不完整的输入当成功收尾，
            // 否则会得到一个"能解压但内容缺失"的 br 流并写进缓存长期命中。
            // Short read = file truncated after stat, or a read error. Never finish a stream
            // from incomplete input: it yields a decodable but truncated br payload that then
            // gets cached and served forever.
            if (nread != chunk)
            {
                ok = false;
                break;
            }
            remaining -= (long long)nread;

            size_t available_in  = nread;
            const unsigned char *next_in = in;
            if (remaining == 0)
                op = BROTLI_OPERATION_FINISH;

            do
            {
                size_t available_out = CHUNK;
                unsigned char *next_out = out;
                if (!BrotliEncoderCompressStream(instance, op,
                                                 &available_in, &next_in, &available_out, &next_out, nullptr))
                {
                    ok = false;
                    break;
                }
                out_data.append(reinterpret_cast<const char *>(out), CHUNK - available_out);
            } while (available_in > 0 || (op == BROTLI_OPERATION_FINISH && !BrotliEncoderIsFinished(instance)));

            if (!ok)
                break;
        } while (op != BROTLI_OPERATION_FINISH || !BrotliEncoderIsFinished(instance));

        if (!BrotliEncoderIsFinished(instance))
            ok = false;

        BrotliEncoderDestroyInstance(instance);
        return ok && !out_data.empty();
    }

    bool brotli_decode(const std::string &data, std::string &out_data)
    {
        std::array<unsigned char, 2048> buffer;
        auto instance = BrotliDecoderCreateInstance(nullptr, nullptr, nullptr);
        if (!instance)
            return false;

        size_t available_in = data.length(), available_out = buffer.size();
        const unsigned char *next_in = reinterpret_cast<const unsigned char *>(data.c_str());
        unsigned char *next_out = buffer.data();
        bool ok = true;

        for (;;)
        {
            size_t before_in  = available_in;
            size_t before_out = available_out;
            BrotliDecoderResult per_result = BrotliDecoderDecompressStream(
                instance,
                &available_in, &next_in, &available_out, &next_out, nullptr);
            out_data.append(reinterpret_cast<const char *>(buffer.data()), buffer.size() - available_out);
            available_out = buffer.size();
            next_out = buffer.data();

            if (per_result == BROTLI_DECODER_RESULT_SUCCESS)
                break;
            // 截断的输入会让解码器既不报错也不再消费/产出，再转下去就是空转
            // A truncated input leaves the decoder neither erroring nor making progress;
            // looping again would just spin.
            if (per_result == BROTLI_DECODER_RESULT_ERROR ||
                (before_in == available_in && before_out == available_out))
            {
                ok = false;
                break;
            }
        }

        BrotliDecoderDestroyInstance(instance);
        if (!ok)
        {
            out_data.clear();
            return false;
        }
        return true;
    }
    bool brotli_decode(const std::string &data, std::string &out_data, unsigned char *buffer, unsigned int buffer_size)
    {
        auto instance = BrotliDecoderCreateInstance(nullptr, nullptr, nullptr);
        if (!instance)
            return false;

        size_t available_in = data.length(), available_out = buffer_size;
        const unsigned char *next_in = reinterpret_cast<const unsigned char *>(data.c_str());
        unsigned char *next_out = buffer;
        bool ok = true;

        for (;;)
        {
            size_t before_in  = available_in;
            size_t before_out = available_out;
            BrotliDecoderResult per_result = BrotliDecoderDecompressStream(
                instance,
                &available_in, &next_in, &available_out, &next_out, nullptr);
            out_data.append(reinterpret_cast<const char *>(buffer), buffer_size - available_out);
            available_out = buffer_size;
            next_out = buffer;

            if (per_result == BROTLI_DECODER_RESULT_SUCCESS)
                break;
            if (per_result == BROTLI_DECODER_RESULT_ERROR ||
                (before_in == available_in && before_out == available_out))
            {
                ok = false;
                break;
            }
        }

        BrotliDecoderDestroyInstance(instance);
        if (!ok)
        {
            out_data.clear();
            return false;
        }
        return true;
    }
}
