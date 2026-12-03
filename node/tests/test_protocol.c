#include "node_protocol.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_read_tool_settings(void)
{
    uint8_t reply[] = {0xC1, 0x00, 0x07, 0x00, 0x04, 0x12, 0x8A,
                       0x03, 0x2B, 0x40};
    NodeRadioConfig config;

    assert(node_parse_config(reply, sizeof reply, &config) == NODE_CONFIG_OK);
    assert(config.address == 4 && config.channel == 0x2B);
    assert(config.baud == 19200 && config.parity == 1);
    reply[4] = 13;
    reply[6] = 0x72;
    reply[8] = 0;
    assert(node_parse_config(reply, sizeof reply, &config) == NODE_CONFIG_OK);
    assert(config.address == 13 && config.channel == 0);
    assert(config.baud == 9600 && config.parity == 2);
    reply[6] = 0xFA;
    assert(node_parse_config(reply, sizeof reply, &config) == NODE_CONFIG_OK);
    assert(config.baud == 115200 && config.parity == 0);
}

static void test_reject_invalid_settings(void)
{
    uint8_t reply[] = {0xC1, 0x00, 0x07, 0x00, 0x01, 0x00, 0x62,
                       0x03, 0x17, 0x40};
    NodeRadioConfig config;

    assert(node_parse_config(reply, sizeof reply - 1, &config) == NODE_CONFIG_BAD_REPLY);
    reply[2] = 8;
    assert(node_parse_config(reply, sizeof reply, &config) == NODE_CONFIG_BAD_REPLY);
    reply[2] = 7;
    reply[3] = 1;
    assert(node_parse_config(reply, sizeof reply, &config) == NODE_CONFIG_BAD_ADDRESS);
    reply[3] = 0;
    reply[4] = 0;
    assert(node_parse_config(reply, sizeof reply, &config) == NODE_CONFIG_BAD_ADDRESS);
    reply[4] = 14;
    assert(node_parse_config(reply, sizeof reply, &config) == NODE_CONFIG_BAD_ADDRESS);
    reply[4] = 1;
    reply[8] = 84;
    assert(node_parse_config(reply, sizeof reply, &config) == NODE_CONFIG_BAD_CHANNEL);
    reply[8] = 83;
    reply[9] = 0x00;
    assert(node_parse_config(reply, sizeof reply, &config) == NODE_CONFIG_BAD_MODE);
    reply[9] = 0xC0;
    assert(node_parse_config(reply, sizeof reply, &config) == NODE_CONFIG_BAD_MODE);
    reply[9] = 0x60;
    assert(node_parse_config(reply, sizeof reply, &config) == NODE_CONFIG_BAD_MODE);
    reply[9] = 0x50;
    assert(node_parse_config(reply, sizeof reply, &config) == NODE_CONFIG_OK);
}

static void test_query_and_wire_reply(void)
{
    const NodeRadioConfig config = {7, 0x28, 9600, 0};
    uint8_t query[] = {0x01, 0xFF, 0x01, 0x42};
    uint8_t reply[NODE_REPLY_SIZE];
    const uint8_t expected[] = {0x00, 0x00, 0x28, 0x07, 0xFF, 0x01,
                                0x00, 0x00, 0x13, 0x88, 0x01, 0x00};
    const uint8_t next[] = {0x00, 0x00, 0x28, 0x07, 0x00, 0x00,
                            0x09, 0xC5, 0x09, 0xC3, 0x00, 0x01};

    assert(node_is_query(query, 3));
    assert(!node_is_query(query, 2));
    assert(!node_is_query(query, 4));
    node_make_reply(&config, query, 0, 4095, true, false, reply);
    assert(memcmp(reply, expected, sizeof expected) == 0);
    query[1] = query[2] = 0;
    node_make_reply(&config, query, 2048, 2047, false, true, reply);
    assert(memcmp(reply, next, sizeof next) == 0);
    query[0] = 2;
    assert(!node_is_query(query, 3));
}

