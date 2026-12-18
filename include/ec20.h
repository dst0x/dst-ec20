/**
 * \file    ec20.h
 * \brief   ec20 - Lightweight driver untuk modul LTE Quectel EC20 (AT command via UART)
 *
 * Platform independent, tanpa malloc, cocok untuk bare-metal maupun RTOS.
 * Semua API bersifat blocking (menunggu respons modul sampai timeout) dan
 * URC diproses lewat ec20_process() yang dipanggil berkala di main loop.
 *
 * Referensi: Quectel EC2x/EG9x/EG2x-G/EM05 AT Commands Manual V2.0 dan
 * LTE Standard TCP(IP)/HTTP(S)/MQTT/FILE/SSL/GNSS Application Notes.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef EC20_H
#define EC20_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "ec20_opts.h"

#ifdef __cplusplus
extern "C" {
#endif

#define EC20_VERSION_STR      "1.0.0"

/* ------------------------------------------------------------------------- */
/* Hasil / error                                                             */
/* ------------------------------------------------------------------------- */

typedef enum {
    EC20_OK = 0,          /*!< Sukses */
    EC20_ERR,             /*!< Modul membalas ERROR */
    EC20_ERR_CME,         /*!< +CME ERROR: <n>, lihat dev->last_err */
    EC20_ERR_CMS,         /*!< +CMS ERROR: <n> (SMS), lihat dev->last_err */
    EC20_ERR_TIMEOUT,     /*!< Tidak ada respons dalam batas waktu */
    EC20_ERR_PARAM,       /*!< Parameter tidak valid */
    EC20_ERR_HAL,         /*!< HAL gagal mengirim data */
    EC20_ERR_SEND_FAIL,   /*!< SEND FAIL (buffer kirim modul penuh) */
    EC20_ERR_NO_CARRIER,  /*!< NO CARRIER */
    EC20_ERR_RESULT,      /*!< Perintah OK tetapi URC hasil melaporkan error, lihat dev->last_err */
    EC20_ERR_PARSE,       /*!< Respons tidak bisa diparse */
    EC20_ERR_BUSY,        /*!< Perintah lain sedang berjalan */
} ec20_res_t;

/* ------------------------------------------------------------------------- */
/* HAL (Hardware Abstraction Layer) - diisi oleh port                        */
/* ------------------------------------------------------------------------- */

typedef struct {
    /** Kirim data ke UART modul. Return jumlah byte terkirim, < 0 jika gagal. Wajib. */
    int32_t  (*send)(void *ctx, const uint8_t *data, size_t len);
    /** Baca data dari UART TANPA blocking (mis. dari ring buffer ISR/DMA).
     *  Return jumlah byte yang dibaca (0 jika tidak ada). Wajib. */
    int32_t  (*recv)(void *ctx, uint8_t *data, size_t max_len);
    /** Tick milidetik monoton. Wajib. */
    uint32_t (*get_tick_ms)(void *ctx);
    /** Delay milidetik. Opsional (dipakai untuk power on dan retry). */
    void     (*delay_ms)(void *ctx, uint32_t ms);
    /** Set level pin PWRKEY (1 = aktif/menarik PWRKEY ke low lewat transistor). Opsional. */
    void     (*pwrkey)(void *ctx, int active);
    /** Set level pin RESET_N (1 = aktif reset). Opsional. */
    void     (*reset)(void *ctx, int active);
    /** Kunci mutex untuk RTOS (opsional, NULL untuk bare-metal). */
    void     (*lock)(void *ctx);
    /** Buka mutex untuk RTOS (opsional). */
    void     (*unlock)(void *ctx);
    /** Dipanggil saat driver menunggu respons, mis. untuk osDelay(1)/yield. Opsional. */
    void     (*idle)(void *ctx);
    /** Pointer konteks bebas untuk port. */
    void     *ctx;
} ec20_hal_t;

