#include "test_framework.hpp"

#include "httppeer.h"
#include "http2_parse.h"
#include "urlcode.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace
{
bool points_into(std::string_view view, const std::string &owner)
{
    const auto begin = reinterpret_cast<std::uintptr_t>(owner.data());
    const auto end   = begin + owner.size();
    const auto ptr   = reinterpret_cast<std::uintptr_t>(view.data());
    return ptr >= begin && ptr <= end && view.size() <= end - ptr;
}

void parse_query(http::http2parse &parser, const std::shared_ptr<http::httppeer> &peer,
                 const std::string &target)
{
    peer->stream_id = 3;
    parser.path_process(":path", target, peer);
}

std::string make_frame(unsigned char type, unsigned int stream_id, unsigned char flags,
                       const std::string &payload = {})
{
    const unsigned int length = static_cast<unsigned int>(payload.size());
    std::string frame;
    frame.push_back(static_cast<char>((length >> 16) & 0xFF));
    frame.push_back(static_cast<char>((length >> 8) & 0xFF));
    frame.push_back(static_cast<char>(length & 0xFF));
    frame.push_back(static_cast<char>(type));
    frame.push_back(static_cast<char>(flags));
    frame.push_back(static_cast<char>((stream_id >> 24) & 0xFF));
    frame.push_back(static_cast<char>((stream_id >> 16) & 0xFF));
    frame.push_back(static_cast<char>((stream_id >> 8) & 0xFF));
    frame.push_back(static_cast<char>(stream_id & 0xFF));
    frame.append(payload);
    return frame;
}

void parse_form(http::http2parse &parser, http::HTTP2_POST_DATA_T &post,
                const std::string &body)
{
    post.peer             = std::make_shared<http::httppeer>();
    post.peer->stream_id  = 5;
    post.peer->rawcontent = body;
    post.stream_id        = 5;
    parser.post_www_form_urlencoded(post);
}
} // namespace

TEST_CASE(http2_query_views_and_decoding)
{
    const std::string query = "a=hello+world&b=%2F&flag&arr%5Bx%5D=y&eq=b=c&&empty=&skip==z";
    const std::string target = "/q?" + query;
    http::http2parse parser;
    auto peer = std::make_shared<http::httppeer>();

    parse_query(parser, peer, target);

    REQUIRE_EQ(parser.error, 0u);
    REQUIRE_EQ(peer->url, target);
    REQUIRE_EQ(peer->querystring, query);
    REQUIRE(points_into(peer->querystring, peer->url));
    REQUIRE_EQ(peer->urlpath, "/q");
    REQUIRE_EQ(peer->get["a"].to_string(), "hello world");
    REQUIRE_EQ(peer->get["b"].to_string(), "/");
    REQUIRE_EQ(peer->get["flag"].to_string(), "");
    REQUIRE_EQ(peer->get["arr"]["x"].to_string(), "y");
    REQUIRE_EQ(peer->get["eq"].to_string(), "b=c");
    REQUIRE_EQ(peer->get["empty"].to_string(), "");
    REQUIRE_EQ(peer->get["skip"].to_string(), "=z");
}

TEST_CASE(http2_query_raw_utf8_is_preserved)
{
    const std::string target = "/你好?名字=值&mixed=é";
    http::http2parse parser;
    auto peer = std::make_shared<http::httppeer>();

    parse_query(parser, peer, target);

    REQUIRE_EQ(parser.error, 0u);
    REQUIRE_EQ(peer->url, target);
    REQUIRE_EQ(peer->querystring, "名字=值&mixed=é");
    REQUIRE(points_into(peer->querystring, peer->url));
    REQUIRE_EQ(peer->urlpath, "/你好");
    REQUIRE_EQ(peer->get["名字"].to_string(), "值");
    REQUIRE_EQ(peer->get["mixed"].to_string(), "é");
}