static void test_changed_settings_change_wire_address_and_channel(void)
{
    const uint8_t settings[] = {0xC1, 0x00, 0x07, 0x00, 0x0D, 0x00, 0x62,
                                0x03, 0x53, 0x40};
    const uint8_t query[] = {0x01, 0xFF, 0xFF};
    const uint8_t expected[] = {0x00, 0x00, 0x53, 0x0D, 0xFF, 0xFF,
                                0x13, 0x88, 0x00, 0x00, 0x01, 0x01};
    uint8_t reply[NODE_REPLY_SIZE];
    NodeRadioConfig config;

    assert(node_parse_config(settings, sizeof settings, &config) == NODE_CONFIG_OK);
    node_make_reply(&config, query, 4095, 0, true, true, reply);
    assert(memcmp(reply, expected, sizeof expected) == 0);
}

static void test_out_of_range_adc_saturates(void)
{
    const NodeRadioConfig config = {1, 1, 9600, 0};
    const uint8_t query[] = {0x01, 0, 0};
    uint8_t reply[NODE_REPLY_SIZE];

    node_make_reply(&config, query, 4096, UINT16_MAX, false, false, reply);
    assert(reply[6] == 0x13 && reply[7] == 0x88);
    assert(reply[8] == 0x13 && reply[9] == 0x88);
}

static void test_query_accepts_spacing_and_tick_wrap(void)
{
    NodeQueryReceiver receiver = {0};
    uint8_t query[NODE_QUERY_SIZE];
    const uint32_t gap = node_query_gap_ms(115200);

    assert(gap == 5);
    assert(node_query_gap_ms(1200) == 29);
    assert(!node_query_feed(&receiver, UINT32_MAX - 3, gap, 0x01, query));
    assert(!node_query_feed(&receiver, UINT32_MAX, gap, 0x12, query));
    assert(!node_query_feed(&receiver, 2, gap, 0x34, query));
    assert(!node_query_finish(&receiver, 6, gap, query));
    assert(node_query_finish(&receiver, 7, gap, query));
    assert(query[0] == 1 && query[1] == 0x12 && query[2] == 0x34);
    assert(!node_query_finish(&receiver, 8, gap, query));
}

static void test_query_recovers_after_partial_extra_or_bad_bytes(void)
{
    NodeQueryReceiver receiver = {0};
    uint8_t query[NODE_QUERY_SIZE];
    const uint32_t gap = 5;

    assert(!node_query_feed(&receiver, 1, gap, 0x01, query));
    assert(!node_query_feed(&receiver, 10, gap, 0x01, query));
    assert(!node_query_feed(&receiver, 11, gap, 0x12, query));
    assert(!node_query_feed(&receiver, 12, gap, 0x34, query));
    assert(!node_query_feed(&receiver, 13, gap, 0x56, query));
    assert(!node_query_finish(&receiver, 18, gap, query));
    assert(!node_query_feed(&receiver, 20, gap, 0x01, query));
    assert(!node_query_feed(&receiver, 21, gap, NODE_RX_INVALID_BYTE, query));
    assert(!node_query_feed(&receiver, 22, gap, 0x01, query));
    assert(!node_query_feed(&receiver, 23, gap, 0x12, query));
    assert(!node_query_feed(&receiver, 24, gap, 0x34, query));
    assert(!node_query_finish(&receiver, 29, gap, query));
    assert(!node_query_feed(&receiver, 30, gap, 0x01, query));
    assert(!node_query_feed(&receiver, 31, gap, 0xAB, query));
    assert(!node_query_feed(&receiver, 32, gap, 0xCD, query));
    assert(node_query_feed(&receiver, 38, gap, 0x01, query));
    assert(query[0] == 1 && query[1] == 0xAB && query[2] == 0xCD);
    assert(!node_query_feed(&receiver, 39, gap, 0xEF, query));
    assert(!node_query_feed(&receiver, 40, gap, 0x05, query));
    assert(node_query_finish(&receiver, 45, gap, query));
    assert(query[0] == 1 && query[1] == 0xEF && query[2] == 0x05);
}

int main(void)
{
    test_read_tool_settings();
    test_reject_invalid_settings();
    test_query_and_wire_reply();
    test_changed_settings_change_wire_address_and_channel();
    test_out_of_range_adc_saturates();
    test_query_accepts_spacing_and_tick_wrap();
    test_query_recovers_after_partial_extra_or_bad_bytes();
    puts("7 node protocol tests passed");
    return 0;
}
