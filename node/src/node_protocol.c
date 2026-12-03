#include "node_protocol.h"

NodeConfigResult node_parse_config(const uint8_t *reply, size_t length,
                                   NodeRadioConfig *config)
{
    static const uint32_t baud_rates[] = {
        1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200
    };
    uint16_t address;
    uint8_t parity;

    if (length != E22_CONFIG_REPLY_SIZE ||
        reply[0] != 0xC1 || reply[1] != 0x00 || reply[2] != E22_CONFIG_REGISTER_COUNT)
        return NODE_CONFIG_BAD_REPLY;

    address = ((uint16_t)reply[3] << 8) | reply[4];
    if (address < 1 || address > 13)
        return NODE_CONFIG_BAD_ADDRESS;
    if (reply[8] > 83)
        return NODE_CONFIG_BAD_CHANNEL;
    /* REG3: fixed transmission on, received RSSI suffix and relay off. */
    if ((reply[9] & 0xE0) != 0x40)
        return NODE_CONFIG_BAD_MODE;

    parity = (reply[6] >> 3) & 3u;
    config->address = address;
    config->channel = reply[8];
    config->baud = baud_rates[reply[6] >> 5];
    config->parity = parity == 3 ? 0 : parity;
    return NODE_CONFIG_OK;
}

bool node_is_query(const uint8_t *query, size_t length)
{
    return length == NODE_QUERY_SIZE && query[0] == 0x01;
}

uint32_t node_query_gap_ms(uint32_t baud)
{
    /* Three 11-bit characters plus one tick for timestamp quantization. */
    const uint32_t gap = (33000u + baud - 1u) / baud + 1u;
    return gap < 5u ? 5u : gap;
}

bool node_query_finish(NodeQueryReceiver *receiver, uint32_t now, uint32_t gap,
                       uint8_t query[NODE_QUERY_SIZE])
{
    bool valid;
    if (receiver->length == 0 || now - receiver->last_ms < gap)
        return false;

    valid = node_is_query(receiver->bytes, receiver->length);
    receiver->length = 0;
    if (valid) {
        for (size_t i = 0; i < NODE_QUERY_SIZE; ++i)
            query[i] = receiver->bytes[i];
    }
    return valid;
}

bool node_query_feed(NodeQueryReceiver *receiver, uint32_t now, uint32_t gap,
                     uint16_t byte, uint8_t query[NODE_QUERY_SIZE])
{
    const bool ready = node_query_finish(receiver, now, gap, query);
    receiver->last_ms = now;
    if (byte == NODE_RX_INVALID_BYTE || receiver->length >= NODE_QUERY_SIZE)
        receiver->length = NODE_QUERY_SIZE + 1;
    else
        receiver->bytes[receiver->length++] = (uint8_t)byte;
    return ready;
}

static uint16_t scale_adc(uint16_t raw)
{
    if (raw > 4095u)
        raw = 4095u;
    return (uint16_t)(((uint32_t)raw * 5000u + 2047u) / 4095u);
}

void node_make_reply(const NodeRadioConfig *config,
                     const uint8_t query[NODE_QUERY_SIZE],
                     uint16_t adc1, uint16_t adc2, bool di1, bool di2,
                     uint8_t reply[NODE_REPLY_SIZE])
{
    const uint16_t value1 = scale_adc(adc1);
    const uint16_t value2 = scale_adc(adc2);

    reply[0] = 0x00;  /* Gateway address, high byte. */
    reply[1] = 0x00;
    reply[2] = config->channel;
    reply[3] = (uint8_t)config->address;
    reply[4] = query[1];
    reply[5] = query[2];
    reply[6] = (uint8_t)(value1 >> 8);
    reply[7] = (uint8_t)value1;
    reply[8] = (uint8_t)(value2 >> 8);
    reply[9] = (uint8_t)value2;
    reply[10] = di1;
    reply[11] = di2;
}