/* ------------------------------------------------------------------------- */
/* Event (URC)                                                               */
/* ------------------------------------------------------------------------- */

typedef enum {
    EC20_EVT_READY,           /*!< "RDY": modul selesai boot */
    EC20_EVT_POWERED_DOWN,    /*!< "POWERED DOWN" */
    EC20_EVT_SIM_STATE,       /*!< +CPIN: ... (unsolicited) */
    EC20_EVT_NET_REG,         /*!< +CREG/+CGREG/+CEREG unsolicited */
    EC20_EVT_PDP_DEACT,       /*!< +QIURC: "pdpdeact",<ctx> */
    EC20_EVT_SOCK_RECV,       /*!< +QIURC: "recv",<id>: ada data, baca dengan ec20_sock_read() */
    EC20_EVT_SOCK_CLOSED,     /*!< +QIURC: "closed",<id> */
    EC20_EVT_MQTT_RECV,       /*!< +QMTRECV: pesan MQTT masuk */
    EC20_EVT_MQTT_STAT,       /*!< +QMTSTAT: status link MQTT berubah */
    EC20_EVT_SMS_RECV,        /*!< +CMTI: SMS baru, baca dengan ec20_sms_read() */
    EC20_EVT_RING,            /*!< RING / panggilan masuk */
    EC20_EVT_UNKNOWN_URC,     /*!< Baris lain yang tidak dikenali (untuk debug / perluasan) */
} ec20_evt_type_t;

typedef struct {
    ec20_evt_type_t type;
    union {
        struct { const char *state; } sim;                          /*!< mis. "READY", "NOT INSERTED" */
        struct { int stat; } net;                                   /*!< 1 = home, 5 = roaming */
        struct { int ctx_id; } pdp;
        struct { int conn_id; int len; } sock;                      /*!< len = -1 jika tidak dilaporkan */
        struct {
            int client;
            int msg_id;
            const char *topic;
            const uint8_t *payload;
            size_t len;
        } mqtt_recv;
        struct { int client; int err; } mqtt_stat;
        struct { const char *mem; int index; } sms;
        struct { const char *line; } urc;
    } u;
} ec20_evt_t;

typedef struct ec20 ec20_t;

/**
 * Callback event. PENTING: callback ini dipanggil dari dalam parser,
 * JANGAN memanggil API ec20 lain (perintah AT) dari dalam callback.
 * Set flag lalu proses di main loop.
 */
typedef void (*ec20_evt_fn)(ec20_t *dev, const ec20_evt_t *evt, void *arg);

/** Callback per baris respons perintah. Return true jika baris dikonsumsi. */
typedef bool (*ec20_line_fn)(ec20_t *dev, const char *line, void *arg);

/** Sink data mentah (body HTTP, data socket, isi file). */
typedef void (*ec20_data_fn)(void *arg, const uint8_t *data, size_t len);

/* ------------------------------------------------------------------------- */
/* Deskriptor perintah generik                                               */
/* ------------------------------------------------------------------------- */

typedef enum {
    EC20_PROMPT_NONE = 0,
    EC20_PROMPT_GT,           /*!< Tunggu prompt "> " lalu kirim data */
    EC20_PROMPT_CONNECT,      /*!< Tunggu "CONNECT" lalu kirim data */
} ec20_prompt_t;

typedef struct {
    const char     *cmd;            /*!< Perintah tanpa "\r", mis. "AT+CSQ" */
    uint32_t        timeout;        /*!< Timeout menunggu respons final (ms) */
    ec20_line_fn  line_fn;        /*!< Callback baris respons (opsional) */
    void           *line_arg;
    ec20_prompt_t prompt;         /*!< Jenis prompt sebelum kirim data */
    const uint8_t  *data;           /*!< Data yang dikirim setelah prompt */
    size_t          data_len;
    int             data_term;      /*!< Byte terminator setelah data (mis. 0x1A untuk SMS), -1 = tidak ada */
    const char     *expect;         /*!< Prefix URC hasil yang ditunggu setelah OK, mis. "+QIOPEN:" */
    char           *expect_buf;     /*!< Buffer untuk menyimpan baris URC hasil */
    size_t          expect_len;
    uint32_t        expect_timeout; /*!< Timeout menunggu URC hasil (ms) */
} ec20_cmd_t;

