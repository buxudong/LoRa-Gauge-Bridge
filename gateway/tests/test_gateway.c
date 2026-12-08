#include "gateway.h"
#include "e22_config.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t clock;
    uint32_t query_times[GATEWAY_REPORT_NODE_COUNT];
    uint32_t report_time;
    unsigned query_count;
    unsigned report_count;
    unsigned receive_at;
    unsigned receive_end;
    unsigned gap_before;
    uint32_t simulated_tx_ms;
    uint8_t queries[GATEWAY_REPORT_NODE_COUNT][6];
    uint8_t receive_bytes[64];
    uint8_t report[92];
    bool all_timeout;
} TestBus;

static const uint8_t sample1[] = {0, 25, 0, 50, 0, 1};
static const uint8_t sample3[] = {0x13, 0x88, 0x13, 0x87, 1, 0};
static const uint8_t sample4[] = {0, 0, 0, 0, 1, 1};

static void queue_reply(TestBus *bus, unsigned node, uint16_t seq,
                        const uint8_t sample[6])
{
    assert(bus->receive_end + 9 <= sizeof bus->receive_bytes);
    bus->receive_bytes[bus->receive_end++] = (uint8_t)node;
    bus->receive_bytes[bus->receive_end++] = (uint8_t)(seq >> 8);
    bus->receive_bytes[bus->receive_end++] = (uint8_t)seq;
    memcpy(bus->receive_bytes + bus->receive_end, sample, 6);
    bus->receive_end += 6;
}

static void send_query(void *context, const uint8_t data[6])
{
    TestBus *bus = context;
    unsigned i = bus->query_count++;
    uint16_t seq = (uint16_t)((data[4] << 8) | data[5]);
    static const uint8_t invalid_sample[] = {0xFF, 0xFF, 0, 0, 0, 1};
    assert(i < GATEWAY_NODE_COUNT);
    bus->query_times[i] = bus->clock;
    memcpy(bus->queries[i], data, 6);
    bus->clock += bus->simulated_tx_ms;
    if (bus->all_timeout) {
        return;
    }
    if (i == 0) {
        queue_reply(bus, 1, (uint16_t)(seq - 1), sample1);
        queue_reply(bus, 2, seq, sample4); /* Node 2 was not queried yet. */
        queue_reply(bus, 1, seq, invalid_sample);
        bus->receive_bytes[bus->receive_end++] = 0xAA; /* Noise before a good reply. */
        queue_reply(bus, 1, seq, sample1);
    } else if (i == 2) {
        bus->receive_at = bus->receive_end = 0;
        queue_reply(bus, 1, seq, sample4); /* Duplicate cannot overwrite node 1. */
#if GATEWAY_INTER_NODE_GAP_MS == 0
        queue_reply(bus, 2, seq, sample1);
#endif
        queue_reply(bus, 3, seq, sample3);
#if GATEWAY_INTER_NODE_GAP_MS > 0
        queue_reply(bus, 2, seq, sample1); /* Arrives in the inter-node gap. */
#endif
    } else if (i >= 3) {
        bus->receive_at = bus->receive_end = 0;
        if (i == 9) {
            queue_reply(bus, 9, seq, sample1); /* The first sample from node 9 wins. */
        }
        if (i == 3) {
            /* At 1200 baud an intra-reply pause of 26 ms stays within the
             * four-character cutoff. It exceeded the old fixed 25 ms. */
            bus->gap_before = 3;
        } else {
            bus->gap_before = 0;
        }
        queue_reply(bus, i + 1, seq, sample4);
    }
}

static void send_report(void *context, const uint8_t data[92])
{
    TestBus *bus = context;
    bus->report_time = bus->clock;
    memcpy(bus->report, data, 92);
    ++bus->report_count;
    bus->clock += 8;
}

static GatewayRx receive(void *context, uint8_t *byte, uint32_t *received_ms)
{
    TestBus *bus = context;
    if (bus->receive_at == bus->receive_end) {
        return GATEWAY_RX_EMPTY;
    }
    if (bus->gap_before != 0 && bus->receive_at == bus->gap_before) {
        bus->clock += 26;
    }
    *byte = bus->receive_bytes[bus->receive_at++];
    *received_ms = bus->clock;
    return GATEWAY_RX_BYTE;
}

static uint32_t millis(void *context)
{
    return ((TestBus *)context)->clock;
}

static void idle(void *context)
{
    ++((TestBus *)context)->clock;
}

/* Compare against the unreflected polynomial with bit order reversed. */
static uint16_t crc_reversed(const uint8_t *data, unsigned count)
{
    uint16_t crc = 0xFFFF;
    for (unsigned i = 0; i < count; ++i) {
        for (unsigned bit = 0; bit < 8; ++bit) {
            bool differs = ((crc >> 15) ^ (data[i] >> bit)) & 1;
            crc = (uint16_t)(crc << 1);
            if (differs) {
                crc ^= 0x8005;
            }
        }
    }
    return crc;
}

static void assert_report(const uint8_t report[92], uint16_t seq,
                          uint16_t elapsed_tenths)
{
    const uint8_t expected_header[] = {
        0xAA, 0x55, 0x00, 0x56, (uint8_t)(seq >> 8), (uint8_t)seq,
        0, 0, 0, 0, (uint8_t)(elapsed_tenths >> 8), (uint8_t)elapsed_tenths
    };
    assert(memcmp(report, expected_header, sizeof expected_header) == 0);
    uint16_t expected_crc = crc_reversed(report + 2, 88);
    for (unsigned bit = 0; bit < 16; ++bit) {
        assert(((report[90 + bit / 8] >> (bit % 8)) & 1) ==
               ((expected_crc >> (15 - bit)) & 1));
    }
}

