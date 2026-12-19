#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <asio/awaitable.hpp>
#include "rpc_bench_echo.h"
#include "httppeer.h"
#include "client_session.h"
#include "func.h"
#include "server_localvar.h"

namespace http
{
namespace
{
bool consume_tempraw(httppeer &peer, bool echo)
{
    namespace fs          = std::filesystem;
    const auto &root      = get_server_global_var().temp_path;
    std::string_view name = peer.files["tempraw"]["tempfile"].to_string_view();
    if (root.empty() || !name.starts_with(root))
        return false;
    name.remove_prefix(root.size());
    if (!name.starts_with(HTTP_TEMP_RAW_PREFIX) || !is_http_temp_filename(name))
        return false;

    std::error_code ec;
    const auto path = fs::canonical(root, ec) / name;
    if (ec || !fs::is_regular_file(fs::symlink_status(path, ec)))
        return false;

    bool loaded = true;
    if (echo)
    {
        std::ifstream body(path, std::ios::binary);
        peer.output.resize(peer.content_length);
        loaded = static_cast<bool>(body.read(peer.output.data(), static_cast<std::streamsize>(peer.output.size())));
    }
    // Close before unlinking on Windows, including a failed read or a request without rid.
    return fs::remove(path, ec) && loaded;
}
}// namespace

//@urlpath(null,rpc_bench_echo)
asio::awaitable<std::string> rpc_bench_echo(std::shared_ptr<httppeer> peer)
{
    // checkhttp2 marks the session, not the peer, with the RPC protocol number.
    if (peer->socket_session->httpv != 7)
    {
        peer->status(400);
        co_return "";
    }

    const auto rid = peer->post["rid"].to_string_view();
    if (peer->files.isset("tempraw"))
    {
        if (!consume_tempraw(*peer, !rid.empty()))
        {
            peer->output.clear();
            peer->status(500);
            co_return "";
        }
    }
    else if (!rid.empty())
    {
        peer->output.swap(peer->rawcontent);
    }
    if (rid.empty())
    {
        peer->status(400);
        co_return "";
    }

    peer->type("application/octet-stream");
    peer->send_header["x-rid"]  = rid;
    peer->send_header["x-port"] = std::to_string(peer->socket_session->getremoteport());
    co_return "";
}
}// namespace http
