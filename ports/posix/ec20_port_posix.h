#ifndef EC20_PORT_POSIX_H
#define EC20_PORT_POSIX_H

#include "ec20.h"

/**
 * Fill @p hal for a modem on a POSIX serial device (e.g. /dev/ttyUSB2).
 * Uses clock_gettime/usleep for tick/delay. Returns 0 on success, -1 on failure.
 */
int ec20_port_posix_init(ec20_hal_t *hal, const char *tty, unsigned baud);
void ec20_port_posix_deinit(void);

#endif
