#include "test_framework.hpp"

#include "func.h"
#include "http_parse.h"
#include "httppeer.h"
#include "rpc_parse.h"
#include "serverconfig.h"
#include "urlcode.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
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

void require_path_views(const std::string &urlpath, const std::vector<std::string_view> &pathinfos)
{
    for (const auto &segment : pathinfos)
    {
        REQUIRE(points_into(segment, urlpath));
    }
}

void require_urlpath(std::string_view raw, const std::string &expected)
{
    std::string urlpath;
    std::vector<std::string_view> pathinfos;
    REQUIRE(http::build_urlpath(raw, urlpath, pathinfos));
    REQUIRE_EQ(urlpath, expected);
    require_path_views(urlpath, pathinfos);

    std::vector<std::string_view> expected_segments;
    for (std::size_t pos = 1; pos < expected.size();)
    {
        const auto slash = expected.find('/', pos);
        expected_segments.emplace_back(expected.data() + pos, (slash == std::string::npos ? expected.size() : slash) - pos);
        if (slash == std::string::npos)
        {
            break;
        }
        pos = slash + 1;
    }
    REQUIRE_EQ(pathinfos.size(), expected_segments.size());
    for (std::size_t i = 0; i < pathinfos.size() && i < expected_segments.size(); ++i)
    {
        REQUIRE_EQ(pathinfos[i], expected_segments[i]);
    }
}
} // namespace

TEST_CASE(request_headers_http1_append_and_views)
{
    http::httppeer peer;
    peer.begin_request_headers();
    peer.header.insert_or_assign("host", "example.com");
    peer.header.insert_or_assign("x-mixed", "first");

    // header map 在解析行到达时直接填充，解析器写入前先 lower-case 键名。
    // header map is filled as each parsed line arrives; the parser lowercases keys.
    REQUIRE_EQ(peer.header.size(), std::size_t{2});

    // Duplicate names keep the last value.
    peer.header.insert_or_assign("x-mixed", "last");
    peer.header.insert_or_assign("cookie", "sid=abc; theme=dark");

    REQUIRE_EQ(peer.get_header("host"), "example.com");
    REQUIRE_EQ(peer.get_header("X-MIXED"), "last");
    REQUIRE_EQ(peer.get_header("cookie"), "sid=abc; theme=dark");
    REQUIRE_EQ(peer.header.size(), std::size_t{3});
}

TEST_CASE(request_headers_preserve_h2_fields_and_values)
{
    http::httppeer peer;
    peer.begin_request_headers();
    peer.header.insert_or_assign(":method", "GET");
    peer.header.insert_or_assign(":path", "/a?x=1");
    peer.header.insert_or_assign(":authority", "example.com");
    peer.header.insert_or_assign("x-empty", "");
    peer.header.insert_or_assign("x-spaced", "  value: tail ");
    peer.header.insert_or_assign("cookie", "a=1");

    REQUIRE_EQ(peer.get_header(":method"), "GET");
    REQUIRE_EQ(peer.get_header(":path"), "/a?x=1");
    REQUIRE_EQ(peer.get_header(":authority"), "example.com");
    REQUIRE_EQ(peer.get_header("x-empty"), "");
    REQUIRE_EQ(peer.get_header("x-spaced"), "  value: tail ");
    REQUIRE_EQ(peer.get_header("cookie"), "a=1");
    REQUIRE_EQ(peer.header.size(), std::size_t{6});
}

TEST_CASE(request_cors_origin_before_host_is_finalized)
{
    auto &config = http::getserversysconfig();
    config.sitehostinfos.clear();
    config.sitehostinfos.emplace_back();
    auto &site = config.sitehostinfos.back();
    site.cors_origin_allowed.insert("http://example.com");

    auto peer = std::make_shared<http::httppeer>();
    http::httpparse parser;
    parser.peer = peer;
    peer->httpv = 1;
    peer->begin_request_headers();
    peer->cors_origin_process("http://example.com"); // host 未定 → 挂起
    peer->header.insert_or_assign("origin", "http://example.com");
    peer->header.insert_or_assign("host", "example.com");

    // Host 头解析完成后由 getheaderhost() 补判挂起的 CORS
    parser.getheaderhost("example.com");

    REQUIRE_EQ(peer->send_header["Access-Control-Allow-Origin"], "http://example.com");
    REQUIRE_EQ(peer->send_header["Vary"], "Origin");
}

