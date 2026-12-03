#ifndef E22_CONFIG_H
#define E22_CONFIG_H

#include <stdint.h>

enum { E22_CONFIG_REGISTER_COUNT = 7, E22_CONFIG_REPLY_SIZE = 3 + E22_CONFIG_REGISTER_COUNT };

typedef enum {
    E22_CONFIG_OK,
    E22_CONFIG_RESPONSE,
    E22_CONFIG_RADIO_MODE,
    E22_CONFIG_ADDRESS,
    E22_CONFIG_CHANNEL
} E22ConfigResult;

typedef enum {
    E22_PARITY_NONE,
    E22_PARITY_ODD,
    E22_PARITY_EVEN
} E22Parity;

typedef struct {
    uint16_t address;
    uint8_t channel;
    uint32_t baud;
    E22Parity parity;
} E22Config;

E22ConfigResult e22_decode_config(const uint8_t reply[E22_CONFIG_REPLY_SIZE],
                                  E22Config *config);

#endif
