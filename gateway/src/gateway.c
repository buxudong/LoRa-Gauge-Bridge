#include "gateway.h"

#include <string.h>

enum {
    NODE_TIMEOUT_MS = 1000,
    ROUND_INTERVAL_MS = 1000,
    MIN_REPLY_BYTE_GAP_MS = 25,
    REPLY_GAP_CHARACTERS = 4,
    MAX_UART_BITS_PER_CHAR = 11, /* Start, eight data, optional parity, stop. */
    QUERY_COMMAND = 0x01,
    REPLY_SIZE = 9,
    SAMPLE_SIZE = 6,
    REPORT_NODE_OFFSET = 12,
    REPORT_CRC_OFFSET = REPORT_NODE_OFFSET + GATEWAY_REPORT_NODE_COUNT * SAMPLE_SIZE,
    REPORT_PAYLOAD_SIZE = REPORT_CRC_OFFSET - 4
};

typedef struct {
    uint8_t bytes[REPLY_SIZE];
    uint8_t count;
    uint32_t last_byte_ms;
    uint32_t byte_gap_ms;
} ReplyParser;

typedef struct {
    ReplyParser parser;
    uint16_t sequence;
    uint16_t received_nodes;
    uint8_t *samples;
} RoundReplies;

static void put_be16(uint8_t *dest, uint16_t value)
{
    dest[0] = (uint8_t)(value >> 8);
    dest[1] = (uint8_t)value;
}

static uint16_t get_be16(const uint8_t *src)
{
    return (uint16_t)(((uint16_t)src[0] << 8) | src[1]);
}

static uint16_t crc16_modbus(const uint8_t *data, unsigned size)
{
    uint16_t crc = 0xFFFF;
    for (unsigned i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            const uint16_t polynomial = (crc & 1) ? 0xA001 : 0;
            crc = (uint16_t)((crc >> 1) ^ polynomial);
        }
    }
    return crc;
}

static uint8_t parse_reply(ReplyParser *parser, uint8_t byte, uint32_t received_ms,
                           uint8_t last_queried, uint16_t sequence)
{
    if (received_ms - parser->last_byte_ms >= parser->byte_gap_ms) {
        parser->count = 0;
    }
    parser->last_byte_ms = received_ms;
    if (parser->count == 0 && (byte == 0 || byte > GATEWAY_REPORT_NODE_COUNT)) {
        return 0;
    }
    parser->bytes[parser->count++] = byte;
    if (parser->count < REPLY_SIZE) {
        return 0;
    }

    /* Once aligned, consume the whole reply even when its contents are invalid. */
    parser->count = 0;
    const uint8_t *reply = parser->bytes;
    const uint8_t node = reply[0];
    if (node <= last_queried && get_be16(reply + 1) == sequence &&
        get_be16(reply + 3) <= 5000 && get_be16(reply + 5) <= 5000 &&
        reply[7] <= 1 && reply[8] <= 1) {
        return node;
    }

    return 0;
}

static uint32_t reply_byte_gap_ms(uint32_t baud)
{
    if (baud == 0) {
        return MIN_REPLY_BYTE_GAP_MS;
    }
    const uint32_t wire_time = REPLY_GAP_CHARACTERS * MAX_UART_BITS_PER_CHAR * 1000u;
    const uint32_t gap = (wire_time + baud - 1) / baud;
    return gap > MIN_REPLY_BYTE_GAP_MS ? gap : MIN_REPLY_BYTE_GAP_MS;
}

static void collect_replies(const GatewayIo *io, RoundReplies *round, uint8_t target,
                            uint32_t duration_ms, bool stop_on_target)
{
    const uint32_t start = io->millis(io->context);
    while (io->millis(io->context) - start < duration_ms) {
        uint8_t byte;
        uint32_t received_ms;
        GatewayRx status = io->receive(io->context, &byte, &received_ms);
        if (status == GATEWAY_RX_EMPTY) {
            io->idle(io->context);
            continue;
        }
        if (status == GATEWAY_RX_LOST) {
            round->parser.count = 0;
            continue;
        }
        const uint8_t node = parse_reply(&round->parser, byte, received_ms, target,
                                         round->sequence);
        if (node == 0) {
            continue;
        }
        const uint16_t bit = (uint16_t)(1u << (node - 1));
        if ((round->received_nodes & bit) == 0) {
            memcpy(round->samples + (node - 1) * SAMPLE_SIZE,
                   round->parser.bytes + 3, SAMPLE_SIZE);
            round->received_nodes |= bit;
        }
        if (stop_on_target && node == target) {
            return;
        }
    }
}

void gateway_run_round(Gateway *gateway, const GatewayIo *io)
{
    uint8_t frame[GATEWAY_REPORT_SIZE] = {0xAA, 0x55};
    uint8_t query[GATEWAY_QUERY_SIZE] = {0, 0, gateway->channel, QUERY_COMMAND, 0, 0};
    RoundReplies round = {0};
    uint8_t node_count = gateway->node_count;
    uint16_t inter_node_gap_ms = gateway->inter_node_gap_ms;
    if (node_count == 0 || node_count > GATEWAY_REPORT_NODE_COUNT) {
        node_count = GATEWAY_REPORT_NODE_COUNT;
    }
    if (inter_node_gap_ms > 60000u) {
        inter_node_gap_ms = 60000u;
    }
    round.sequence = ++gateway->sequence;
    round.samples = frame + REPORT_NODE_OFFSET;
    round.parser.byte_gap_ms = reply_byte_gap_ms(gateway->radio_baud);
    put_be16(query + 4, round.sequence);
    memset(round.samples, 0xFF, GATEWAY_REPORT_NODE_COUNT * SAMPLE_SIZE);

    const uint32_t round_start = io->millis(io->context);
    for (uint8_t target = 1; target <= node_count; ++target) {
        /* The overview assigns each node's E22 address from its node ID. */
        put_be16(query, target);
        io->send_query(io->context, query);
        collect_replies(io, &round, target, NODE_TIMEOUT_MS, true);
        if (target < node_count && inter_node_gap_ms > 0) {
            collect_replies(io, &round, target, inter_node_gap_ms, false);
        }
    }
    const uint32_t round_end = io->millis(io->context);

    put_be16(frame + 2, REPORT_PAYLOAD_SIZE);
    put_be16(frame + 4, round.sequence);
    /* Bytes 6 through 9 carry the default Unix timestamp, zero. */
    const uint32_t elapsed_tenths = (round_end - round_start) / 100;
    put_be16(frame + 10, elapsed_tenths > UINT16_MAX ? UINT16_MAX : (uint16_t)elapsed_tenths);
    const uint16_t crc = crc16_modbus(frame + 2, REPORT_CRC_OFFSET - 2);
    frame[REPORT_CRC_OFFSET] = (uint8_t)crc;
    frame[REPORT_CRC_OFFSET + 1] = (uint8_t)(crc >> 8);
    io->send_report(io->context, frame);

    while (io->millis(io->context) - round_end < ROUND_INTERVAL_MS) {
        uint8_t discarded;
        uint32_t received_ms;
        if (io->receive(io->context, &discarded, &received_ms) == GATEWAY_RX_EMPTY) {
            io->idle(io->context);
        }
    }
}
