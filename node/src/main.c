#include "stm32g0xx.h"
#include "stm32g0xx_ll_adc.h"
#include "stm32g0xx_ll_bus.h"
#include "stm32g0xx_ll_gpio.h"
#include "stm32g0xx_ll_iwdg.h"
#include "stm32g0xx_ll_usart.h"
#include "node_protocol.h"

#if defined(__ARMCOMPILER_VERSION)
__asm(".global __use_no_semihosting");

void _sys_exit(int status)
{
    (void)status;
    NVIC_SystemReset();
    for (;;) { }
}
#endif

#define E22_M0 LL_GPIO_PIN_6  /* PA6, via R1. */
#define E22_M1 LL_GPIO_PIN_1  /* PA1, via R2. */
#define CONFIG_KEY LL_GPIO_PIN_0
#define STATUS_LED LL_GPIO_PIN_15  /* PC15, LED1, active low. */
#define DI1 LL_GPIO_PIN_11  /* PA11, P1-8; also J2-5. */
#define DI2 LL_GPIO_PIN_12  /* PA12, P1-9; also J2-6. */
#define UART_ERRORS (USART_ISR_PE | USART_ISR_FE | USART_ISR_NE | USART_ISR_ORE)
#define UART_CLEAR_ERRORS (USART_ICR_PECF | USART_ICR_FECF | USART_ICR_NECF | USART_ICR_ORECF)

enum {
    CONFIG_BAUD = 9600,
    MODE_SETTLE_MS = 100,
    COLD_START_MS = 300,
    CONFIG_TIMEOUT_MS = 1000,
    CONFIG_RETRY_MS = 500,
    RADIO_RX_CAPACITY = 32,
    BRIDGE_RX_CAPACITY = 64,
    BRIDGE_WATCHDOG_MS = 100,
    ADC_AVERAGE_SAMPLES = 4
};

typedef struct {
    uint32_t at_ms;
    uint16_t byte;
} RadioByte;

typedef enum { RX_EMPTY, RX_BYTE, RX_OVERFLOW } RadioRx;

typedef struct {
    uint8_t bytes[BRIDGE_RX_CAPACITY];
    uint8_t head;
    uint8_t tail;
} BridgeQueue;

static volatile uint32_t milliseconds;
static volatile RadioByte radio_rx[RADIO_RX_CAPACITY];
static volatile uint8_t radio_head;
static volatile uint8_t radio_tail;
static volatile bool radio_overflow;
static volatile uint32_t radio_last_ms;

void SysTick_Handler(void)
{
    ++milliseconds;
}

void USART2_IRQHandler(void)
{
    const uint32_t status = USART2->ISR;
    if (status & (USART_ISR_RXNE_RXFNE | UART_ERRORS)) {
        const bool has_byte = (status & USART_ISR_RXNE_RXFNE) != 0;
        const uint16_t byte = has_byte ? LL_USART_ReceiveData8(USART2) : NODE_RX_INVALID_BYTE;
        const uint8_t head = radio_head;
        const uint8_t next = (uint8_t)((head + 1u) % RADIO_RX_CAPACITY);
        /* G0 uses ICR to clear errors independently of the receive data. */
        USART2->ICR = status & UART_ERRORS;
        radio_last_ms = milliseconds;
        if (next == radio_tail) {
            radio_overflow = true;
            return;
        }
        /* ORE can interrupt with RXNE clear. Record loss even in that case. */
        radio_rx[head].byte = (status & UART_ERRORS) ? NODE_RX_INVALID_BYTE : byte;
        radio_rx[head].at_ms = radio_last_ms;
        radio_head = next;
    }
}

static RadioRx radio_pop(RadioByte *received)
{
    RadioRx result = RX_EMPTY;
    __disable_irq();
    if (radio_overflow) {
        radio_tail = radio_head;
        radio_overflow = false;
        received->at_ms = radio_last_ms;
        received->byte = NODE_RX_INVALID_BYTE;
        result = RX_OVERFLOW;
    } else if (radio_tail != radio_head) {
        received->at_ms = radio_rx[radio_tail].at_ms;
        received->byte = radio_rx[radio_tail].byte;
        radio_tail = (uint8_t)((radio_tail + 1u) % RADIO_RX_CAPACITY);
        result = RX_BYTE;
    } else {
        received->at_ms = milliseconds;
    }
    __enable_irq();
    return result;
}

