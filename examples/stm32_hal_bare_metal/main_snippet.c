/* Bare-metal STM32 (HAL) sketch. Not compiled in CI: adapt pins/handles to your project.
 * UART RX: HAL_UART_Receive_DMA() in circular mode into rx_dma[]; p_recv drains it. */
#include "ec20.h"
#include "main.h"                       /* CubeMX: huart2, HAL */

extern UART_HandleTypeDef huart2;
static uint8_t  rx_dma[512];
static uint32_t rd;                     /* read index into the DMA circular buffer */

static int32_t p_send(void *c, const uint8_t *d, size_t n) {
    (void)c;
    return HAL_UART_Transmit(&huart2, (uint8_t *)d, (uint16_t)n, 1000) == HAL_OK ? (int32_t)n : -1;
}
static int32_t p_recv(void *c, uint8_t *d, size_t max) {
    uint32_t wr = sizeof rx_dma - __HAL_DMA_GET_COUNTER(huart2.hdmarx);
    size_t n = 0;
    (void)c;
    while (rd != wr && n < max) { d[n++] = rx_dma[rd]; rd = (rd + 1) % sizeof rx_dma; }
    return (int32_t)n;
}
static uint32_t p_tick(void *c) { (void)c; return HAL_GetTick(); }
static void p_delay(void *c, uint32_t ms) { (void)c; HAL_Delay(ms); }

static ec20_t modem;

void ec20_app(void) {
    ec20_hal_t hal = {.send = p_send, .recv = p_recv, .get_tick_ms = p_tick, .delay_ms = p_delay};

    HAL_UART_Receive_DMA(&huart2, rx_dma, sizeof rx_dma);
    ec20_init(&modem, &hal, NULL, NULL);
    ec20_power_on(&modem, 15000);
    ec20_modem_init(&modem);
    /* ... pdp_config / pdp_activate / mqtt ... (see examples/posix_mqtt/main.c) */
    for (;;) {
        ec20_process(&modem);         /* bare-metal: call regularly so URCs are handled */
    }
}
