#ifndef BOARD_STM32F103_H
#define BOARD_STM32F103_H

#include "stm32f10x.h"

enum {
    RADIO_M0 = GPIO_Pin_5,
    RADIO_M1 = GPIO_Pin_4,
    CONFIG_KEY = GPIO_Pin_0,
    STATUS_LED = GPIO_Pin_15,
    UART_ERRORS = USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE
};

static void board_watchdog_init(void)
{
    IWDG_Enable();
    IWDG_WriteAccessCmd(IWDG_WriteAccess_Enable);
    IWDG_SetPrescaler(IWDG_Prescaler_64);
    IWDG_SetReload(2499); /* About 4 s at the typical 40 kHz LSI rate. */
    while (IWDG_GetFlagStatus(IWDG_FLAG_PVU) != RESET ||
           IWDG_GetFlagStatus(IWDG_FLAG_RVU) != RESET) {
    }
    IWDG_ReloadCounter();
}

static void board_watchdog_reload(void)
{
    IWDG_ReloadCounter();
}

static void board_radio_mode(bool configure)
{
    GPIO_ResetBits(GPIOB, RADIO_M0);
    GPIO_WriteBit(GPIOB, RADIO_M1, configure ? Bit_SET : Bit_RESET);
}

static void board_set_led(bool on)
{
    GPIO_WriteBit(GPIOA, STATUS_LED, on ? Bit_RESET : Bit_SET);
}

static bool board_config_key_pressed(void)
{
    return GPIO_ReadInputDataBit(GPIOA, CONFIG_KEY) == Bit_RESET;
}

static void board_init(void)
{
    GPIO_InitTypeDef gpio;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO | RCC_APB2Periph_GPIOA |
                          RCC_APB2Periph_GPIOB | RCC_APB2Periph_USART1, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    GPIO_PinRemapConfig(GPIO_Remap_SWJ_JTAGDisable, ENABLE);

    gpio.GPIO_Pin = GPIO_Pin_9 | GPIO_Pin_2;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOA, &gpio);
    gpio.GPIO_Pin = GPIO_Pin_3 | CONFIG_KEY;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &gpio);
    gpio.GPIO_Pin = GPIO_Pin_10;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING; /* FT input driven by the USB-powered CH340. */
    GPIO_Init(GPIOA, &gpio);

    board_radio_mode(true);
    board_set_led(false);
    gpio.GPIO_Pin = RADIO_M0 | RADIO_M1;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(GPIOB, &gpio);
    gpio.GPIO_Pin = STATUS_LED;
    GPIO_Init(GPIOA, &gpio);
}

static void board_uart_init(USART_TypeDef *uart, uint32_t baud, E22Parity parity,
                            bool receive_enabled)
{
    USART_InitTypeDef config;
    USART_DeInit(uart);
    USART_StructInit(&config);
    config.USART_BaudRate = baud;
    config.USART_Mode = USART_Mode_Tx | (receive_enabled ? USART_Mode_Rx : 0);
    if (parity != E22_PARITY_NONE) {
        config.USART_WordLength = USART_WordLength_9b;
        config.USART_Parity =
            parity == E22_PARITY_ODD ? USART_Parity_Odd : USART_Parity_Even;
    }
    USART_Init(uart, &config);
    USART_Cmd(uart, ENABLE);
}

static GatewayRx board_uart_read(USART_TypeDef *uart, uint8_t *byte)
{
    const uint16_t flags = uart->SR;
    if ((flags & (USART_SR_RXNE | UART_ERRORS)) == 0) {
        return GATEWAY_RX_EMPTY;
    }
    *byte = (uint8_t)uart->DR; /* Read SR then DR to clear receive errors. */
    return (flags & UART_ERRORS) ? GATEWAY_RX_LOST : GATEWAY_RX_BYTE;
}

static void board_uart_discard(USART_TypeDef *uart)
{
    (void)uart->SR;
    (void)uart->DR;
}

static bool board_uart_tx_ready(USART_TypeDef *uart)
{
    return (uart->SR & USART_SR_TXE) != 0;
}

static bool board_uart_tx_complete(USART_TypeDef *uart)
{
    return (uart->SR & USART_SR_TC) != 0;
}

static void board_uart_send(USART_TypeDef *uart, uint8_t byte)
{
    USART_SendData(uart, byte);
}

static void board_enable_radio_irq(void)
{
    NVIC_ClearPendingIRQ(USART2_IRQn);
    NVIC_EnableIRQ(USART2_IRQn);
    USART_ITConfig(USART2, USART_IT_RXNE, ENABLE);
}

#endif