TEST_CASE(request_headers_clear_and_reuse)
{
    http::httppeer peer;
    peer.begin_request_headers();
    peer.header.insert_or_assign("x-old", std::string(4096, 'o'));
    REQUIRE_EQ(peer.header.size(), std::size_t{1});

    peer.clear();
    REQUIRE(peer.header.empty());
    REQUIRE(peer.pathinfos.empty());

    // Rebuild after clear(): the new request's headers replace the old ones.
    peer.begin_request_headers();
    peer.header.insert_or_assign("x-new", "new-value");
    REQUIRE_EQ(peer.get_header("x-new"), "new-value");
    REQUIRE(peer.get_header("x-old").empty());
    REQUIRE_EQ(peer.header.size(), std::size_t{1});

    std::string urlpath;
    REQUIRE(http::build_urlpath("/new/path", urlpath, peer.pathinfos));
    REQUIRE_EQ(urlpath, "/new/path");
    require_path_views(urlpath, peer.pathinfos);
}

TEST_CASE(urlpath_decode_normalize_and_views)
{
    require_urlpath("/a/%41%7e/%2e/b//c/", "/a/A~/b/c");
    require_urlpath("/a/%2e%2e/b", "/b");
    require_urlpath("/%2E/%2e%2e/keep", "/keep");
    require_urlpath("a//b/./c", "/a/b/c");
    require_urlpath("", "/");
    require_urlpath("/", "/");
    require_urlpath("/a+b/%2B", "/a+b/+");
    require_urlpath("/bad%ZZ/%/%2", "/bad%ZZ/%/%2");
    require_urlpath("/a/../../b", "/b");
}

TEST_CASE(urlpath_rejects_unsafe_segments)
{
    const std::vector<std::string> unsafe = {
        "/%00", "/%2F", "/%2f", "/%5C", "/%5c", "/%0A", "/%0a", "/%7F", "/%7f"};
    for (const auto &raw : unsafe)
    {
        std::string urlpath = "unchanged";
        std::vector<std::string_view> pathinfos;
        REQUIRE(!http::build_urlpath(raw, urlpath, pathinfos));
    }

    for (unsigned char c = 0; c < 0x20; ++c)
    {
        std::string raw = "/safe";
        raw.push_back(static_cast<char>(c));
        raw += "/tail";
        std::string urlpath;
        std::vector<std::string_view> pathinfos;
        REQUIRE(!http::build_urlpath(raw, urlpath, pathinfos));
    }
    for (unsigned char c : {0x5c, 0x7f})
    {
        std::string raw = "/safe";
        raw.push_back(static_cast<char>(c));
        raw += "/tail";
        std::string urlpath;
        std::vector<std::string_view> pathinfos;
        REQUIRE(!http::build_urlpath(raw, urlpath, pathinfos));
    }

    std::string urlpath;
    std::vector<std::string_view> pathinfos;
    REQUIRE(!http::build_urlpath("/" + std::string(256, 'x'), urlpath, pathinfos));

    // The limit is measured in decoded bytes; 255 remains valid.
    REQUIRE(http::build_urlpath("/" + std::string(255, 'x'), urlpath, pathinfos));
    REQUIRE_EQ(urlpath.size(), std::size_t{256});
    REQUIRE_EQ(pathinfos.size(), std::size_t{1});
    REQUIRE_EQ(pathinfos[0].size(), std::size_t{255});
    require_path_views(urlpath, pathinfos);
}

