#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include "ec20_port_posix.h"

#include <errno.h>
#include <fcntl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static int fd = -1;

static int32_t p_send(void *ctx, const uint8_t *d, size_t len) {
    size_t sent = 0;
    (void)ctx;
    while (sent < len) {
        ssize_t n = write(fd, d + sent, len - sent);
        if (n < 0) {
            if (errno == EAGAIN || errno == EINTR) { usleep(1000); continue; }
            return sent ? (int32_t)sent : -1;
        }
        sent += (size_t)n;
    }
    return (int32_t)sent;
}

static int32_t p_recv(void *ctx, uint8_t *d, size_t max) {
    ssize_t n = read(fd, d, max);
    (void)ctx;
    return n > 0 ? (int32_t)n : 0;
}

static uint32_t p_tick(void *ctx) {
    struct timespec ts;
    (void)ctx;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

static void p_delay(void *ctx, uint32_t ms) { (void)ctx; usleep(ms * 1000u); }
static void p_idle(void *ctx) { (void)ctx; usleep(1000); }

static speed_t baud_const(unsigned b) {
    switch (b) {
        case 9600: return B9600;
        case 19200: return B19200;
        case 38400: return B38400;
        case 57600: return B57600;
        case 230400: return B230400;
        default: return B115200;
    }
}

int ec20_port_posix_init(ec20_hal_t *hal, const char *tty, unsigned baud) {
    struct termios tio;

    fd = open(tty, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) return -1;
    if (tcgetattr(fd, &tio) != 0) { close(fd); fd = -1; return -1; }
    cfmakeraw(&tio);
    cfsetispeed(&tio, baud_const(baud));
    cfsetospeed(&tio, baud_const(baud));
    tio.c_cflag |= (CLOCAL | CREAD);
    tcsetattr(fd, TCSANOW, &tio);

    *hal = (ec20_hal_t){0};
    hal->send = p_send;
    hal->recv = p_recv;
    hal->get_tick_ms = p_tick;
    hal->delay_ms = p_delay;
    hal->idle = p_idle;
    return 0;
}

void ec20_port_posix_deinit(void) {
    if (fd >= 0) { close(fd); fd = -1; }
}