TEST_CASE(http2_pseudo_and_hop_by_hop_header_validation)
{
    const std::vector<std::pair<std::string, std::string>> valid_pseudos = {
        {":method", "GET"}, {":scheme", "https"}, {":path", "/"},
        {":authority", "example.com"}, {":protocol", "websocket"}};
    for (const auto &[name, value] : valid_pseudos)
    {
        http::http2parse parser;
        auto peer = std::make_shared<http::httppeer>();
        peer->stream_id = 3;
        peer->httpv     = 2;
        peer->begin_request_headers();
        parser.header_process(name, value, 0, peer);
        REQUIRE_EQ(parser.error, 0u);
    }

    const std::vector<std::string> invalid_headers = {
        ":status", ":unknown", ":Method", "X-Test", "Bad Name", std::string("bad\tname", 8),
        "connection", "keep-alive", "proxy-connection", "transfer-encoding", "upgrade"};
    for (const auto &name : invalid_headers)
    {
        http::http2parse parser;
        auto peer = std::make_shared<http::httppeer>();
        peer->stream_id = 3;
        peer->httpv     = 2;
        peer->begin_request_headers();
        parser.header_process(name, "value", 0, peer);
        REQUIRE_EQ(parser.error, 40025u);
        REQUIRE(!parser.error_is_conn);
        REQUIRE_EQ(parser.error_stream_id, 3u);
        REQUIRE_EQ(parser.h2_error_code, 1u);
    }

    for (const auto &[name, value, expected_error] : {
             std::tuple<std::string, std::string, unsigned int>{"te", "trailers", 0u},
             std::tuple<std::string, std::string, unsigned int>{"te", "gzip", 40025u},
             std::tuple<std::string, std::string, unsigned int>{"content-type", "text/plain", 0u},
             std::tuple<std::string, std::string, unsigned int>{"upgrade-insecure-requests", "1", 0u}})
    {
        http::http2parse parser;
        auto peer = std::make_shared<http::httppeer>();
        peer->stream_id = 3;
        peer->httpv     = 2;
        peer->begin_request_headers();
        parser.header_process(name, value, 0, peer);
        REQUIRE_EQ(parser.error, expected_error);
    }
}

TEST_CASE(http2_path_and_header_values_reject_controls)
{
    http::http2parse parser;
    auto peer = std::make_shared<http::httppeer>();
    peer->stream_id = 3;
    peer->url         = "/stale";
    peer->urlpath     = "/stale";
    peer->querystring = "stale=1";
    peer->pathinfos.push_back("stale");

    parser.path_process(":path", "/a\tb?q=\x01", peer);

    REQUIRE_EQ(parser.error, 40025u);
    REQUIRE(!parser.error_is_conn);
    REQUIRE_EQ(parser.error_stream_id, 3u);
    REQUIRE_EQ(parser.h2_error_code, 1u);
    REQUIRE(peer->url.empty());
    REQUIRE(peer->urlpath.empty());
    REQUIRE(peer->querystring.empty());
    REQUIRE(peer->querystring.data() == nullptr);
    REQUIRE(peer->pathinfos.empty());

    http::http2parse header_parser;
    auto header_peer = std::make_shared<http::httppeer>();
    header_peer->stream_id = 3;
    header_parser.header_process("x-test", "a\tb", 0, header_peer);
    REQUIRE_EQ(header_parser.error, 40025u);
    REQUIRE(!header_parser.error_is_conn);
    REQUIRE_EQ(header_parser.error_stream_id, 3u);
    REQUIRE_EQ(header_parser.h2_error_code, 1u);
}

TEST_CASE(http2_path_errors_clear_url_views)
{
    const std::string key49(49, 'A');
    const std::vector<std::tuple<std::string, unsigned int>> cases = {
        {"/caf\t", 40025u},
        {"/caf\t?q=1", 40025u},
        {"/caf?q=\x01", 40025u},
        {"/caf?q=%\x7f", 40025u},
        {"/%2F", 40095u},
        {"/q?" + key49 + "=v", 40175u}};
    for (const auto &[target, expected_error] : cases)
    {
        http::http2parse parser;
        auto peer = std::make_shared<http::httppeer>();
        peer->stream_id     = 3;
        peer->url           = "/stale";
        peer->urlpath       = "/stale";
        peer->querystring   = "stale=1";
        peer->pathinfos.push_back("stale");
        parser.path_process(":path", target, peer);
        REQUIRE_EQ(parser.error, expected_error);
        REQUIRE(peer->url.empty());
        REQUIRE(peer->urlpath.empty());
        REQUIRE(peer->querystring.empty());
        REQUIRE(peer->querystring.data() == nullptr);
        REQUIRE(peer->pathinfos.empty());
    }
}

