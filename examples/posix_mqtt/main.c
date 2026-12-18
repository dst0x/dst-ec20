/* Usage: ./posix_mqtt /dev/ttyUSB2 [apn]   (EC20 AT port, e.g. via USB) */
#include "ec20.h"
#include "ec20_port_posix.h"
#include <stdio.h>

int main(int argc, char **argv) {
    ec20_t m;
    ec20_hal_t hal;
    char buf[48];

    if (argc < 2 || ec20_port_posix_init(&hal, argv[1], 115200) != 0) {
        fprintf(stderr, "usage: %s <tty> [apn]\n", argv[0]);
        return 1;
    }
    if (ec20_init(&m, &hal, NULL, NULL) != EC20_OK) return 1;
    m.urc_port = "usbat";                       /* AT port over USB; use "uart1" on a UART */

    if (ec20_power_on(&m, 15000) != EC20_OK || ec20_modem_init(&m) != EC20_OK) {
        fprintf(stderr, "modem not responding\n");
        return 1;
    }
    if (ec20_get_revision(&m, buf, sizeof buf) == EC20_OK) printf("fw: %s\n", buf);
    if (ec20_get_imei(&m, buf, sizeof buf) == EC20_OK)     printf("imei: %s\n", buf);

    if (ec20_sim_wait_ready(&m, 15000) != EC20_OK ||
        ec20_net_wait_registered(&m, 120000) != EC20_OK ||
        ec20_pdp_config(&m, 1, argc > 2 ? argv[2] : "internet", NULL, NULL, EC20_AUTH_NONE) != EC20_OK ||
        ec20_pdp_activate(&m, 1) != EC20_OK) {
        fprintf(stderr, "network bring-up failed (err=%d)\n", m.last_err);
        return 1;
    }
    ec20_pdp_get_ip(&m, 1, buf, sizeof buf);
    printf("ip: %s\n", buf);
    ec20_port_posix_deinit();
    return 0;
}
