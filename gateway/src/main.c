#include "e22_config.h"
#include "gateway.h"

#if defined(STM32G031xx)
#include "board_stm32g031.h"
#else
#include "board_stm32f103.h"
#endif

#if defined(__CC_ARM)
#pragma import(__use_no_semihosting)
#elif defined(__ARMCC_VERSION)
__asm(".global __use_no_semihosting\n");
#endif

#if defined(__ARMCC_VERSION)
void _sys_exit(int status)
{
    (void)status;
    NVIC_SystemReset();
    for (;;) {
    }
}
#endif

enum {
    PC_BAUD = 115200,
    CONFIG_BAUD = 9600,
    KEY_SETTLE_MS = 20,
    MODE_SETTLE_MS = 100,
    CONFIG_TIMEOUT_MS = 1000,
    CONFIG_RETRY_MS = 500,
    RX_CAPACITY = 64,
    WATCHDOG_SERVICE_MS = 100
};

typedef struct {
    uint8_t byte;
    uint32_t received_ms;
} ReceivedByte;

typedef struct {
    uint8_t bytes[RX_CAPACITY];
    uint8_t head;
    uint8_t tail;
} BridgeQueue;

static volatile uint32_t uptime_ms;
static uint32_t watchdog_last_service;
static volatile ReceivedByte radio_rx[RX_CAPACITY];
static volatile uint8_t radio_head;
static volatile uint8_t radio_tail;
static volatile bool radio_rx_lost;
/* Retained for inspection via SWD while the status LED indicates failure. */
static volatile E22ConfigResult module_status = E22_CONFIG_RESPONSE;

static void watchdog_service(uint32_t now)
{
    if (now - watchdog_last_service >= WATCHDOG_SERVICE_MS) {
        board_watchdog_reload();
        watchdog_last_service = now;
    }
}

void SysTick_Handler(void)
{
    ++uptime_ms;
}

void USART2_IRQHandler(void)
{
    uint8_t byte;
    const GatewayRx status = board_uart_read(USART2, &byte);
    if (status == GATEWAY_RX_LOST) {
        radio_rx_lost = true;
        return;
    }
    if (status == GATEWAY_RX_EMPTY) {
        return;
    }

    const uint8_t next = (uint8_t)((radio_head + 1u) % RX_CAPACITY);
    if (next == radio_tail) {
        radio_rx_lost = true;
        return;
    }
    radio_rx[radio_head].byte = byte;
    radio_rx[radio_head].received_ms = uptime_ms;
    radio_head = next;
}

static uint32_t millis(void *context)
{
    (void)context;
    const uint32_t now = uptime_ms;
    watchdog_service(now);
    return now;
}

static void idle(void *context)
{
    (void)context;
    /* An IRQ pending under PRIMASK wakes WFI, then runs when unmasked. */
    __disable_irq();
    if (radio_head == radio_tail && !radio_rx_lost) {
        __DSB();
        __WFI();
    }
    __enable_irq();
}

static void delay_ms(uint32_t duration)
{
    const uint32_t start = uptime_ms;
    while (uptime_ms - start < duration) {
        watchdog_service(uptime_ms);
        __WFI();
    }
}

static void uart_write(USART_TypeDef *uart, const uint8_t *data, unsigned length)
{
    for (unsigned i = 0; i < length; ++i) {
        while (!board_uart_tx_ready(uart)) {
        }
        board_uart_send(uart, data[i]);
    }
    while (!board_uart_tx_complete(uart)) {
    }
}

static void bridge_transfer(USART_TypeDef *from, USART_TypeDef *to, BridgeQueue *queue)
{
    if (queue->head != queue->tail && board_uart_tx_ready(to)) {
        board_uart_send(to, queue->bytes[queue->tail]);
        queue->tail = (uint8_t)((queue->tail + 1u) % RX_CAPACITY);
    }

    uint8_t byte;
    if (board_uart_read(from, &byte) == GATEWAY_RX_BYTE) {
        const uint8_t next = (uint8_t)((queue->head + 1u) % RX_CAPACITY);
        if (next != queue->tail) {
            queue->bytes[queue->head] = byte;
            queue->head = next;
        }
    }
}