TEST_CASE(http2_query_empty_and_repeated_separators)
{
    const std::vector<std::string> targets = {"/q", "/q?", "/q?&", "/q?&&", "/q?a=1&", "/q?a===&b==c=d"};
    for (const auto &target : targets)
    {
        http::http2parse parser;
        auto peer = std::make_shared<http::httppeer>();
        parse_query(parser, peer, target);
        REQUIRE_EQ(parser.error, 0u);
        REQUIRE_EQ(peer->url, target);
        const auto query_pos = target.find('?');
        const std::string expected_query = query_pos == std::string::npos
                                               ? ""
                                               : target.substr(query_pos + 1);
        REQUIRE_EQ(peer->querystring, expected_query);
        if (!expected_query.empty())
        {
            REQUIRE(points_into(peer->querystring, peer->url));
        }
    }

    http::http2parse parser;
    auto peer = std::make_shared<http::httppeer>();
    parse_query(parser, peer, "/q?a===&b==c=d");
    REQUIRE_EQ(peer->get["a"].to_string(), "==");
    REQUIRE_EQ(peer->get["b"].to_string(), "=c=d");
}

TEST_CASE(http2_query_key_limits_and_error_codes)
{
    const std::string key48(48, 'A');
    const std::string key49(49, 'A');
    std::string encoded73;
    std::string encoded74;
    for (int i = 0; i < 24; ++i)
    {
        encoded73 += "%41";
        encoded74 += "%41";
    }
    encoded73 += "A";
    encoded74 += "AA";

    struct QueryCase
    {
        std::string target;
        unsigned int error;
    };
    const std::vector<QueryCase> cases = {
        {"/q?" + key48 + "=v", 0},
        {"/q?" + encoded73 + "=v", 0},
        {"/q?" + encoded74 + "=v", 40174},
        {"/q?" + encoded74 + "&x=1", 40174},
        {"/q?" + encoded74, 40174},
        {"/q?a=1&" + encoded74, 40174},
        {"/q?" + key49 + "&x=1", 40173},
        {"/q?" + key49 + "=v", 40175},
        {"/q?a=1&" + key49, 40176},
        {"/q?" + key49, 40177},
    };
    for (const auto &item : cases)
    {
        http::http2parse parser;
        auto peer = std::make_shared<http::httppeer>();
        parse_query(parser, peer, item.target);
        REQUIRE_EQ(parser.error, item.error);
    }
}

TEST_CASE(http2_query_legacy_percent_decode_and_token_boundaries)
{
    const std::string target = "/q?a%&b=1&c%=x&d=%&e=%A&f%==x&g%A=x&letter=%AZ&invalid=%GG&eq=%3D&plus=a+b";
    http::http2parse parser;
    auto peer = std::make_shared<http::httppeer>();

    parse_query(parser, peer, target);

    REQUIRE_EQ(parser.error, 0u);
    REQUIRE_EQ(peer->url, target);
    REQUIRE(points_into(peer->querystring, peer->url));
    REQUIRE_EQ(peer->urlpath, "/q");
    REQUIRE_EQ(peer->get["a%"].to_string(), "");
    REQUIRE_EQ(peer->get["b"].to_string(), "1");
    REQUIRE_EQ(peer->get["c%"].to_string(), "x");
    REQUIRE_EQ(peer->get["d%"].to_string(), "");
    REQUIRE_EQ(peer->get["e%A"].to_string(), "");
    REQUIRE_EQ(peer->get["f%"].to_string(), "=x");
    REQUIRE_EQ(peer->get["g%A"].to_string(), "x");
    REQUIRE_EQ(peer->get["letter"].to_string(), http::url_decode("%AZ", 3));
    REQUIRE_EQ(peer->get["invalid"].to_string(), http::url_decode("%GG", 3));
    REQUIRE_EQ(peer->get["eq"].to_string(), "=");
    REQUIRE_EQ(peer->get["plus"].to_string(), "a b");
}

