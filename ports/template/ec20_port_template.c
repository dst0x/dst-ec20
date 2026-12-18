/**
 * Porting template: copy this file, rename it and fill the TODOs for your MCU.
 *
 * You need only two things from the hardware:
 *   1. A UART (115200 8N1; add RTS/CTS if you plan large HTTP/file transfers).
 *   2. A millisecond tick.
 *
 * IMPORTANT: p_recv() must NEVER block and the UART RX must not lose bytes while
 * your code is busy: use DMA circular mode or an interrupt-driven ring buffer.
 */
#include "ec20.h"

/* TODO: your ring buffer, filled from UART RX ISR / DMA */
static int32_t p_send(void *ctx, const uint8_t *data, size_t len) {
    (void)ctx;
    /* TODO: blocking transmit of len bytes. Return len, or < 0 on error. */
    (void)data;
    return (int32_t)len;
}

static int32_t p_recv(void *ctx, uint8_t *data, size_t max_len) {
    (void)ctx; (void)data; (void)max_len;
    /* TODO: copy up to max_len bytes from your RX ring buffer, return the count (0 if empty). */
    return 0;
}

static uint32_t p_tick_ms(void *ctx) {
    (void)ctx;
    /* TODO: return a monotonic millisecond counter (e.g. HAL_GetTick(), xTaskGetTickCount()). */
    return 0;
}

static void p_delay_ms(void *ctx, uint32_t ms) {
    (void)ctx; (void)ms;
    /* TODO (optional): HAL_Delay(ms) / vTaskDelay(pdMS_TO_TICKS(ms)) / k_msleep(ms) */
}

static void p_pwrkey(void *ctx, int active) {
    (void)ctx; (void)active;
    /* TODO (optional): drive PWRKEY. active=1 -> modem sees PWRKEY pulled low. */
}

void my_port_fill_hal(ec20_hal_t *hal) {
    *hal = (ec20_hal_t){0};
    hal->send = p_send;
    hal->recv = p_recv;
    hal->get_tick_ms = p_tick_ms;
    hal->delay_ms = p_delay_ms;
    hal->pwrkey = p_pwrkey;
    /* RTOS only: hal->lock / hal->unlock (mutex) and hal->idle (yield). */
}
