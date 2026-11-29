#include "test_framework.hpp"
#include "ws_parser.h"

#include <string>
#include <utility>

namespace
{
using http::ws::opcode;
using http::ws::ws_parser;

std::string close_payload(unsigned short code)
{
    return {static_cast<char>((code >> 8) & 0xFF), static_cast<char>(code & 0xFF)};
}

std::string client_frame(opcode op, std::string_view payload, bool fin = true)
{
    std::string frame;
    frame.push_back(static_cast<char>((fin ? 0x80 : 0x00) | static_cast<unsigned char>(op)));
    frame.push_back(static_cast<char>(0x80 | payload.size()));
    const unsigned char mask[4] = {0x12, 0x34, 0x56, 0x78};
    frame.append(reinterpret_cast<const char *>(mask), sizeof(mask));
    for (size_t i = 0; i < payload.size(); ++i)
    {
        frame.push_back(static_cast<char>(static_cast<unsigned char>(payload[i]) ^ mask[i & 3]));
    }
    return frame;
}

bool feed(ws_parser &parser, std::string_view bytes)
{
    return parser.feed(reinterpret_cast<const unsigned char *>(bytes.data()), bytes.size());
}
} // namespace

TEST_CASE(websocket_close_rejects_invalid_status_codes)
{
    const unsigned short invalid[] = {0, 999, 1004, 1005, 1006, 1015, 1016, 1100, 2000, 2999, 5000};
    for (unsigned short code : invalid)
    {
        ws_parser parser;
        std::string frame = client_frame(opcode::close, close_payload(code));
        REQUIRE(!feed(parser, frame));
        REQUIRE(parser.error());
        REQUIRE_EQ(parser.error_code(), 1002);
        REQUIRE(!parser.has_control());
    }
}

TEST_CASE(websocket_close_accepts_valid_status_codes)
{
    const unsigned short valid[] = {1000, 1001, 1002, 1003, 1007, 1008, 1009, 1010, 1011,
                                    1012, 1013, 1014, 3000, 4999};
    for (unsigned short code : valid)
    {
        ws_parser parser;
        std::string frame = client_frame(opcode::close, close_payload(code));
        REQUIRE(feed(parser, frame));
        REQUIRE(!parser.error());
        REQUIRE(parser.close_received());
        if (!parser.has_control())
        {
            REQUIRE(false);
            continue;
        }
        auto event = parser.pop_control();
        REQUIRE(event.op == opcode::close);
        REQUIRE_EQ(event.payload, close_payload(code));
    }
}

TEST_CASE(websocket_close_validates_payload_length_and_reason_utf8)
{
    {
        ws_parser parser;
        REQUIRE(!feed(parser, client_frame(opcode::close, "x")));
        REQUIRE_EQ(parser.error_code(), 1002);
    }
    {
        ws_parser parser;
        std::string reason = close_payload(1000);
        reason.append("\xC0\xAF");
        REQUIRE(!feed(parser, client_frame(opcode::close, reason)));
        REQUIRE_EQ(parser.error_code(), 1007);
    }
    {
        ws_parser parser;
        std::string reason = close_payload(1000);
        reason.append("bye");
        REQUIRE(feed(parser, client_frame(opcode::close, reason)));
        REQUIRE(parser.has_control());
        if (parser.has_control())
        {
            REQUIRE_EQ(parser.pop_control().payload, reason);
        }
    }
}

TEST_CASE(websocket_close_ignores_text_after_close_in_same_batch)
{
    ws_parser parser;
    std::string bytes = client_frame(opcode::text, "before");
    bytes += client_frame(opcode::close, close_payload(1000));
    bytes += client_frame(opcode::text, "after");
    REQUIRE(feed(parser, bytes));
    REQUIRE(parser.close_received());
    REQUIRE(!parser.error());
    REQUIRE(!parser.next_is_control());
    REQUIRE(parser.has_message());
    if (parser.has_message())
    {
        REQUIRE_EQ(parser.pop_message().value, "before");
    }
    REQUIRE(parser.next_is_control());
    REQUIRE(parser.has_control());
    if (parser.has_control())
    {
        auto event = parser.pop_control();
        REQUIRE(event.op == opcode::close);
        REQUIRE_EQ(event.payload, close_payload(1000));
    }
    REQUIRE(!parser.has_message());
    REQUIRE(!parser.has_control());
    REQUIRE(feed(parser, client_frame(opcode::text, "later")));
    REQUIRE(!parser.has_message());
}

TEST_CASE(websocket_close_ignores_continuation_after_close)
{
    {
        ws_parser parser;
        std::string first  = client_frame(opcode::text, "fragment", false);
        std::string close  = client_frame(opcode::close, close_payload(1000));
        std::string bytes  = first + close;
        bytes += client_frame(opcode::continuation, "after", false);
        bytes += client_frame(opcode::continuation, "close");
        REQUIRE(feed(parser, bytes));
        REQUIRE(parser.close_received());
        REQUIRE(!parser.error());
        REQUIRE(!parser.has_message());
        REQUIRE(parser.has_control());
        if (parser.has_control())
        {
            auto event = parser.pop_control();
            REQUIRE(event.op == opcode::close);
            REQUIRE_EQ(event.payload, close_payload(1000));
        }
    }
    {
        ws_parser parser;
        std::string first = client_frame(opcode::text, "fragment", false);
        std::string close = client_frame(opcode::close, close_payload(1000));
        REQUIRE(feed(parser, first));
        REQUIRE(feed(parser, close));
        REQUIRE(parser.close_received());
        REQUIRE(!parser.error());
        REQUIRE(!parser.has_message());
        REQUIRE(feed(parser, client_frame(opcode::continuation, "after", false)));
        REQUIRE(feed(parser, client_frame(opcode::continuation, "close")));
        REQUIRE(!parser.error());
        REQUIRE(!parser.has_message());
        REQUIRE(parser.has_control());
        if (parser.has_control())
        {
            auto event = parser.pop_control();
            REQUIRE(event.op == opcode::close);
            REQUIRE_EQ(event.payload, close_payload(1000));
        }
    }
}

TEST_CASE(websocket_events_preserve_interleaved_order)
{
    ws_parser parser;
    std::string bytes = client_frame(opcode::text, "first");
    bytes += client_frame(opcode::ping, "ping");
    bytes += client_frame(opcode::text, "second");
    REQUIRE(feed(parser, bytes));
    REQUIRE(!parser.next_is_control());
    if (parser.has_message())
    {
        auto message = parser.pop_message();
        REQUIRE_EQ(message.value, "first");
        REQUIRE_EQ(message.seqid, 0u);
    }
    REQUIRE(parser.next_is_control());
    if (parser.has_control())
    {
        auto event = parser.pop_control();
        REQUIRE(event.op == opcode::ping);
        REQUIRE_EQ(event.order, 1u);
    }
    REQUIRE(!parser.next_is_control());
    if (parser.has_message())
    {
        auto message = parser.pop_message();
        REQUIRE_EQ(message.value, "second");
        REQUIRE_EQ(message.seqid, 2u);
    }
}

TEST_CASE(websocket_close_reset_reopens_parser)
{
    ws_parser parser;
    REQUIRE(feed(parser, client_frame(opcode::close, {})));
    REQUIRE(parser.close_received());
    parser.reset();
    REQUIRE(!parser.close_received());
    REQUIRE(feed(parser, client_frame(opcode::text, "new connection")));
    REQUIRE(parser.has_message());
    if (parser.has_message())
    {
        REQUIRE_EQ(parser.pop_message().value, "new connection");
    }
}

TEST_MAIN()