TEST_CASE(urlpath_deep_parent_segments_do_not_escape_root)
{
    require_urlpath("/../../../../etc/passwd", "/etc/passwd");
    require_urlpath("/a/b/../../../../../../safe", "/safe");
    require_urlpath("/%2e%2e/%2e%2e/%2e%2e/root", "/root");
}

TEST_CASE(request_headers_many_appends_keep_values)
{
    http::httppeer peer;
    constexpr std::size_t count = 2048;
    peer.begin_request_headers();
    for (std::size_t i = 0; i < count; ++i)
    {
        peer.header.insert_or_assign("x-header-" + std::to_string(i), "value-" + std::to_string(i));
    }
    peer.header.insert_or_assign("cookie", "bulk=1");

    REQUIRE_EQ(peer.header.size(), count + 1);
    REQUIRE_EQ(peer.get_header("cookie"), "bulk=1");
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto name = "x-header-" + std::to_string(i);
        REQUIRE_EQ(peer.get_header(name), "value-" + std::to_string(i));
    }
}

TEST_CASE(querystring_view_tracks_url_and_clear_invalidates_it)
{
    http::httppeer peer;
    peer.url = "/a/%75ser/../info?x=%41&empty=";
    peer.querystring = std::string_view(peer.url).substr(peer.url.find('?') + 1);

    REQUIRE_EQ(peer.querystring, "x=%41&empty=");
    REQUIRE(points_into(peer.querystring, peer.url));
    REQUIRE_EQ(peer.querystring.data(), peer.url.data() + peer.url.find('?') + 1);

    peer.clear();
    REQUIRE(peer.querystring.empty());
    REQUIRE(peer.querystring.data() == nullptr);
    REQUIRE(peer.url.empty());

    peer.url = "/next";
    REQUIRE(peer.querystring.empty());
}

TEST_CASE(rpc_query_view_tracks_owned_url_across_request_line_chunks)
{
    auto peer = std::make_shared<http::httppeer>();
    http::rpc_parse parser;
    parser.peer = peer;

    const std::string first  = "rpc /a/%75se";
    const std::string second = "r/../info?x=%41&empty=\n";
    parser.process(reinterpret_cast<const unsigned char *>(first.data()), first.size());
    REQUIRE(!parser.iserror);
    parser.process_append(reinterpret_cast<const unsigned char *>(second.data()), second.size());

    REQUIRE(!parser.iserror);
    REQUIRE_EQ(peer->url, "/a/%75ser/../info?x=%41&empty=");
    REQUIRE_EQ(peer->urlpath, "/a/info");
    REQUIRE_EQ(peer->querystring, "x=%41&empty=");
    REQUIRE(points_into(peer->querystring, peer->url));
    REQUIRE_EQ(peer->querystring.data(), peer->url.data() + peer->url.find('?') + 1);
    REQUIRE_EQ(peer->get["x"].to_string(), "%41");
    require_path_views(peer->urlpath, peer->pathinfos);

    parser.reset();
    parser.peer = peer;
    const std::string no_query = "rpc /next\n";
    parser.process(reinterpret_cast<const unsigned char *>(no_query.data()), no_query.size());
    REQUIRE(!parser.iserror);
    REQUIRE_EQ(peer->url, "/next");
    REQUIRE(peer->querystring.empty());
}

TEST_CASE(http1_request_line_merges_url_copy_and_query_decode)
{
    auto peer = std::make_shared<http::httppeer>();
    http::httpparse parser;
    parser.setpeer(peer);

    parser.methodprocess("GET /a/%75ser/../info?a===&b==c=d&x=%3D&plus=a+b&raw=%2 HTTP/1.1");

    REQUIRE_EQ(parser.error, 0U);
    REQUIRE_EQ(peer->url, "/a/%75ser/../info?a===&b==c=d&x=%3D&plus=a+b&raw=%2");
    REQUIRE_EQ(peer->urlpath, "/a/info");
    REQUIRE_EQ(peer->querystring, "a===&b==c=d&x=%3D&plus=a+b&raw=%2");
    REQUIRE(points_into(peer->querystring, peer->url));
    require_path_views(peer->urlpath, peer->pathinfos);
    REQUIRE_EQ(peer->get["a"].to_string(), "==");
    REQUIRE_EQ(peer->get["b"].to_string(), "=c=d");
    REQUIRE_EQ(peer->get["x"].to_string(), "=");
    REQUIRE_EQ(peer->get["plus"].to_string(), "a b");
    REQUIRE_EQ(peer->get["raw"].to_string(), "%2");
}