static void test_round(bool all_timeout)
{
    TestBus bus = {0};
    Gateway gateway = {
        .sequence = 0xFFFF,
        .channel = 0x29,
        .radio_baud = 1200,
        .node_count = GATEWAY_NODE_COUNT,
        .inter_node_gap_ms = GATEWAY_INTER_NODE_GAP_MS
    };
    GatewayIo io = { &bus, millis, send_query, receive, send_report, idle };
    bus.clock = UINT32_MAX - 50;
    bus.all_timeout = all_timeout;
    bus.simulated_tx_ms = 7;
    gateway_run_round(&gateway, &io);
    assert(gateway.sequence == 0 && bus.query_count == GATEWAY_NODE_COUNT && bus.report_count == 1);
    for (unsigned i = 0; i < GATEWAY_NODE_COUNT; ++i) {
        const uint8_t query[] = {0, (uint8_t)(i + 1), 0x29, 1, 0, 0};
        assert(memcmp(bus.queries[i], query, sizeof query) == 0);
    }
    const uint32_t gaps = (GATEWAY_NODE_COUNT - 1) * GATEWAY_INTER_NODE_GAP_MS;
    /* Design timeout (1000 ms) plus the simulated query transmission time. */
    const uint32_t timed_out_query_ms = bus.simulated_tx_ms + 1000;
    uint32_t expected_ms;
    if (all_timeout) {
        for (unsigned i = 1; i < GATEWAY_NODE_COUNT; ++i) {
            assert(bus.query_times[i] - bus.query_times[i - 1] == timed_out_query_ms + GATEWAY_INTER_NODE_GAP_MS);
        }
        expected_ms = timed_out_query_ms * GATEWAY_NODE_COUNT + gaps;
    } else {
        assert(bus.query_times[1] - bus.query_times[0] == 7 + GATEWAY_INTER_NODE_GAP_MS);
        assert(bus.query_times[2] - bus.query_times[1] == timed_out_query_ms + GATEWAY_INTER_NODE_GAP_MS);
        assert(bus.query_times[3] - bus.query_times[2] == 7 + GATEWAY_INTER_NODE_GAP_MS);
        expected_ms = bus.simulated_tx_ms * (GATEWAY_NODE_COUNT - 1) + timed_out_query_ms + 26 + gaps;
        assert(memcmp(bus.report + 12, sample1, 6) == 0);
        assert(memcmp(bus.report + 18, sample1, 6) == 0);
        assert(memcmp(bus.report + 24, sample3, 6) == 0);
        for (unsigned node = 4; node <= GATEWAY_NODE_COUNT; ++node) {
            assert(memcmp(bus.report + 12 + (node - 1) * 6, sample4, 6) == 0);
        }
    }
    assert(bus.report_time - bus.query_times[0] == expected_ms);
    assert_report(bus.report, 0, (uint16_t)(expected_ms / 100));
    for (unsigned i = all_timeout ? 12 : 12 + GATEWAY_NODE_COUNT * 6; i < 90; ++i) {
        assert(bus.report[i] == 0xFF);
    }
    /* The round interval includes the time spent transmitting the report. */
    assert(bus.clock - bus.report_time == 1000);
}

static void test_duration_saturation(void)
{
    TestBus bus = {0};
    Gateway gateway = {
        .channel = 0x29,
        .radio_baud = 9600,
        .node_count = GATEWAY_NODE_COUNT,
        .inter_node_gap_ms = GATEWAY_INTER_NODE_GAP_MS
    };
    GatewayIo io = { &bus, millis, send_query, receive, send_report, idle };
    bus.all_timeout = true;
    bus.simulated_tx_ms = (UINT16_MAX + 1u) * 100u;
    gateway_run_round(&gateway, &io);
    assert_report(bus.report, 1, UINT16_MAX);
}

static void test_module_settings(void)
{
    uint8_t registers[] = {0xC1, 0, 7, 0, 0, 3, 0xCA, 0, 0x29, 0x40};
    E22Config config;
    assert(e22_decode_config(registers, &config) == E22_CONFIG_OK);
    assert(config.address == 0 && config.channel == 0x29);
    assert(config.baud == 57600 && config.parity == E22_PARITY_ODD);

    registers[6] = 0x72;
    assert(e22_decode_config(registers, &config) == E22_CONFIG_OK);
    assert(config.baud == 9600 && config.parity == E22_PARITY_EVEN);
    registers[9] = 0;
    assert(e22_decode_config(registers, &config) == E22_CONFIG_RADIO_MODE);
    registers[9] = 0xC0;
    assert(e22_decode_config(registers, &config) == E22_CONFIG_RADIO_MODE);
    registers[9] = 0x60;
    assert(e22_decode_config(registers, &config) == E22_CONFIG_RADIO_MODE);
    registers[9] = 0x40;
    static const uint16_t invalid_addresses[] = {1, 4, 5, 0x1234, 0xFFFE, 0xFFFF};
    for (unsigned i = 0; i < sizeof invalid_addresses / sizeof invalid_addresses[0]; ++i) {
        registers[3] = (uint8_t)(invalid_addresses[i] >> 8);
        registers[4] = (uint8_t)invalid_addresses[i];
        assert(e22_decode_config(registers, &config) == E22_CONFIG_ADDRESS);
    }
    registers[2] = 6;
    assert(e22_decode_config(registers, &config) == E22_CONFIG_RESPONSE);
}

int main(void)
{
    test_module_settings();
    test_round(false);
    test_round(true);
    test_duration_saturation();
    puts("Gateway configuration and polling tests passed.");
    return 0;
}
