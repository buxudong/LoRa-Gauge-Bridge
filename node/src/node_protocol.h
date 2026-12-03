#ifndef NODE_PROTOCOL_H
#define NODE_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    E22_CONFIG_REGISTER_COUNT = 7,
    E22_CONFIG_REPLY_SIZE = 3 + E22_CONFIG_REGISTER_COUNT,
    NODE_QUERY_SIZE = 3,
    NODE_REPLY_SIZE = 12,
    NODE_RX_INVALID_BYTE = 0x100
};

typedef struct {
    uint32_t last_ms;
    uint8_t bytes[NODE_QUERY_SIZE];
    uint8_t length;
} NodeQueryReceiver;

typedef enum {
    NODE_CONFIG_OK,
    NODE_CONFIG_BAD_REPLY,
    NODE_CONFIG_BAD_ADDRESS,
    NODE_CONFIG_BAD_CHANNEL,
    NODE_CONFIG_BAD_MODE
} NodeConfigResult;

typedef struct {
    uint16_t address;
    uint8_t channel;
    uint32_t baud;
    uint8_t parity;
} NodeRadioConfig;

NodeConfigResult node_parse_config(const uint8_t *reply, size_t length,
                                   NodeRadioConfig *config);
bool node_is_query(const uint8_t *query, size_t length);
uint32_t node_query_gap_ms(uint32_t baud);
bool node_query_finish(NodeQueryReceiver *receiver, uint32_t now, uint32_t gap,
                       uint8_t query[NODE_QUERY_SIZE]);
bool node_query_feed(NodeQueryReceiver *receiver, uint32_t now, uint32_t gap,
                     uint16_t byte, uint8_t query[NODE_QUERY_SIZE]);
void node_make_reply(const NodeRadioConfig *config,
                     const uint8_t query[NODE_QUERY_SIZE],
                     uint16_t adc1, uint16_t adc2, bool di1, bool di2,
                     uint8_t reply[NODE_REPLY_SIZE]);

#endif