static void radio_rx_enable(void)
{
    /* Discard only during setup, with USART2 interrupts disabled. */
    LL_USART_RequestRxDataFlush(USART2);
    USART2->ICR = UART_CLEAR_ERRORS | USART_ICR_IDLECF;
    radio_tail = radio_head;
    radio_overflow = false;
    NVIC_ClearPendingIRQ(USART2_IRQn);
    LL_USART_EnableIT_RXNE(USART2);
    LL_USART_EnableIT_ERROR(USART2);
    LL_USART_EnableIT_PE(USART2);
    NVIC_EnableIRQ(USART2_IRQn);
}

static inline void wait_for_event(void)
{
#ifndef NODE_USB_TRACE
    __WFI();
#else
    /* Keep SWD memory access available for reconnecting during bench testing. */
    __NOP();
#endif
}

static void delay_ms(uint32_t duration)
{
    const uint32_t start = milliseconds;
    while (milliseconds - start < duration)
        wait_for_event();
}

static void gpio_uart(GPIO_TypeDef *port, uint32_t tx, uint32_t rx, uint32_t af,
                      uint32_t rx_pull)
{
    LL_GPIO_SetAFPin_0_7(port, tx, af);
    LL_GPIO_SetAFPin_0_7(port, rx, af);
    LL_GPIO_SetPinPull(port, rx, rx_pull);
    LL_GPIO_SetPinMode(port, tx, LL_GPIO_MODE_ALTERNATE);
    LL_GPIO_SetPinMode(port, rx, LL_GPIO_MODE_ALTERNATE);
}

static void uart_init(USART_TypeDef *uart, uint32_t baud, uint8_t parity)
{
    if (uart == USART1) {
        LL_APB2_GRP1_ForceReset(LL_APB2_GRP1_PERIPH_USART1);
        LL_APB2_GRP1_ReleaseReset(LL_APB2_GRP1_PERIPH_USART1);
    } else {
        LL_APB1_GRP1_ForceReset(LL_APB1_GRP1_PERIPH_USART2);
        LL_APB1_GRP1_ReleaseReset(LL_APB1_GRP1_PERIPH_USART2);
    }

    LL_USART_ConfigCharacter(uart, parity ? LL_USART_DATAWIDTH_9B : LL_USART_DATAWIDTH_8B,
                            parity == 1 ? LL_USART_PARITY_ODD :
                            parity == 2 ? LL_USART_PARITY_EVEN : LL_USART_PARITY_NONE,
                            LL_USART_STOPBITS_1);
    LL_USART_SetTransferDirection(uart, LL_USART_DIRECTION_TX_RX);
    LL_USART_SetBaudRate(uart, SystemCoreClock, LL_USART_PRESCALER_DIV1,
                        LL_USART_OVERSAMPLING_16, baud);
    LL_USART_Enable(uart);
    while (!LL_USART_IsActiveFlag_TEACK(uart) || !LL_USART_IsActiveFlag_REACK(uart)) { }
}

static void uart_write(USART_TypeDef *uart, const uint8_t *bytes, size_t length)
{
    while (length-- != 0) {
        while (!LL_USART_IsActiveFlag_TXE(uart)) { }
        LL_USART_TransmitData8(uart, *bytes++);
    }
    while (!LL_USART_IsActiveFlag_TC(uart)) { }
}

static void console(const char *message)
{
    while (*message != '\0') {
        while (!LL_USART_IsActiveFlag_TXE(USART1)) { }
        LL_USART_TransmitData8(USART1, (uint8_t)*message++);
    }
    while (!LL_USART_IsActiveFlag_TC(USART1)) { }
}

