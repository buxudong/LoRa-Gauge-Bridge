#include "stm32f10x.h"
#include "node_protocol.h"

#if defined(__CC_ARM)
#pragma import(__use_no_semihosting)

void _sys_exit(int status)
{
    (void)status;
    NVIC_SystemReset();
    for (;;) { }
}
#endif

enum {
    E22_M0 = GPIO_Pin_5,  /* PB5. */
    E22_M1 = GPIO_Pin_4,  /* PB4. */
    CONFIG_KEY = GPIO_Pin_0,  /* PA0, S3. */
    STATUS_LED = GPIO_Pin_15,  /* PA15, active low. */
    DI1 = GPIO_Pin_12,  /* PB12, P1-1. */
    DI2 = GPIO_Pin_13,  /* PB13, P1-2. */
    UART_ERRORS = USART_SR_PE | USART_SR_FE | USART_SR_NE | USART_SR_ORE,
    CONFIG_BAUD = 9600,
    MODE_SETTLE_MS = 100,
    COLD_START_MS = 300,
    CONFIG_TIMEOUT_MS = 1000,
    CONFIG_RETRY_MS = 500,
    RADIO_RX_CAPACITY = 32,
    BRIDGE_RX_CAPACITY = 64,
    WATCHDOG_FEED_MS = 100,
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

static bool uart_read(USART_TypeDef *uart, uint16_t *byte)
{
    const uint16_t status = uart->SR;
    if ((status & (USART_SR_RXNE | UART_ERRORS)) == 0)
        return false;

    /* The F103 clears receive errors by reading SR then DR. Do not use IDLE
       to trigger a DR read during reception. */
    const uint8_t data = (uint8_t)uart->DR;
    *byte = (status & UART_ERRORS) ? NODE_RX_INVALID_BYTE : data;
    return true;
}

static void uart_discard(USART_TypeDef *uart)
{
    (void)uart->SR;
    (void)uart->DR;
}

void USART2_IRQHandler(void)
{
    uint16_t byte;
    if (uart_read(USART2, &byte)) {
        const uint8_t head = radio_head;
        const uint8_t next = (uint8_t)((head + 1u) % RADIO_RX_CAPACITY);
        radio_last_ms = milliseconds;
        if (next == radio_tail) {
            radio_overflow = true;
            return;
        }
        radio_rx[head].byte = byte;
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
    uart_discard(USART2);
    radio_tail = radio_head;
    radio_overflow = false;
    NVIC_ClearPendingIRQ(USART2_IRQn);
    USART_ITConfig(USART2, USART_IT_RXNE, ENABLE);
    USART_ITConfig(USART2, USART_IT_ERR, ENABLE);
    USART_ITConfig(USART2, USART_IT_PE, ENABLE);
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

static void wait_for_radio(uint32_t checked_ms)
{
#ifndef NODE_USB_TRACE
    __disable_irq();
    if (radio_head == radio_tail && !radio_overflow && milliseconds == checked_ms) {
        /* An IRQ arriving after this check stays pending and wakes WFI. */
        __DSB();
        __WFI();
    }
    __enable_irq();
#else
    (void)checked_ms;
    wait_for_event();
#endif
}

static void watchdog_feed_periodically(uint32_t *last_feed)
{
    const uint32_t now = milliseconds;
    if (now - *last_feed >= WATCHDOG_FEED_MS) {
        IWDG_ReloadCounter();
        *last_feed = now;
    }
}

static void delay_ms(uint32_t duration)
{
    const uint32_t start = milliseconds;
    while (milliseconds - start < duration)
        wait_for_event();
}

static void gpio_init(void)
{
    GPIO_InitTypeDef gpio;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO | RCC_APB2Periph_GPIOA |
                          RCC_APB2Periph_GPIOB | RCC_APB2Periph_USART1 |
                          RCC_APB2Periph_ADC1, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    /* Free PB4 and PA15 from JTAG, keeping PA13/PA14 available for SWD. */
    GPIO_PinRemapConfig(GPIO_Remap_SWJ_JTAGDisable, ENABLE);

    GPIO_ResetBits(GPIOB, E22_M0);
    GPIO_SetBits(GPIOB, E22_M1);
    GPIO_SetBits(GPIOA, STATUS_LED);
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    gpio.GPIO_Pin = E22_M0 | E22_M1;
    GPIO_Init(GPIOB, &gpio);
    gpio.GPIO_Pin = STATUS_LED;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    gpio.GPIO_Pin = GPIO_Pin_2 | GPIO_Pin_9;  /* E22 TX and CH340 TX. */
    GPIO_Init(GPIOA, &gpio);
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    gpio.GPIO_Pin = CONFIG_KEY | GPIO_Pin_3;  /* Active-low key and E22 RX. */
    GPIO_Init(GPIOA, &gpio);
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    gpio.GPIO_Pin = GPIO_Pin_10;  /* CH340 RX. */
    GPIO_Init(GPIOA, &gpio);
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    gpio.GPIO_Pin = DI1 | DI2;  /* FT inputs, with external pull-downs. */
    GPIO_Init(GPIOB, &gpio);

    gpio.GPIO_Mode = GPIO_Mode_AIN;
    gpio.GPIO_Pin = GPIO_Pin_1 | GPIO_Pin_6;  /* ADC1_IN1 and ADC1_IN6. */
    GPIO_Init(GPIOA, &gpio);
}

static void uart_init(USART_TypeDef *uart, uint32_t baud, uint8_t parity)
{
    USART_InitTypeDef config;
    USART_DeInit(uart);
    USART_StructInit(&config);
    config.USART_BaudRate = baud;
    if (parity != 0) {
        config.USART_WordLength = USART_WordLength_9b;
        config.USART_Parity = parity == 1 ? USART_Parity_Odd : USART_Parity_Even;
    }
    USART_Init(uart, &config);
    USART_Cmd(uart, ENABLE);
}

static void uart_write(USART_TypeDef *uart, const uint8_t *bytes, size_t length)
{
    while (length-- != 0) {
        while ((uart->SR & USART_SR_TXE) == 0) { }
        USART_SendData(uart, *bytes++);
    }
    while ((uart->SR & USART_SR_TC) == 0) { }
}

static void console(const char *message)
{
    while (*message != '\0') {
        while ((USART1->SR & USART_SR_TXE) == 0) { }
        USART_SendData(USART1, (uint8_t)*message++);
    }
    while ((USART1->SR & USART_SR_TC) == 0) { }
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
            wait_for_radio(received.at_ms);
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
    uint16_t byte;
    if (queue->head != queue->tail && (to->SR & USART_SR_TXE)) {
        USART_SendData(to, queue->bytes[queue->tail]);
        queue->tail = (uint8_t)((queue->tail + 1u) % BRIDGE_RX_CAPACITY);
    }

    if (uart_read(from, &byte) && byte != NODE_RX_INVALID_BYTE) {
        const uint8_t next = (uint8_t)((queue->head + 1u) % BRIDGE_RX_CAPACITY);
        if (next != queue->tail) {
            queue->bytes[queue->head] = (uint8_t)byte;
            queue->head = next;
        }
    }
}

static void config_bridge(void)
{
    BridgeQueue to_radio = {0};
    BridgeQueue to_pc = {0};
    uint32_t last_feed = milliseconds;

    uart_discard(USART1);
    uart_discard(USART2);

    /* Both UARTs are 9600 8N1. RF_Setting speaks directly to the E22. */
    while (1) {
        bridge_transfer(USART1, USART2, &to_radio);
        bridge_transfer(USART2, USART1, &to_pc);
        watchdog_feed_periodically(&last_feed);
    }
}

static void adc_init(void)
{
    ADC_InitTypeDef config;
    RCC_ADCCLKConfig(RCC_PCLK2_Div8);  /* 9 MHz with the example's 72 MHz clock. */
    ADC_DeInit(ADC1);
    ADC_StructInit(&config);
    config.ADC_ExternalTrigConv = ADC_ExternalTrigConv_None;  /* Select SWSTART. */
    ADC_Init(ADC1, &config);
    ADC_Cmd(ADC1, ENABLE);
    delay_ms(2);
    ADC_ResetCalibration(ADC1);
    while (ADC_GetResetCalibrationStatus(ADC1) != RESET) { }
    ADC_StartCalibration(ADC1);
    while (ADC_GetCalibrationStatus(ADC1) != RESET) { }
}

static uint16_t adc_convert(void)
{
    ADC_SoftwareStartConvCmd(ADC1, ENABLE);
    while (ADC_GetFlagStatus(ADC1, ADC_FLAG_EOC) == RESET) { }
    return ADC_GetConversionValue(ADC1);
}

static uint16_t sample_adc(uint8_t channel)
{
    uint32_t sum = 0;
    ADC_RegularChannelConfig(ADC1, channel, 1, ADC_SampleTime_239Cycles5);
    (void)adc_convert();
    for (unsigned i = 0; i < ADC_AVERAGE_SAMPLES; ++i)
        sum += adc_convert();
    return (uint16_t)((sum + ADC_AVERAGE_SAMPLES / 2) / ADC_AVERAGE_SAMPLES);
}

static void watchdog_start(void)
{
    /* Nominally 4 s at 40 kHz LSI, about 2.67 s at 60 kHz. */
    IWDG_Enable();
    IWDG_WriteAccessCmd(IWDG_WriteAccess_Enable);
    IWDG_SetPrescaler(IWDG_Prescaler_64);
    IWDG_SetReload(2499);
    while (IWDG_GetFlagStatus(IWDG_FLAG_PVU) != RESET ||
           IWDG_GetFlagStatus(IWDG_FLAG_RVU) != RESET) { }
    IWDG_ReloadCounter();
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

    gpio_init();
    uart_init(USART1, CONFIG_BAUD, 0);
    uart_init(USART2, CONFIG_BAUD, 0);
    watchdog_start();

    delay_ms(20);
    if (GPIO_ReadInputDataBit(GPIOA, CONFIG_KEY) == Bit_RESET) {
        delay_ms(COLD_START_MS - 20);
        config_bridge();
    }

    delay_ms(COLD_START_MS - 20);
    radio_rx_enable();
    IWDG_ReloadCounter();
    while ((result = read_radio_settings(&config)) != NODE_CONFIG_OK) {
        IWDG_ReloadCounter();
        if (result != last_error)
            console(errors[result]);
        last_error = result;
        GPIO_ResetBits(GPIOA, STATUS_LED);
        delay_ms(CONFIG_RETRY_MS / 2);
        GPIO_SetBits(GPIOA, STATUS_LED);
        delay_ms(CONFIG_RETRY_MS / 2);
        IWDG_ReloadCounter();
    }

    IWDG_ReloadCounter();
    adc_init();
    query_gap = node_query_gap_ms(config.baud);
    NVIC_DisableIRQ(USART2_IRQn);
    uart_init(USART2, config.baud, config.parity);
    console("E22 config OK\r\n");
    GPIO_ResetBits(GPIOB, E22_M0 | E22_M1);
    delay_ms(MODE_SETTLE_MS);  /* AUX is not wired to the MCU. */
    radio_rx_enable();
    GPIO_ResetBits(GPIOA, STATUS_LED);
#ifdef NODE_USB_TRACE
    console("USB trace ON\r\n");
#endif
    IWDG_ReloadCounter();
    uint32_t last_feed = milliseconds;

    while (1) {
        RadioByte received;
        const RadioRx state = radio_pop(&received);
        bool ready;
        watchdog_feed_periodically(&last_feed);
        if (state == RX_OVERFLOW)
            receiver.length = 0;  /* The discarded queue may contain continuations. */
        if (state == RX_EMPTY)
            ready = node_query_finish(&receiver, received.at_ms, query_gap, query);
        else
            ready = node_query_feed(&receiver, received.at_ms, query_gap, received.byte, query);

        if (ready) {
            const uint16_t adc1 = sample_adc(ADC_Channel_1);  /* PA1, P2-3. */
            const uint16_t adc2 = sample_adc(ADC_Channel_6);  /* PA6, J8-4. */
            const uint16_t digital = GPIO_ReadInputData(GPIOB);
            node_make_reply(&config, query, adc1, adc2,
                            (digital & DI1) != 0, (digital & DI2) != 0, reply);
            uart_write(USART2, reply, sizeof reply);
#ifdef NODE_USB_TRACE
            trace_bytes("TX", reply, sizeof reply);
#endif
        } else if (state == RX_EMPTY)
            wait_for_radio(received.at_ms);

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