/* ------------------------------------------------------------------------- */
/* Objek device                                                              */
/* ------------------------------------------------------------------------- */

typedef enum {
    EC20_RAW_NONE = 0,
    EC20_RAW_LEN,             /*!< Baca tepat N byte */
    EC20_RAW_UNTIL_OK,        /*!< Baca sampai "\r\nOK\r\n" (body HTTP tanpa content-length) */
} ec20_raw_mode_t;

struct ec20 {
    ec20_hal_t        hal;
    ec20_evt_fn       evt_fn;
    void               *evt_arg;
    const char         *urc_port;       /*!< Port URC untuk AT+QURCCFG (NULL = EC20_CFG_URC_PORT).
                                             Set setelah ec20_init(), mis. "usbat" bila lewat USB. */

    /* Parser baris */
    char                line[EC20_CFG_LINE_MAX];
    size_t              line_len;
    bool                line_overflow;
    bool                skip_space;

    /* Mode data mentah */
    ec20_raw_mode_t   raw_mode;
    size_t              raw_remaining;
    ec20_data_fn      raw_fn;
    void               *raw_arg;
    uint8_t             raw_win[6];
    uint8_t             raw_win_len;

    /* Status perintah aktif */
    const ec20_cmd_t *cur;
    volatile bool       cmd_done;
    volatile bool       prompt_seen;
    volatile bool       expect_seen;
    ec20_res_t        cmd_res;
    int                 last_err;       /*!< Kode +CME/+CMS ERROR atau error URC terakhir */
    bool                in_process;

    /* MQTT +QMTRECV */
    uint8_t             mqtt_payload[EC20_CFG_MQTT_PAYLOAD_MAX];
    size_t              mqtt_payload_len;
    bool                mqtt_payload_raw;
    char                mqtt_topic[EC20_CFG_MQTT_TOPIC_MAX];
    char                sms_mem[8];

    /* Status */
    volatile uint16_t   sock_pending;   /*!< Bit per connectID: ada data belum dibaca */
    volatile uint16_t   sock_closed;    /*!< Bit per connectID: ditutup remote */
    volatile bool       ready;          /*!< RDY diterima */
    char                cmdbuf[EC20_CFG_CMD_MAX];
};

/* ------------------------------------------------------------------------- */
/* Core API                                                                  */
/* ------------------------------------------------------------------------- */

/** Inisialisasi struktur driver (tidak mengirim apa pun ke modul). */
ec20_res_t ec20_init(ec20_t *dev, const ec20_hal_t *hal, ec20_evt_fn evt_fn, void *evt_arg);

/** Proses data masuk dan URC. Panggil berkala di main loop / task. */
void         ec20_process(ec20_t *dev);

/** Masukkan byte ke parser secara manual (alternatif hal.recv, mis. dari ISR task). */
void         ec20_input(ec20_t *dev, const uint8_t *data, size_t len);

/** Eksekusi perintah generik (lihat ec20_cmd_t). */
ec20_res_t ec20_exec(ec20_t *dev, const ec20_cmd_t *c);

/** Perintah sederhana: kirim cmd, tunggu OK. */
ec20_res_t ec20_cmd(ec20_t *dev, const char *cmd, uint32_t timeout);

/** Perintah dengan satu baris respons berprefix (mis. "+CSQ:"), hasil disalin ke out. */
ec20_res_t ec20_cmd_query(ec20_t *dev, const char *cmd, const char *prefix,
                              char *out, size_t out_len, uint32_t timeout);

