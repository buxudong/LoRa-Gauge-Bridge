#include "e22_config.h"

E22ConfigResult e22_decode_config(const uint8_t reply[E22_CONFIG_REPLY_SIZE],
                                  E22Config *config)
{
    enum {
        REG_ADDH = 3,
        REG_ADDL = 4,
        REG_UART = 6,
        REG_CHANNEL = 8,
        REG_OPTIONS = 9,
        MAX_CHANNEL = 83, /* E22-400T22D (410.125 MHz + 1 MHz per channel) */
        RELAY_ENABLED = 0x20,
        FIXED_TRANSMISSION = 0x40,
        APPEND_RX_RSSI = 0x80
    };
    static const uint32_t rates[] = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};
    static const E22Parity parity[] = {
        E22_PARITY_NONE, E22_PARITY_ODD, E22_PARITY_EVEN, E22_PARITY_NONE
    };

    if (reply[0] != 0xC1 || reply[1] != 0 || reply[2] != E22_CONFIG_REGISTER_COUNT) {
        return E22_CONFIG_RESPONSE;
    }
    const uint8_t mode_mask = RELAY_ENABLED | FIXED_TRANSMISSION | APPEND_RX_RSSI;
    if ((reply[REG_OPTIONS] & mode_mask) != FIXED_TRANSMISSION) {
        return E22_CONFIG_RADIO_MODE;
    }
    const uint16_t address = (uint16_t)(((uint16_t)reply[REG_ADDH] << 8) | reply[REG_ADDL]);
    if (address != 0x0000) {
        return E22_CONFIG_ADDRESS;
    }
    if (reply[REG_CHANNEL] > MAX_CHANNEL) {
        return E22_CONFIG_CHANNEL;
    }

    config->address = address;
    config->channel = reply[REG_CHANNEL];
    config->baud = rates[reply[REG_UART] >> 5];
    config->parity = parity[(reply[REG_UART] >> 3) & 3];
    return E22_CONFIG_OK;
}