TEST_CASE(http1_request_line_query_separators_and_legacy_percent_decode)
{
    auto peer = std::make_shared<http::httppeer>();
    http::httpparse parser;
    parser.setpeer(peer);

    parser.methodprocess("GET /q?&&a=1&&b&c=&=ignored&letter=%AZ&invalid=%GG HTTP/1.1");

    REQUIRE_EQ(parser.error, 0U);
    REQUIRE_EQ(peer->get["a"].to_string(), "1");
    REQUIRE_EQ(peer->get["b"].to_string(), "");
    REQUIRE_EQ(peer->get["c"].to_string(), "");
    const std::string letter = peer->get["letter"].to_string();
    const std::string invalid = peer->get["invalid"].to_string();
    REQUIRE_EQ(letter, http::url_decode("%AZ", 3));
    REQUIRE_EQ(invalid, http::url_decode("%GG", 3));
}

TEST_CASE(http1_request_line_percent_decode_does_not_cross_token_boundaries)
{
    auto peer = std::make_shared<http::httppeer>();
    http::httpparse parser;
    parser.setpeer(peer);

    parser.methodprocess("GET /q?a%&b=1&c%=x&d=%&e=%A&f%==x&g%A=x HTTP/1.1");

    REQUIRE_EQ(parser.error, 0U);
    REQUIRE_EQ(peer->url, "/q?a%&b=1&c%=x&d=%&e=%A&f%==x&g%A=x");
    REQUIRE_EQ(peer->get["a%"].to_string(), "");
    REQUIRE_EQ(peer->get["b"].to_string(), "1");
    REQUIRE_EQ(peer->get["c%"].to_string(), "x");
    REQUIRE_EQ(peer->get["d"].to_string(), "%");
    REQUIRE_EQ(peer->get["e"].to_string(), "%A");
    REQUIRE_EQ(peer->get["f%"].to_string(), "=x");
    REQUIRE_EQ(peer->get["g%A"].to_string(), "x");
}

TEST_CASE(http1_request_line_checks_controls_only_where_needed)
{
    {
        auto peer = std::make_shared<http::httppeer>();
        http::httpparse parser;
        parser.setpeer(peer);
        parser.methodprocess("PATCH /a HTTP/1.1");
        REQUIRE(parser.method_unknown);
        REQUIRE_EQ(parser.error, 0U);
    }
    {
        auto peer = std::make_shared<http::httppeer>();
        http::httpparse parser;
        parser.setpeer(peer);
        parser.methodprocess("PATCH /a\t HTTP/1.1");
        REQUIRE(parser.method_unknown);
        REQUIRE_EQ(parser.error, 40059U);
    }
    for (unsigned char c : {0x00, 0x09, 0x0a, 0x1f, 0x7f})
    {
        auto peer = std::make_shared<http::httppeer>();
        http::httpparse parser;
        parser.setpeer(peer);
        peer->url      = "/stale";
        peer->urlpath  = "/stale";
        peer->querystring = "stale=1";
        peer->pathinfos.push_back("stale");
        std::string line = "GET /a";
        line.push_back(static_cast<char>(c));
        line += " HTTP/1.1";
        parser.methodprocess(line);
        REQUIRE_EQ(parser.error, 40059U);
        REQUIRE(peer->url.empty());
        REQUIRE(peer->urlpath.empty());
        REQUIRE(peer->querystring.empty());
        REQUIRE(peer->querystring.data() == nullptr);
        REQUIRE(peer->pathinfos.empty());
    }
    {
        auto peer = std::make_shared<http::httppeer>();
        http::httpparse parser;
        parser.setpeer(peer);
        parser.methodprocess("GET /caf\xc3\xa9?q=\xe4\xb8\xad HTTP/1.1");
        REQUIRE_EQ(parser.error, 0U);
        REQUIRE_EQ(peer->url, "/caf\xc3\xa9?q=\xe4\xb8\xad");
        REQUIRE_EQ(peer->urlpath, "/caf\xc3\xa9");
        REQUIRE_EQ(peer->get["q"].to_string(), "\xe4\xb8\xad");
    }
}