/** printf-style: format perintah ke buffer internal lalu jalankan dan tunggu OK. */
ec20_res_t ec20_cmdf(ec20_t *dev, uint32_t timeout, const char *fmt, ...);

/** Mulai mode baca mentah (dipakai dari line_fn). */
void         ec20_raw_begin(ec20_t *dev, ec20_raw_mode_t mode, size_t len,
                              ec20_data_fn fn, void *arg);

/* ------------------------------------------------------------------------- */
/* Modem: power, init, info                                                  */
/* ------------------------------------------------------------------------- */

/** Nyalakan modul lewat PWRKEY (butuh hal.pwrkey & hal.delay_ms) lalu tunggu RDY. */
ec20_res_t ec20_power_on(ec20_t *dev, uint32_t timeout_ms);
/** Matikan modul secara normal (AT+QPOWD=1). */
ec20_res_t ec20_power_off(ec20_t *dev);
/** Restart modul (AT+CFUN=1,1). */
ec20_res_t ec20_reboot(ec20_t *dev);
/** Sinkronisasi AT, ATE0, CMEE=1, set port URC. Panggil setelah modul ON. */
ec20_res_t ec20_modem_init(ec20_t *dev);
/** Atur fungsi: 0 = minimum, 1 = full, 4 = airplane (AT+CFUN). */
ec20_res_t ec20_set_cfun(ec20_t *dev, int fun);
/** Sleep mode: 1 = izinkan sleep (dikontrol DTR), 0 = nonaktif (AT+QSCLK). */
ec20_res_t ec20_set_sleep(ec20_t *dev, bool enable);

ec20_res_t ec20_get_imei(ec20_t *dev, char *out, size_t len);
ec20_res_t ec20_get_iccid(ec20_t *dev, char *out, size_t len);
ec20_res_t ec20_get_imsi(ec20_t *dev, char *out, size_t len);
ec20_res_t ec20_get_revision(ec20_t *dev, char *out, size_t len);
/** Kualitas sinyal: rssi 0..31 (99 = unknown), dBm = -113 + 2*rssi. */
ec20_res_t ec20_get_csq(ec20_t *dev, int *rssi, int *ber);

/* ------------------------------------------------------------------------- */
/* SIM & Jaringan                                                            */
/* ------------------------------------------------------------------------- */

typedef enum {
    EC20_SIM_READY = 0,
    EC20_SIM_PIN,
    EC20_SIM_PUK,
    EC20_SIM_NOT_INSERTED,
    EC20_SIM_ERROR,
} ec20_sim_t;

ec20_res_t ec20_sim_status(ec20_t *dev, ec20_sim_t *state);
ec20_res_t ec20_sim_enter_pin(ec20_t *dev, const char *pin);
/** Tunggu SIM READY sampai timeout. */
ec20_res_t ec20_sim_wait_ready(ec20_t *dev, uint32_t timeout_ms);

/** Status registrasi (stat 1 = home, 5 = roaming) dari CREG/CGREG/CEREG. */
ec20_res_t ec20_net_reg_status(ec20_t *dev, int *creg, int *cgreg, int *cereg);
/** Tunggu sampai terdaftar ke jaringan (PS: CGREG/CEREG 1 atau 5). */
ec20_res_t ec20_net_wait_registered(ec20_t *dev, uint32_t timeout_ms);
/** Nama operator dan teknologi akses (act 0 = GSM, 2 = UTRAN, 7 = LTE). */
ec20_res_t ec20_net_operator(ec20_t *dev, char *name, size_t len, int *act);

typedef enum {
    EC20_AUTH_NONE = 0,
    EC20_AUTH_PAP  = 1,
    EC20_AUTH_CHAP = 2,
    EC20_AUTH_PAP_CHAP = 3,
} ec20_auth_t;