#ifdef NODE_USB_TRACE
static void trace_bytes(const char *label, const uint8_t *bytes, size_t length)
{
    static const char hex[] = "0123456789ABCDEF";
    char line[2 + 3 * NODE_REPLY_SIZE + 3];
    size_t used = 0;

    line[used++] = label[0];
    line[used++] = label[1];
    for (size_t i = 0; i < length; ++i) {
        line[used++] = ' ';
        line[used++] = hex[bytes[i] >> 4];
        line[used++] = hex[bytes[i] & 0x0Fu];
    }
    line[used++] = '\r';
    line[used++] = '\n';
    line[used] = '\0';
    console(line);
}
#endif

static NodeConfigResult read_radio_settings(NodeRadioConfig *config)
{
    static const uint8_t request[] = {0xC1, 0x00, E22_CONFIG_REGISTER_COUNT};
    uint8_t reply[E22_CONFIG_REPLY_SIZE];
    size_t used = 0;
    uint32_t start;

    /* Discard any late bytes queued from the preceding attempt. */
    __disable_irq();
    radio_tail = radio_head;
    radio_overflow = false;
    __enable_irq();
    uart_write(USART2, request, sizeof request);
    start = milliseconds;
    while (used < sizeof reply && milliseconds - start < CONFIG_TIMEOUT_MS) {
        RadioByte received;
        const RadioRx state = radio_pop(&received);
        if (state == RX_EMPTY) {
            wait_for_event();
        } else if (received.byte == NODE_RX_INVALID_BYTE) {
            return NODE_CONFIG_BAD_REPLY;
        } else {
            reply[used++] = (uint8_t)received.byte;
        }
    }
    return node_parse_config(reply, used, config);
}

static void bridge_transfer(USART_TypeDef *from, USART_TypeDef *to, BridgeQueue *queue)
{
    if (queue->head != queue->tail && LL_USART_IsActiveFlag_TXE(to)) {
        LL_USART_TransmitData8(to, queue->bytes[queue->tail]);
        queue->tail = (uint8_t)((queue->tail + 1u) % BRIDGE_RX_CAPACITY);
    }

    const uint32_t status = from->ISR;
    if (status & USART_ISR_RXNE_RXFNE) {
        const uint8_t byte = LL_USART_ReceiveData8(from);
        const uint8_t next = (uint8_t)((queue->head + 1u) % BRIDGE_RX_CAPACITY);
        if (!(status & UART_ERRORS) && next != queue->tail) {
            queue->bytes[queue->head] = byte;
            queue->head = next;
        }
    }
    if (status & UART_ERRORS)
        from->ICR = status & UART_ERRORS;
}

static void config_bridge(void)
{
    BridgeQueue to_radio = {0};
    BridgeQueue to_pc = {0};
    uint32_t last_feed = milliseconds;

    LL_USART_RequestRxDataFlush(USART1);
    LL_USART_RequestRxDataFlush(USART2);
    USART1->ICR = UART_CLEAR_ERRORS;
    USART2->ICR = UART_CLEAR_ERRORS;

    /* Both UARTs are 9600 8N1. RF_Setting speaks directly to the E22. */
    while (1) {
        bridge_transfer(USART1, USART2, &to_radio);
        bridge_transfer(USART2, USART1, &to_pc);
        const uint32_t now = milliseconds;
        if (now - last_feed >= BRIDGE_WATCHDOG_MS) {
            LL_IWDG_ReloadCounter(IWDG);
            last_feed = now;
        }
    }
}

static void inputs_init(void)
{
    LL_GPIO_SetPinMode(GPIOA, LL_GPIO_PIN_4, LL_GPIO_MODE_ANALOG);
    LL_GPIO_SetPinMode(GPIOB, LL_GPIO_PIN_2, LL_GPIO_MODE_ANALOG);
    LL_ADC_SetClock(ADC1, LL_ADC_CLOCK_SYNC_PCLK_DIV2);
    LL_ADC_EnableInternalRegulator(ADC1);
    delay_ms(2);  /* ADC regulator startup. */
    LL_ADC_StartCalibration(ADC1);
    while (LL_ADC_IsCalibrationOnGoing(ADC1)) { }
    delay_ms(2);  /* More than two ADC clock cycles after calibration. */
    LL_ADC_SetSamplingTimeCommonChannels(ADC1, LL_ADC_SAMPLINGTIME_COMMON_1,
                                         LL_ADC_SAMPLINGTIME_160CYCLES_5);
    LL_ADC_ClearFlag_ADRDY(ADC1);
    LL_ADC_Enable(ADC1);
    while (!LL_ADC_IsActiveFlag_ADRDY(ADC1)) { }
}