TEST_CASE(http2_path_error_priority_and_control_lookahead)
{
    const std::string key49(49, 'A');
    {
        http::http2parse parser;
        auto peer = std::make_shared<http::httppeer>();
        parse_query(parser, peer, "/%2F?" + key49 + "=v");
        REQUIRE_EQ(parser.error, 40095u);
        REQUIRE_EQ(peer->get.size(), 0u);
    }
    {
        http::http2parse parser;
        auto peer = std::make_shared<http::httppeer>();
        parse_query(parser, peer, "/%2F?" + key49 + "=v&\t");
        REQUIRE_EQ(parser.error, 40025u);
        REQUIRE(!parser.error_is_conn);
        REQUIRE_EQ(parser.error_stream_id, 3u);
        REQUIRE_EQ(parser.h2_error_code, 1u);
    }
    for (unsigned int c = 0; c < 0x20; ++c)
    {
        std::string target = "/q?x=%A";
        target.push_back(static_cast<char>(c));
        http::http2parse parser;
        auto peer = std::make_shared<http::httppeer>();
        parse_query(parser, peer, target);
        REQUIRE_EQ(parser.error, 40025u);
        REQUIRE(!parser.error_is_conn);
        REQUIRE_EQ(parser.error_stream_id, 3u);
    }
    {
        std::string target = "/q?x=%A";
        target.push_back(static_cast<char>(0x7f));
        http::http2parse parser;
        auto peer = std::make_shared<http::httppeer>();
        parse_query(parser, peer, target);
        REQUIRE_EQ(parser.error, 40025u);
    }
}

TEST_CASE(http2_urlencoded_form_decoding)
{
    const std::string body = "a=hello+world&b=%2F&flag&arr%5Bx%5D=y&eq=b=c&&empty=&skip==z";
    http::http2parse parser;
    http::HTTP2_POST_DATA_T post;

    parse_form(parser, post, body);

    REQUIRE_EQ(parser.error, 0u);
    REQUIRE_EQ(post.peer->post["a"].to_string(), "hello world");
    REQUIRE_EQ(post.peer->post["b"].to_string(), "/");
    REQUIRE_EQ(post.peer->post["flag"].to_string(), "");
    REQUIRE_EQ(post.peer->post["arr"]["x"].to_string(), "y");
    REQUIRE_EQ(post.peer->post["eq"].to_string(), "b=c");
    REQUIRE_EQ(post.peer->post["empty"].to_string(), "");
    REQUIRE_EQ(post.peer->post["skip"].to_string(), "=z");
}

TEST_CASE(http2_urlencoded_form_empty_and_repeated_separators)
{
    for (const std::string body : {"", "&", "&&", "a=1&", "a==&b==c=d"})
    {
        http::http2parse parser;
        http::HTTP2_POST_DATA_T post;
        parse_form(parser, post, body);
        REQUIRE_EQ(parser.error, 0u);
    }

    http::http2parse parser;
    http::HTTP2_POST_DATA_T post;
    parse_form(parser, post, "a==&b==c=d");
    REQUIRE_EQ(post.peer->post["a"].to_string(), "=");
    REQUIRE_EQ(post.peer->post["b"].to_string(), "=c=d");
}

TEST_CASE(http2_urlencoded_form_key_limits_and_error_codes)
{
    const std::string key72(72, 'A');
    const std::string key73(73, 'A');
    std::string encoded73;
    std::string encoded74;
    for (int i = 0; i < 24; ++i)
    {
        encoded73 += "%41";
        encoded74 += "%41";
    }
    encoded73 += "A";
    encoded74 += "AA";

    struct FormCase
    {
        std::string body;
        unsigned int error;
    };
    const std::vector<FormCase> cases = {
        {key72 + "=v", 0},
        {encoded73 + "=v", 0},
        {encoded74 + "=v", 40197},
        {encoded74 + "&x=1", 40197},
        {encoded74, 40197},
        {"a=1&" + encoded74, 40197},
        {key73 + "&x=1", 40196},
        {key73 + "=v", 40198},
        {"a=1&" + key73, 40199},
        {key73, 40200},
    };
    for (const auto &item : cases)
    {
        http::http2parse parser;
        http::HTTP2_POST_DATA_T post;
        parse_form(parser, post, item.body);
        REQUIRE_EQ(parser.error, item.error);
        if (item.error != 0)
        {
            REQUIRE(!parser.error_is_conn);
            REQUIRE_EQ(parser.error_stream_id, 5u);
            REQUIRE_EQ(parser.h2_error_code, 1u);
        }
    }
}