/** Konfigurasi konteks PDP (AT+QICSGP), ctx_id 1..16. */
ec20_res_t ec20_pdp_config(ec20_t *dev, int ctx_id, const char *apn,
                               const char *user, const char *pass, ec20_auth_t auth);
/** Aktifkan konteks PDP (AT+QIACT, maks 150 s). */
ec20_res_t ec20_pdp_activate(ec20_t *dev, int ctx_id);
/** Nonaktifkan konteks PDP (AT+QIDEACT, maks 40 s). */
ec20_res_t ec20_pdp_deactivate(ec20_t *dev, int ctx_id);
/** Ambil alamat IP konteks; return EC20_ERR jika belum aktif. */
ec20_res_t ec20_pdp_get_ip(ec20_t *dev, int ctx_id, char *ip, size_t len);

/**
 * Sinkronisasi waktu via NTP (AT+QNTP=<ctx>,"<server>",123,1). Modul bisa butuh sampai 125 s,
 * pakai timeout_ms >= 125000 agar stack IP modul tidak masih sibuk (error 568) setelah fungsi kembali.
 * \param time_out  opsional: waktu dari URC "+QNTP: 0,<time>" (waktu lokal + zona, "YYYY/MM/DD,hh:mm:ss+zz")
 */
ec20_res_t ec20_ntp_sync(ec20_t *dev, int ctx_id, const char *server, uint32_t timeout_ms,
                             char *time_out, size_t time_len);
/** Baca jam modul (AT+CCLK?), format "yy/MM/dd,hh:mm:ss+zz". Isinya tergantung AT+CTZU. */
ec20_res_t ec20_get_clock(ec20_t *dev, char *out, size_t len);
/**
 * Waktu terakhir dari jaringan (NITZ) lewat AT+QLTS=<mode>.
 * mode 1 = GMT saat ini, 2 = waktu lokal saat ini. Return EC20_ERR jika jaringan belum memberi waktu.
 * Format: "YYYY/MM/DD,hh:mm:ss+zz".
 */
ec20_res_t ec20_get_network_time(ec20_t *dev, int mode, char *out, size_t len);
/**
 * Konversi "YY[YY]/MM/DD,hh:mm:ss[+-zz]" ke detik Unix.
 * \param is_local true jika waktu adalah waktu lokal dan zona (zz, per 15 menit) harus dikurangkan
 *                 untuk mendapat UTC; false jika waktu sudah GMT/UTC.
 */
bool         ec20_time_to_unix(const char *s, bool is_local, uint32_t *unix_time);

/* ------------------------------------------------------------------------- */
/* SSL (dipakai HTTP/MQTT)                                                   */
/* ------------------------------------------------------------------------- */

/**
 * Konfigurasi konteks SSL.
 * \param ssl_ctx    0..5
 * \param seclevel   0 = tanpa verifikasi, 1 = verifikasi server (butuh cacert), 2 = mutual
 * \param cacert     path CA di storage modul (mis. "UFS:cacert.pem"), NULL jika tidak dipakai
 * TLS version diset "all" (4) dan cipher 0xFFFF (semua).
 */
ec20_res_t ec20_ssl_config(ec20_t *dev, int ssl_ctx, int seclevel, const char *cacert);

/* ------------------------------------------------------------------------- */
/* Socket TCP/UDP (buffer access mode)                                       */
/* ------------------------------------------------------------------------- */
#if EC20_CFG_USE_SOCKET

typedef enum {
    EC20_SOCK_TCP = 0,
    EC20_SOCK_UDP,
} ec20_sock_type_t;

/** Buka koneksi. conn_id 0..11. Menunggu +QIOPEN sampai timeout_ms (maks 150 s). */
ec20_res_t ec20_sock_open(ec20_t *dev, int ctx_id, int conn_id, ec20_sock_type_t type,
                              const char *host, uint16_t port, uint32_t timeout_ms);