static uint16_t adc_convert(void)
{
    LL_ADC_REG_StartConversion(ADC1);
    while (!LL_ADC_IsActiveFlag_EOC(ADC1)) { }
    const uint16_t value = LL_ADC_REG_ReadConversionData12(ADC1);
    while (LL_ADC_REG_IsConversionOngoing(ADC1)) { }
    LL_ADC_ClearFlag_EOS(ADC1);
    return value;
}

static uint16_t sample_adc(uint32_t channel)
{
    uint32_t sum = 0;
    LL_ADC_ClearFlag_CCRDY(ADC1);
    LL_ADC_REG_SetSequencerChannels(ADC1, channel);
    while (!LL_ADC_IsActiveFlag_CCRDY(ADC1)) { }
    (void)adc_convert();
    for (unsigned i = 0; i < ADC_AVERAGE_SAMPLES; ++i)
        sum += adc_convert();
    return (uint16_t)((sum + ADC_AVERAGE_SAMPLES / 2) / ADC_AVERAGE_SAMPLES);
}

static void watchdog_start(void)
{
    /* Nominally 4 s at 32 kHz LSI. */
    LL_IWDG_Enable(IWDG);
    LL_IWDG_EnableWriteAccess(IWDG);
    LL_IWDG_SetPrescaler(IWDG, LL_IWDG_PRESCALER_64);
    LL_IWDG_SetReloadCounter(IWDG, 1999);
    while (!LL_IWDG_IsReady(IWDG)) { }
    LL_IWDG_ReloadCounter(IWDG);
}

