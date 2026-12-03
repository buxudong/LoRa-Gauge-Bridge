#ifndef BOARD_STM32G031_H
#define BOARD_STM32G031_H

#include "stm32g0xx.h"

enum {
    RADIO_M0_PIN = 6,
    RADIO_M1_PIN = 1,
    CONFIG_KEY_PIN = 0,
    STATUS_LED_PIN = 15,
    GPIO_INPUT = 0,
    GPIO_OUTPUT = 1,
    GPIO_ALTERNATE = 2,
    GPIO_PULL_UP = 1,
    UART_ERRORS = USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE | USART_ISR_PE,
    UART_CLEAR_ERRORS = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF | USART_ICR_PECF
};

static void board_watchdog_init(void)
{
    IWDG->KR = 0xCCCC; /* Start the watchdog and LSI. */
    IWDG->KR = 0x5555;
    IWDG->PR = IWDG_PR_PR_2; /* Divide the typical 32 kHz LSI by 64. */
    IWDG->RLR = 1999;        /* About 4 s. */
    while (IWDG->SR & (IWDG_SR_PVU | IWDG_SR_RVU)) {
    }
    IWDG->KR = 0xAAAA;
}

static void board_watchdog_reload(void)
{
    IWDG->KR = 0xAAAA;
}

static void board_radio_mode(bool configure)
{
    const uint32_t m0 = 1u << RADIO_M0_PIN;
    const uint32_t m1 = 1u << RADIO_M1_PIN;
    GPIOA->BSRR = (m0 << 16) | (configure ? m1 : m1 << 16);
}

static void board_set_led(bool on)
{
    const uint32_t led = 1u << STATUS_LED_PIN;
    GPIOC->BSRR = on ? led << 16 : led;
}

static bool board_config_key_pressed(void)
{
    return (GPIOA->IDR & (1u << CONFIG_KEY_PIN)) == 0;
}

static void gpio_set_mode(GPIO_TypeDef *gpio, unsigned pin, unsigned mode)
{
    const unsigned shift = 2 * pin;
    gpio->MODER = (gpio->MODER & ~(3u << shift)) | (mode << shift);
}

static void gpio_set_uart(GPIO_TypeDef *gpio, unsigned pin, unsigned alternate,
                         bool receive_pin)
{
    const unsigned shift = 2 * pin;
    const unsigned af_shift = 4 * (pin % 8);
    gpio->AFR[pin / 8] = (gpio->AFR[pin / 8] & ~(15u << af_shift)) | (alternate << af_shift);
    gpio->PUPDR = (gpio->PUPDR & ~(3u << shift)) |
                  ((receive_pin ? GPIO_PULL_UP : 0u) << shift);
    gpio_set_mode(gpio, pin, GPIO_ALTERNATE);
}

static void board_init(void)
{
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN | RCC_IOPENR_GPIOBEN | RCC_IOPENR_GPIOCEN;
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;
    RCC->APBENR2 |= RCC_APBENR2_USART1EN;
    (void)RCC->IOPENR;
    (void)RCC->APBENR1;
    (void)RCC->APBENR2;

    /* STM32 LORAWAN V3.0: USART1 to CH340 through SW1, USART2 to E22. */
    gpio_set_uart(GPIOB, 6, 0, false);
    /* CH340C is powered by USB 5 V. A 5 V-tolerant pin requires no pull. */
    gpio_set_uart(GPIOB, 7, 0, false);
    gpio_set_uart(GPIOA, 2, 1, false);
    gpio_set_uart(GPIOA, 3, 1, true);

    GPIOA->PUPDR = (GPIOA->PUPDR & ~(3u << (2 * CONFIG_KEY_PIN))) |
                   (GPIO_PULL_UP << (2 * CONFIG_KEY_PIN));
    gpio_set_mode(GPIOA, CONFIG_KEY_PIN, GPIO_INPUT);

    board_radio_mode(true);
    board_set_led(false);
    gpio_set_mode(GPIOA, RADIO_M0_PIN, GPIO_OUTPUT);
    gpio_set_mode(GPIOA, RADIO_M1_PIN, GPIO_OUTPUT);
    gpio_set_mode(GPIOC, STATUS_LED_PIN, GPIO_OUTPUT);
}

static void board_uart_init(USART_TypeDef *uart, uint32_t baud, E22Parity parity,
                            bool receive_enabled)
{
    uart->CR1 = 0;
    uart->CR2 = 0;
    uart->CR3 = 0;
    uart->PRESC = 0;
    /* The G031 system template starts from reset HSI16, with PCLK undivided. */
    uart->BRR = (SystemCoreClock + baud / 2) / baud;
    uint32_t control = USART_CR1_UE | USART_CR1_TE;
    if (receive_enabled) {
        control |= USART_CR1_RE;
    }
    if (parity != E22_PARITY_NONE) {
        control |= USART_CR1_M0 | USART_CR1_PCE;
        if (parity == E22_PARITY_ODD) {
            control |= USART_CR1_PS;
        }
    }
    uart->CR1 = control;
}

static GatewayRx board_uart_read(USART_TypeDef *uart, uint8_t *byte)
{
    const uint32_t flags = uart->ISR;
    if (flags & USART_ISR_RXNE_RXFNE) {
        *byte = (uint8_t)uart->RDR;
    }
    if (flags & UART_ERRORS) {
        uart->ICR = UART_CLEAR_ERRORS;
        return GATEWAY_RX_LOST;
    }
    return (flags & USART_ISR_RXNE_RXFNE) ? GATEWAY_RX_BYTE : GATEWAY_RX_EMPTY;
}

static void board_uart_discard(USART_TypeDef *uart)
{
    uart->RQR = USART_RQR_RXFRQ;
    uart->ICR = UART_CLEAR_ERRORS;
}

static bool board_uart_tx_ready(USART_TypeDef *uart)
{
    return (uart->ISR & USART_ISR_TXE_TXFNF) != 0;
}

static bool board_uart_tx_complete(USART_TypeDef *uart)
{
    return (uart->ISR & USART_ISR_TC) != 0;
}

static void board_uart_send(USART_TypeDef *uart, uint8_t byte)
{
    uart->TDR = byte;
}

static void board_enable_radio_irq(void)
{
    NVIC_ClearPendingIRQ(USART2_IRQn);
    NVIC_EnableIRQ(USART2_IRQn);
    USART2->CR3 |= USART_CR3_EIE;
    USART2->CR1 |= USART_CR1_RXNEIE_RXFNEIE;
}

#endif