TEST_CASE(http2_request_header_host_alias_restored)
{
    http::http2parse parser;
    auto peer = std::make_shared<http::httppeer>();
    peer->stream_id = 3;
    peer->httpv     = 2;
    peer->begin_request_headers();

    std::string authority = "example.com";
    peer->add_request_header(":authority", authority);
    REQUIRE(parser.host_header_set(authority, peer, true));
    peer->add_request_header(":method", "GET");
    peer->add_request_header("cookie", "a=1");
    parse_query(parser, peer, "/a/%41?x=1");
    peer->finalize_request_headers();

    REQUIRE_EQ(parser.error, 0u);
    REQUIRE_EQ(peer->get_header("host"), authority);
    REQUIRE(peer->header.find("urlpath") == peer->header.end());
    REQUIRE(peer->header.find("method") == peer->header.end());
    REQUIRE(peer->header.find("querystring") == peer->header.end());
    REQUIRE_EQ(peer->urlpath, "/a/A");
    REQUIRE_EQ(peer->querystring, "x=1");
    REQUIRE(peer->header.find("cookie") == peer->header.end());

    for (const auto &[name, value] : peer->header)
    {
        REQUIRE(points_into(name, peer->rawheader));
        REQUIRE(points_into(value, peer->rawheader));
    }
}

namespace http::httpserver
{
std::shared_ptr<httppeer> acquire_peer()
{
    return std::make_shared<httppeer>();
}
} // namespace http::httpserver

TEST_CASE(http2_unknown_frame_and_reserved_stream_bit_ignored)
{
    http::http2parse parser;
    parser.max_client_stream_id = 3;
    std::string wire = make_frame(0xFF, 3, 0, "ignored");
    wire += make_frame(0x08, 0x80000003u, 0, std::string("\x00\x00\x00\x01", 4));

    REQUIRE_EQ(parser.process(reinterpret_cast<const unsigned char *>(wire.data()),
                              static_cast<unsigned int>(wire.size())),
               wire.size());
    REQUIRE_EQ(parser.error, 0u);
    REQUIRE_EQ(parser.winupdate_dropped, 1u);
}

TEST_CASE(http2_priority_self_dependency_is_stream_error)
{
    http::http2parse parser;
    http::HTTP2_PACK_DATA_T frame;
    frame.frame_type = 0x02;
    frame.stream_id = 3;
    frame.payload    = std::string("\x80\x00\x00\x03\x10", 5);

    parser.readpriority(frame);

    REQUIRE_EQ(parser.error, 40237u);
    REQUIRE(!parser.error_is_conn);
    REQUIRE_EQ(parser.error_stream_id, 3u);
    REQUIRE_EQ(parser.h2_error_code, 1u);
}

TEST_CASE(http2_hpack_size_update_placement)
{
    http::http2parse parser;
    auto peer = std::make_shared<http::httppeer>();
    peer->stream_id = 3;
    peer->httpv     = 2;

    parser.hpack_block_process(std::string("\x20\x82", 2), peer);
    REQUIRE_EQ(parser.error, 0u);
    REQUIRE_EQ(parser.dynamic_table_max_size, 0u);

    parser.hpack_block_process(std::string("\x82\x20", 2), peer);
    REQUIRE_EQ(parser.error, 40238u);
    REQUIRE(parser.error_is_conn);
    REQUIRE_EQ(parser.error_stream_id, 0u);
    REQUIRE_EQ(parser.h2_error_code, 0x9u);
}

TEST_CASE(http2_stream_error_preserves_hpack_table)
{
    http::http2parse parser;
    auto peer = std::make_shared<http::httppeer>();
    peer->stream_id = 3;
    peer->httpv     = 2;
    parser.dynamic_table_max_size = 4096;
    parser.set_stream_error(40237, 3, 0x1);

    const std::string block = std::string("\x40\x01x\x7f\x00", 5) + std::string(127, 'y');
    parser.hpack_block_process(block, peer);

    REQUIRE_EQ(parser.error, 40237u);
    REQUIRE(!parser.error_is_conn);
    REQUIRE_EQ(parser.error_stream_id, 3u);
    REQUIRE_EQ(parser.h2_error_code, 1u);
    REQUIRE_EQ(parser.dynamic_table_size, 160u);
    REQUIRE_EQ(parser.dynamic_lists.size(), 1u);
    REQUIRE(peer->header.empty());
}

TEST_MAIN()