TEST_CASE(http1_request_line_errors_clear_url_views)
{
    const std::string key(73, 'k');
    const std::vector<std::pair<std::string, unsigned int>> cases = {
        {"GET /caf\t HTTP/1.1", 40059U},
        {"GET /caf\t?q=1 HTTP/1.1", 40059U},
        {"GET /caf?q=\x01 HTTP/1.1", 40059U},
        {"GET /caf?q=%\x7f HTTP/1.1", 40059U},
        {"GET /%2F HTTP/1.1", 40095U},
        {"GET /q?" + key + " HTTP/1.1", 40070U}};
    for (const auto &[line, expected_error] : cases)
    {
        auto peer = std::make_shared<http::httppeer>();
        http::httpparse parser;
        parser.setpeer(peer);
        peer->url         = "/stale";
        peer->urlpath     = "/stale";
        peer->querystring = "stale=1";
        peer->pathinfos.push_back("stale");
        parser.methodprocess(line);
        REQUIRE_EQ(parser.error, expected_error);
        REQUIRE(peer->url.empty());
        REQUIRE(peer->urlpath.empty());
        REQUIRE(peer->querystring.empty());
        REQUIRE(peer->querystring.data() == nullptr);
        REQUIRE(peer->pathinfos.empty());
    }
}

TEST_CASE(http1_request_line_preserves_long_key_error_codes)
{
    const std::string key(73, 'k');
    const std::vector<std::pair<std::string, unsigned int>> cases = {
        {"GET /q?" + key + "&next=1 HTTP/1.1", 40067},
        {"GET /q?" + key + "=v HTTP/1.1", 40068},
        {"GET /q?a=1&" + key + " HTTP/1.1", 40069},
        {"GET /q?" + key + " HTTP/1.1", 40070}};
    for (const auto &[line, expected_error] : cases)
    {
        auto peer = std::make_shared<http::httppeer>();
        http::httpparse parser;
        parser.setpeer(peer);
        parser.methodprocess(line);
        REQUIRE_EQ(parser.error, expected_error);
    }
    {
        auto peer = std::make_shared<http::httppeer>();
        http::httpparse parser;
        parser.setpeer(peer);
        parser.methodprocess("GET /%2F?" + key + "=v HTTP/1.1");
        REQUIRE_EQ(parser.error, 40095U);
    }
    {
        auto peer = std::make_shared<http::httppeer>();
        http::httpparse parser;
        parser.setpeer(peer);
        parser.methodprocess("GET /q?" + key + "&\t HTTP/1.1");
        REQUIRE_EQ(parser.error, 40059U);
    }
}

TEST_CASE(http1_header_line_single_pass_validation)
{
    struct HeaderCase
    {
        std::string line;
        unsigned int error;
    };

    const std::string name72(72, 'A');
    const std::string name73(73, 'A');
    const std::vector<HeaderCase> cases = {
        {"X-Test: value", 0},
        {"X-Test: a:b", 0},
        {name72 + ": value", 0},
        {"Bad Name: value", 40003},
        {"X-Test: a\tb", 40003},
        {"X-Test:\tvalue", 40003},
        {": value", 40003},
        {"NoColon", 40003},
        {name73 + ": value", 40004},
        {name73 + ": a\tb", 40004},
        {"Bad Name" + std::string(65, 'A') + ": value", 40004},
    };

    for (const auto &item : cases)
    {
        auto peer = std::make_shared<http::httppeer>();
        http::httpparse parser;
        parser.setpeer(peer);
        parser.isfinish_url = true;
        parser.process_header_line(item.line);
        REQUIRE_EQ(parser.error, item.error);
    }
}