int main(void)
{
    static const char *const errors[] = {
        "", "E22 no valid register reply\r\n", "E22 address must be 1..13\r\n",
        "E22 channel must be 0..83\r\n", "E22 requires fixed mode, RSSI suffix and relay off\r\n"
    };
    NodeRadioConfig config;
    NodeConfigResult result;
    NodeConfigResult last_error = NODE_CONFIG_OK;
    NodeQueryReceiver receiver = {0};
    uint32_t query_gap;
    uint8_t query[NODE_QUERY_SIZE];
    uint8_t reply[NODE_REPLY_SIZE];

    SystemCoreClockUpdate();
    if (SysTick_Config(SystemCoreClock / 1000u) != 0)
        while (1) { }

    LL_IOP_GRP1_EnableClock(LL_IOP_GRP1_PERIPH_GPIOA | LL_IOP_GRP1_PERIPH_GPIOB |
                           LL_IOP_GRP1_PERIPH_GPIOC);
    LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_USART1 | LL_APB2_GRP1_PERIPH_ADC);
    LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_USART2);

    LL_GPIO_ResetOutputPin(GPIOA, E22_M0);
    LL_GPIO_SetOutputPin(GPIOA, E22_M1);
    LL_GPIO_SetPinMode(GPIOA, E22_M0, LL_GPIO_MODE_OUTPUT);
    LL_GPIO_SetPinMode(GPIOA, E22_M1, LL_GPIO_MODE_OUTPUT);
    LL_GPIO_SetOutputPin(GPIOC, STATUS_LED);
    LL_GPIO_SetPinMode(GPIOC, STATUS_LED, LL_GPIO_MODE_OUTPUT);
    LL_GPIO_SetPinPull(GPIOA, CONFIG_KEY, LL_GPIO_PULL_UP);
    LL_GPIO_SetPinMode(GPIOA, CONFIG_KEY, LL_GPIO_MODE_INPUT);
    /* FT_fa inputs with no internal pulls for 5 V operation. */
    LL_GPIO_SetPinPull(GPIOA, DI1, LL_GPIO_PULL_NO);
    LL_GPIO_SetPinPull(GPIOA, DI2, LL_GPIO_PULL_NO);
    LL_GPIO_SetPinMode(GPIOA, DI1, LL_GPIO_MODE_INPUT);
    LL_GPIO_SetPinMode(GPIOA, DI2, LL_GPIO_MODE_INPUT);
    /* CH340C uses USB 5 V. Leave both internal pulls off on its PB7 RX input. */
    gpio_uart(GPIOB, LL_GPIO_PIN_6, LL_GPIO_PIN_7, LL_GPIO_AF_0, LL_GPIO_PULL_NO);
    gpio_uart(GPIOA, LL_GPIO_PIN_2, LL_GPIO_PIN_3, LL_GPIO_AF_1, LL_GPIO_PULL_UP);
    uart_init(USART1, CONFIG_BAUD, 0);
    uart_init(USART2, CONFIG_BAUD, 0);
    watchdog_start();

    delay_ms(20);
    if (!LL_GPIO_IsInputPinSet(GPIOA, CONFIG_KEY)) {
        delay_ms(COLD_START_MS - 20);
        config_bridge();
    }

    delay_ms(COLD_START_MS - 20);
    radio_rx_enable();
    while ((result = read_radio_settings(&config)) != NODE_CONFIG_OK) {
        if (result != last_error)
            console(errors[result]);
        last_error = result;
        LL_GPIO_ResetOutputPin(GPIOC, STATUS_LED);
        delay_ms(CONFIG_RETRY_MS / 2);
        LL_GPIO_SetOutputPin(GPIOC, STATUS_LED);
        delay_ms(CONFIG_RETRY_MS / 2);
        LL_IWDG_ReloadCounter(IWDG);
    }

    inputs_init();
    query_gap = node_query_gap_ms(config.baud);
    NVIC_DisableIRQ(USART2_IRQn);
    uart_init(USART2, config.baud, config.parity);
    console("E22 config OK\r\n");
    LL_GPIO_ResetOutputPin(GPIOA, E22_M0 | E22_M1);
    delay_ms(MODE_SETTLE_MS);  /* AUX is not wired to the MCU. */
    radio_rx_enable();
    LL_GPIO_ResetOutputPin(GPIOC, STATUS_LED);
#ifdef NODE_USB_TRACE
    console("USB trace ON\r\n");
#endif

    while (1) {
        RadioByte received;
        const RadioRx state = radio_pop(&received);
        bool ready;
        LL_IWDG_ReloadCounter(IWDG);
        if (state == RX_OVERFLOW)
            receiver.length = 0;  /* The discarded queue may contain continuations. */
        if (state == RX_EMPTY)
            ready = node_query_finish(&receiver, received.at_ms, query_gap, query);
        else
            ready = node_query_feed(&receiver, received.at_ms, query_gap, received.byte, query);

        if (ready) {
            const uint16_t adc1 = sample_adc(LL_ADC_CHANNEL_4);  /* PA4, J8-4. */
            const uint16_t adc2 = sample_adc(LL_ADC_CHANNEL_10); /* PB2, J9-2. */
            const uint32_t digital = LL_GPIO_ReadInputPort(GPIOA);
            node_make_reply(&config, query, adc1, adc2,
                            (digital & DI1) != 0, (digital & DI2) != 0, reply);
            uart_write(USART2, reply, sizeof reply);
#ifdef NODE_USB_TRACE
            trace_bytes("TX", reply, sizeof reply);
#endif
        } else if (state == RX_EMPTY)
            wait_for_event();

#ifdef NODE_USB_TRACE
        if (state == RX_OVERFLOW) {
            console("RX OVERFLOW\r\n");
        } else if (state == RX_BYTE) {
            if (received.byte == NODE_RX_INVALID_BYTE) {
                console("RX UART ERROR\r\n");
            } else {
                const uint8_t byte = (uint8_t)received.byte;
                trace_bytes("RX", &byte, 1);
            }
        }
#endif
    }
}
