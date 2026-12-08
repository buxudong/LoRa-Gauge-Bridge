#ifndef GATEWAY_H
#define GATEWAY_H

#include <stdbool.h>
#include <stdint.h>

#define GATEWAY_REPORT_NODE_COUNT 13u

#ifndef GATEWAY_NODE_COUNT
#define GATEWAY_NODE_COUNT GATEWAY_REPORT_NODE_COUNT
#endif
#if GATEWAY_NODE_COUNT < 1 || GATEWAY_NODE_COUNT > GATEWAY_REPORT_NODE_COUNT
#error GATEWAY_NODE_COUNT must be between 1 and 13
#endif

#ifndef GATEWAY_INTER_NODE_GAP_MS
#define GATEWAY_INTER_NODE_GAP_MS 20u
#endif
#if GATEWAY_INTER_NODE_GAP_MS < 0 || GATEWAY_INTER_NODE_GAP_MS > 60000
#error GATEWAY_INTER_NODE_GAP_MS must be between 0 and 60000
#endif

enum {
    GATEWAY_QUERY_SIZE = 6,
    GATEWAY_REPORT_SIZE = 92
};

typedef enum {
    GATEWAY_RX_EMPTY,
    GATEWAY_RX_BYTE,
    GATEWAY_RX_LOST
} GatewayRx;

typedef struct {
    void *context;
    uint32_t (*millis)(void *context);
    void (*send_query)(void *context, const uint8_t data[GATEWAY_QUERY_SIZE]);
    GatewayRx (*receive)(void *context, uint8_t *byte, uint32_t *received_ms);
    void (*send_report)(void *context, const uint8_t data[GATEWAY_REPORT_SIZE]);
    void (*idle)(void *context);
} GatewayIo;

typedef struct {
    uint16_t sequence;
    uint8_t channel;
    uint32_t radio_baud;
    uint8_t node_count;
    uint16_t inter_node_gap_ms;
} Gateway;

void gateway_run_round(Gateway *gateway, const GatewayIo *io);

#endif