TEST_CASE(http1_response_date_is_generated_once_per_header)
{
    http::httppeer peer;
    auto count_date = [](const std::string &header)
    {
        std::size_t count = 0;
        for (std::size_t pos = 0; (pos = header.find("\r\nDate: ", pos)) != std::string::npos; pos += 7)
        {
            ++count;
        }
        return count;
    };

    const std::string first = peer.make_http1_header();
    REQUIRE_EQ(count_date(first), std::size_t{1});
    REQUIRE(peer.send_header.empty());

    const std::string second = peer.make_http1_header();
    REQUIRE_EQ(count_date(second), std::size_t{1});
    REQUIRE(peer.send_header.empty());
}

TEST_CASE(http1_whole_header_block_in_one_packet_parses_every_line)
{
    auto peer = std::make_shared<http::httppeer>();
    http::httpparse parser;
    parser.setpeer(peer);

    // \r\n\r\n 的前半就是最后一条头行的终止符，历史上单包快路径按 hdr_end 收敛，
    // 整条 Cookie: b=2 连同 has_host 这类判据一起被丢掉，readoffset 也不前进。
    const std::string raw =
        "GET /a HTTP/1.1\r\nHost: example.com\r\nAccept: */*\r\nCookie: a=1\r\nCookie: b=2\r\n\r\n";
    parser.process(reinterpret_cast<const unsigned char *>(raw.data()), raw.size());

    REQUIRE_EQ(parser.error, 0u);
    REQUIRE(parser.isfinish_header);
    REQUIRE_EQ(peer->urlpath, "/a");
    REQUIRE_EQ(peer->host, "example.com");
    REQUIRE_EQ(peer->get_header("accept"), "*/*");
    REQUIRE_EQ(peer->get_header("cookie"), "a=1; b=2");
    REQUIRE_EQ(peer->cookie["a"], "1");
    REQUIRE_EQ(peer->cookie["b"], "2");
}

TEST_CASE(http1_header_block_split_across_packets_matches_single_packet)
{
    auto peer = std::make_shared<http::httppeer>();
    http::httpparse parser;
    parser.setpeer(peer);

    const std::string raw =
        "GET /a HTTP/1.1\r\nHost: example.com\r\nAccept: */*\r\nCookie: a=1\r\nCookie: b=2\r\n\r\n";
    const std::size_t cut = raw.find("Accept");
    parser.process(reinterpret_cast<const unsigned char *>(raw.data()), static_cast<unsigned int>(cut));
    REQUIRE_EQ(parser.error, 0u);
    REQUIRE(!parser.isfinish_header);

    parser.process(reinterpret_cast<const unsigned char *>(raw.data() + cut),
                   static_cast<unsigned int>(raw.size() - cut));
    REQUIRE_EQ(parser.error, 0u);
    REQUIRE(parser.isfinish_header);
    REQUIRE_EQ(peer->host, "example.com");
    REQUIRE_EQ(peer->get_header("accept"), "*/*");
    REQUIRE_EQ(peer->get_header("cookie"), "a=1; b=2");
}

TEST_CASE(http1_bare_lf_and_lone_cr_in_header_block_are_rejected)
{
    for (const std::string &raw : {std::string("GET / HTTP/1.1\r\nA\n: b\r\n\r\n"),
                                   std::string("GET / HTTP/1.1\r\nA: b\r\r\n\r\n")})
    {
        auto peer = std::make_shared<http::httppeer>();
        http::httpparse parser;
        parser.setpeer(peer);
        parser.process(reinterpret_cast<const unsigned char *>(raw.data()),
                       static_cast<unsigned int>(raw.size()));
        REQUIRE(parser.error > 0u);
        REQUIRE(!parser.isfinish_header);
    }
}

TEST_MAIN()