/** Kirim data (otomatis dipecah per EC20_CFG_SOCK_SEND_CHUNK). */
ec20_res_t ec20_sock_send(ec20_t *dev, int conn_id, const void *data, size_t len);
/** Baca data yang sudah dibuffer modul. *out_len = 0 jika tidak ada data. */
ec20_res_t ec20_sock_read(ec20_t *dev, int conn_id, void *buf, size_t max_len, size_t *out_len);
ec20_res_t ec20_sock_close(ec20_t *dev, int conn_id);
/** Cek dan hapus flag "ada data" dari URC recv. */
bool         ec20_sock_has_data(ec20_t *dev, int conn_id);
/** Cek flag "ditutup oleh remote". */
bool         ec20_sock_is_closed(ec20_t *dev, int conn_id);
#endif

/* ------------------------------------------------------------------------- */
/* HTTP(S)                                                                   */
/* ------------------------------------------------------------------------- */
#if EC20_CFG_USE_HTTP

typedef enum {
    EC20_HTTP_CT_FORM = 0,    /*!< application/x-www-form-urlencoded */
    EC20_HTTP_CT_TEXT = 1,    /*!< text/plain */
    EC20_HTTP_CT_OCTET = 2,   /*!< application/octet-stream */
    EC20_HTTP_CT_MULTIPART = 3,
    EC20_HTTP_CT_JSON = 4,    /*!< application/json */
} ec20_http_ct_t;

typedef struct {
    int     status;         /*!< Kode HTTP, mis. 200 */
    int32_t content_len;    /*!< -1 jika tidak diketahui */
} ec20_http_resp_t;

/** Konfigurasi HTTP: konteks PDP, SSL (ssl_ctx < 0 = tanpa SSL). */
ec20_res_t ec20_http_config(ec20_t *dev, int ctx_id, int ssl_ctx);
/** true: body di QHTTPGET/QHTTPPOST adalah request HTTP lengkap (request line + header + body), seperti fw-aws. */
/** Batalkan transaksi HTTP yang sedang berjalan (AT+QHTTPSTOP). */
ec20_res_t ec20_http_stop(ec20_t *dev);
ec20_res_t ec20_http_request_header(ec20_t *dev, bool enable);
ec20_res_t ec20_http_set_content_type(ec20_t *dev, ec20_http_ct_t ct);
ec20_res_t ec20_http_get(ec20_t *dev, const char *url, uint32_t timeout_s, ec20_http_resp_t *resp);
ec20_res_t ec20_http_post(ec20_t *dev, const char *url, const void *body, size_t len,
                              uint32_t timeout_s, ec20_http_resp_t *resp);
/** Baca body respons ke callback sink. content_len dari resp (boleh -1). */
ec20_res_t ec20_http_read(ec20_t *dev, int32_t content_len, ec20_data_fn fn, void *arg,
                              uint32_t timeout_s);
#endif

/* ------------------------------------------------------------------------- */
/* MQTT                                                                      */
/* ------------------------------------------------------------------------- */
#if EC20_CFG_USE_MQTT

typedef struct {
    int         ctx_id;         /*!< Konteks PDP, default 1 */
    int         version;        /*!< 3 = MQTT 3.1, 4 = MQTT 3.1.1 */
    int         keepalive_s;    /*!< 0..3600, default 120 */
    int         ssl_ctx;        /*!< < 0 = tanpa SSL */
    bool        clean_session;
} ec20_mqtt_cfg_t;

ec20_res_t ec20_mqtt_config(ec20_t *dev, int client, const ec20_mqtt_cfg_t *cfg);
ec20_res_t ec20_mqtt_open(ec20_t *dev, int client, const char *host, uint16_t port);
ec20_res_t ec20_mqtt_connect(ec20_t *dev, int client, const char *client_id,
                                 const char *user, const char *pass);