static void config_bridge(void)
{
    BridgeQueue to_radio = {0};
    BridgeQueue to_pc = {0};
    board_uart_init(USART1, CONFIG_BAUD, E22_PARITY_NONE, true);
    delay_ms(MODE_SETTLE_MS);
    for (;;) {
        bridge_transfer(USART1, USART2, &to_radio);
        bridge_transfer(USART2, USART1, &to_pc);
        watchdog_service(uptime_ms);
    }
}

static E22ConfigResult read_saved_settings(E22Config *config)
{
    static const uint8_t request[] = {0xC1, 0x00, E22_CONFIG_REGISTER_COUNT};
    uint8_t response[E22_CONFIG_REPLY_SIZE];
    unsigned count = 0;

    /* Discard any residual register reply from the previous boot attempt. */
    board_uart_discard(USART2);
    uart_write(USART2, request, sizeof request);
    const uint32_t start = uptime_ms;
    while (count < sizeof response && uptime_ms - start < CONFIG_TIMEOUT_MS) {
        watchdog_service(uptime_ms);
        uint8_t byte;
        const GatewayRx status = board_uart_read(USART2, &byte);
        if (status == GATEWAY_RX_LOST) {
            return E22_CONFIG_RESPONSE;
        }
        if (status == GATEWAY_RX_BYTE) {
            response[count++] = byte;
        }
    }
    return count == sizeof response ? e22_decode_config(response, config)
                                    : E22_CONFIG_RESPONSE;
}

static void start_radio(E22Config *config)
{
    bool led_on = false;
    delay_ms(MODE_SETTLE_MS);
    while ((module_status = read_saved_settings(config)) != E22_CONFIG_OK) {
        led_on = !led_on;
        board_set_led(led_on);
        delay_ms(CONFIG_RETRY_MS);
    }

    board_uart_init(USART2, config->baud, config->parity, true);
    board_radio_mode(false);
    delay_ms(MODE_SETTLE_MS); /* This board does not route E22 AUX to the MCU. */
    board_uart_discard(USART2);
    board_enable_radio_irq();
    board_set_led(true);
}

static GatewayRx receive(void *context, uint8_t *byte, uint32_t *received_ms)
{
    (void)context;
    GatewayRx status = GATEWAY_RX_EMPTY;
    __disable_irq();
    if (radio_rx_lost) {
        radio_tail = radio_head;
        radio_rx_lost = false;
        status = GATEWAY_RX_LOST;
    } else if (radio_tail != radio_head) {
        *byte = radio_rx[radio_tail].byte;
        *received_ms = radio_rx[radio_tail].received_ms;
        radio_tail = (uint8_t)((radio_tail + 1u) % RX_CAPACITY);
        status = GATEWAY_RX_BYTE;
    }
    __enable_irq();
    return status;
}

static void send_query(void *context, const uint8_t data[GATEWAY_QUERY_SIZE])
{
    (void)context;
    uart_write(USART2, data, GATEWAY_QUERY_SIZE);
}

static void send_report(void *context, const uint8_t data[GATEWAY_REPORT_SIZE])
{
    (void)context;
    uart_write(USART1, data, GATEWAY_REPORT_SIZE);
}

int main(void)
{
    static const GatewayIo io = {0, millis, send_query, receive, send_report, idle};
    E22Config radio_config;
    Gateway gateway = {0};

    SystemCoreClockUpdate();
    if (SysTick_Config(SystemCoreClock / 1000) != 0) {
        for (;;) {
        }
    }
    board_watchdog_init();
    watchdog_last_service = uptime_ms;
    board_init();
    board_uart_init(USART2, CONFIG_BAUD, E22_PARITY_NONE, true);
    delay_ms(KEY_SETTLE_MS);
    if (board_config_key_pressed()) {
        config_bridge();
    }
    board_uart_init(USART1, PC_BAUD, E22_PARITY_NONE, false);
    start_radio(&radio_config);
    gateway.channel = radio_config.channel;
    gateway.radio_baud = radio_config.baud;
    gateway.node_count = GATEWAY_NODE_COUNT;
    gateway.inter_node_gap_ms = GATEWAY_INTER_NODE_GAP_MS;

    for (;;) {
        gateway_run_round(&gateway, &io);
    }
}
