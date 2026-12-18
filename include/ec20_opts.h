/**
 * \file    ec20_opts.h
 * \brief   Konfigurasi default ec20. Override dengan membuat file
 *          "ec20_opts_user.h" dan definisikan EC20_USE_USER_OPTS,
 *          atau definisikan makro lewat flag compiler (-D...).
 */
#ifndef EC20_OPTS_H
#define EC20_OPTS_H

#ifdef EC20_USE_USER_OPTS
#include "ec20_opts_user.h"
#endif

/** Panjang maksimal satu baris respons AT (termasuk header URC). */
#ifndef EC20_CFG_LINE_MAX
#define EC20_CFG_LINE_MAX             256
#endif

/** Panjang maksimal perintah AT yang dibangun driver (tanpa payload). */
#ifndef EC20_CFG_CMD_MAX
#define EC20_CFG_CMD_MAX              384
#endif

/** Ukuran buffer baca sementara saat polling HAL. */
#ifndef EC20_CFG_RX_CHUNK
#define EC20_CFG_RX_CHUNK             64
#endif

/** Payload MQTT maksimal yang disimpan dari URC +QMTRECV. */
#ifndef EC20_CFG_MQTT_PAYLOAD_MAX
#define EC20_CFG_MQTT_PAYLOAD_MAX     1024
#endif

/** Topic MQTT maksimal dari URC +QMTRECV. */
#ifndef EC20_CFG_MQTT_TOPIC_MAX
#define EC20_CFG_MQTT_TOPIC_MAX       128
#endif

/** Jumlah socket (connectID 0..11 pada EC20). */
#ifndef EC20_CFG_MAX_SOCKETS
#define EC20_CFG_MAX_SOCKETS          12
#endif

/** Data maksimal per AT+QISEND (batas modul 1460 byte untuk TCP). */
#ifndef EC20_CFG_SOCK_SEND_CHUNK
#define EC20_CFG_SOCK_SEND_CHUNK      1460
#endif

/** Timeout default perintah AT sederhana (ms). */
#ifndef EC20_CFG_DEFAULT_TIMEOUT
#define EC20_CFG_DEFAULT_TIMEOUT      1000
#endif

/** Port URC yang diset saat init. EC20 default "usbat"; untuk UART pakai "uart1". */
#ifndef EC20_CFG_URC_PORT
#define EC20_CFG_URC_PORT             "uart1"
#endif

/** Lama menahan PWRKEY low saat power on (ms). EC20 butuh >= 100 ms (EC25 >= 500 ms). */
#ifndef EC20_CFG_PWRKEY_ON_MS
#define EC20_CFG_PWRKEY_ON_MS         600
#endif

/** Aktifkan modul opsional (1 = aktif). */
#ifndef EC20_CFG_USE_SOCKET
#define EC20_CFG_USE_SOCKET           1
#endif
#ifndef EC20_CFG_USE_HTTP
#define EC20_CFG_USE_HTTP             1
#endif
#ifndef EC20_CFG_USE_MQTT
#define EC20_CFG_USE_MQTT             1
#endif
#ifndef EC20_CFG_USE_SMS
#define EC20_CFG_USE_SMS              1
#endif
#ifndef EC20_CFG_USE_GNSS
#define EC20_CFG_USE_GNSS             1
#endif
#ifndef EC20_CFG_USE_FILE
#define EC20_CFG_USE_FILE             1
#endif

/** Debug log: definisikan EC20_DEBUG(fmt, ...) ke printf Anda. */
#ifndef EC20_DEBUG
#define EC20_DEBUG(...)               do {} while (0)
#endif

#endif /* EC20_OPTS_H */