ec20_res_t ec20_mqtt_subscribe(ec20_t *dev, int client, int msg_id, const char *topic, int qos);
ec20_res_t ec20_mqtt_unsubscribe(ec20_t *dev, int client, int msg_id, const char *topic);
ec20_res_t ec20_mqtt_publish(ec20_t *dev, int client, int msg_id, int qos, bool retain,
                                 const char *topic, const void *payload, size_t len);
ec20_res_t ec20_mqtt_disconnect(ec20_t *dev, int client);
ec20_res_t ec20_mqtt_close(ec20_t *dev, int client);
#endif

/* ------------------------------------------------------------------------- */
/* SMS (text mode)                                                           */
/* ------------------------------------------------------------------------- */
#if EC20_CFG_USE_SMS
/** Set text mode, charset GSM, notifikasi +CMTI. */
ec20_res_t ec20_sms_init(ec20_t *dev);
ec20_res_t ec20_sms_send(ec20_t *dev, const char *number, const char *text);
ec20_res_t ec20_sms_read(ec20_t *dev, int index, char *number, size_t number_len,
                             char *text, size_t text_len);
ec20_res_t ec20_sms_delete(ec20_t *dev, int index);
/** Hapus semua SMS (AT+CMGD=1,4). */
ec20_res_t ec20_sms_delete_all(ec20_t *dev);
#endif

/* ------------------------------------------------------------------------- */
/* GNSS                                                                      */
/* ------------------------------------------------------------------------- */
#if EC20_CFG_USE_GNSS

typedef struct {
    char    utc[11];        /*!< hhmmss.sss */
    char    date[7];        /*!< ddmmyy */
    double  latitude;       /*!< derajat, negatif = selatan */
    double  longitude;      /*!< derajat, negatif = barat */
    float   hdop;
    float   altitude;       /*!< meter */
    int     fix;            /*!< 2 = 2D, 3 = 3D */
    float   cog;            /*!< course over ground, derajat */
    float   speed_kmh;
    int     nsat;
} ec20_gnss_loc_t;

ec20_res_t ec20_gnss_on(ec20_t *dev);
ec20_res_t ec20_gnss_off(ec20_t *dev);
/** Ambil posisi. Return EC20_ERR_CME dengan last_err 516 jika belum fix. */
ec20_res_t ec20_gnss_get_location(ec20_t *dev, ec20_gnss_loc_t *loc);
#endif

/* ------------------------------------------------------------------------- */
/* FILE (UFS/RAM)                                                            */
/* ------------------------------------------------------------------------- */
#if EC20_CFG_USE_FILE
/** Callback per entri file: nama dan ukuran. */
typedef void (*ec20_file_list_fn)(void *arg, const char *name, uint32_t size);

ec20_res_t ec20_file_list(ec20_t *dev, const char *pattern, ec20_file_list_fn fn, void *arg);
ec20_res_t ec20_file_delete(ec20_t *dev, const char *name);
/** Upload file (AT+QFUPL), mis. sertifikat CA "UFS:cacert.pem". */
ec20_res_t ec20_file_upload(ec20_t *dev, const char *name, const void *data, size_t len);
/** Baca seluruh isi file ke callback sink (AT+QFOPEN/QFREAD/QFCLOSE). */
ec20_res_t ec20_file_read(ec20_t *dev, const char *name, ec20_data_fn fn, void *arg);
#endif

/* ------------------------------------------------------------------------- */
/* Utilitas parsing (dipakai internal, juga berguna untuk perluasan)         */
/* ------------------------------------------------------------------------- */

/** Ambil field ke-n (0-based) dari daftar dipisah koma, menghormati tanda kutip. */
bool         ec20_field(const char *s, int n, char *out, size_t out_len);
/** Ambil field ke-n sebagai integer. */
bool         ec20_field_int(const char *s, int n, int32_t *out);
/** Lewati prefix "+XXX: " jika ada. */
const char  *ec20_skip_prefix(const char *line, const char *prefix);

#ifdef __cplusplus
}
#endif

#endif /* EC20_H */
