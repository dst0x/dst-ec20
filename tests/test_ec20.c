/**
 * \file    test_ec20.c
 * \brief   Unit test ec20 di PC dengan modem EC20 tiruan (tanpa hardware).
 *          Build: make test
 */
#include "ec20.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ------------------------------------------------------------------------- */
/* Modem tiruan                                                              */
/* ------------------------------------------------------------------------- */

static char     rxq[16384];     /* modem -> host */
static size_t   rxq_head, rxq_tail;
static char     txline[2048];   /* host -> modem */
static size_t   txlen;
static uint32_t tick;
static size_t   rx_chunk = 1;   /* byte per panggilan recv, uji fragmentasi */

/* Modem dalam mode data: menunggu N byte payload */
static size_t   data_expect;
static char     data_buf[2048];
static size_t   data_len;
static const char *data_reply;
static int      data_until_ctrlz;

static void push(const char *s, size_t len) {
    memcpy(&rxq[rxq_tail], s, len);
    rxq_tail += len;
}
static void pushs(const char *s) { push(s, strlen(s)); }

typedef struct {
    const char *cmd;        /* perintah persis (tanpa \r) */
    const char *reply;      /* balasan langsung */
    size_t reply_len;       /* 0 = strlen */
    size_t data_len;        /* >0: masuk mode data lalu kirim data_reply */
    const char *data_reply;
    int ctrlz;
} rule_t;

static const rule_t *rules;
static size_t nrules;
static char last_cmd[512];
static char last_data[2048];
static size_t last_data_len;

static void modem_cmd(const char *cmd) {
    { size_t l = strlen(cmd); if (l >= sizeof(last_cmd)) l = sizeof(last_cmd) - 1; memcpy(last_cmd, cmd, l); last_cmd[l] = 0; }
    for (size_t i = 0; i < nrules; ++i) {
        if (strcmp(rules[i].cmd, cmd) == 0) {
            const rule_t *r = &rules[i];
            push(r->reply, r->reply_len ? r->reply_len : strlen(r->reply));
            if (r->data_len > 0 || r->ctrlz) {
                data_expect = r->data_len;
                data_len = 0;
                data_reply = r->data_reply;
                data_until_ctrlz = r->ctrlz;
            }
            return;
        }
    }
    pushs("\r\nERROR\r\n");
}

static int32_t m_send(void *ctx, const uint8_t *d, size_t len) {
    (void)ctx;
    for (size_t i = 0; i < len; ++i) {
        if (data_expect > 0 || data_until_ctrlz) {
            if (data_until_ctrlz && d[i] == 0x1A) {
                data_until_ctrlz = 0;
                memcpy(last_data, data_buf, data_len); last_data_len = data_len;
                pushs(data_reply);
                continue;
            }
            data_buf[data_len++] = (char)d[i];
            if (!data_until_ctrlz && --data_expect == 0) {
                memcpy(last_data, data_buf, data_len); last_data_len = data_len;
                pushs(data_reply);
            }
            continue;
        }
        if (d[i] == '\r') {
            txline[txlen] = '\0';
            modem_cmd(txline);
            txlen = 0;
        } else {
            txline[txlen++] = (char)d[i];
        }
    }
    return (int32_t)len;
}

static int32_t m_recv(void *ctx, uint8_t *d, size_t max) {
    (void)ctx;
    size_t n = rxq_tail - rxq_head;
    if (n > max) n = max;
    if (n > rx_chunk) n = rx_chunk;
    memcpy(d, &rxq[rxq_head], n);
    rxq_head += n;
    if (rxq_head == rxq_tail) rxq_head = rxq_tail = 0;
    return (int32_t)n;
}

static uint32_t m_tick(void *ctx) { (void)ctx; return tick++; }

#define SET_RULES(r) do { rules = (r); nrules = sizeof(r) / sizeof((r)[0]); } while (0)

/* ------------------------------------------------------------------------- */
/* Event                                                                     */
/* ------------------------------------------------------------------------- */

static int ev_sock_recv = -1, ev_closed = -1, ev_ready, ev_sms = -1, ev_stat = -1;
static char ev_topic[64];
static uint8_t ev_payload[256];
static size_t ev_payload_len;

static void on_evt(ec20_t *dev, const ec20_evt_t *e, void *arg) {
    (void)arg;
    switch (e->type) {
    case EC20_EVT_READY: ev_ready = 1; break;
    case EC20_EVT_SOCK_RECV: ev_sock_recv = e->u.sock.conn_id; break;
    case EC20_EVT_SOCK_CLOSED: ev_closed = e->u.sock.conn_id; break;
    case EC20_EVT_SMS_RECV: ev_sms = e->u.sms.index; break;
    case EC20_EVT_MQTT_STAT: ev_stat = e->u.mqtt_stat.err; break;
    case EC20_EVT_MQTT_RECV:
        strcpy(ev_topic, e->u.mqtt_recv.topic);
        memcpy(ev_payload, e->u.mqtt_recv.payload, e->u.mqtt_recv.len);
        ev_payload_len = e->u.mqtt_recv.len;
        /* Perintah dari callback harus ditolak */
        if (ec20_cmd(dev, "AT", 10) != EC20_ERR_BUSY) { printf("callback tidak BUSY\n"); exit(1); }
        break;
    default: break;
    }
}

/* ------------------------------------------------------------------------- */
/* Test                                                                      */
/* ------------------------------------------------------------------------- */

static int fails, passes;
#define CHECK(c) do { if (c) { passes++; } else { fails++; printf("  GAGAL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static ec20_t dev;

static void sink_buf(void *arg, const uint8_t *d, size_t len) {
    char *b = (char *)arg;
    size_t l = strlen(b);
    memcpy(b + l, d, len);
    b[l + len] = '\0';
}

static const rule_t r_basic[] = {
    {"AT", "\r\nOK\r\n", 0, 0, NULL, 0},
    {"ATE0", "ATE0\r\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+CMEE=1", "\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QURCCFG=\"urcport\",\"uart1\"", "\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+GSN", "\r\n861234567890123\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QCCID", "\r\n+QCCID: 8962100012345678901F\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+CSQ", "\r\n+CSQ: 24,99\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+CPIN?", "\r\n+CPIN: READY\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+CREG?", "\r\n+CREG: 0,1\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+CGREG?", "\r\n+CGREG: 0,1\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+CEREG?", "\r\n+CEREG: 0,1\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+COPS?", "\r\n+COPS: 0,0,\"TELKOMSEL\",7\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QICSGP=1,1,\"internet\",\"\",\"\",0", "\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QIACT=1", "\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QIACT?", "\r\n+QIACT: 1,1,1,\"10.20.30.40\"\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+CMGR=3", "\r\n+CMGR: \"REC UNREAD\",\"+6281234567\",,\"26/12/07,11:00:00+28\"\r\nHalo\r\nbaris2\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QGPSLOC=2", "\r\n+QGPSLOC: 063416.400,-6.20000,106.81666,0.6,24.9,3,162.57,17.6,9.5,071226,07\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+CMGR=9", "\r\n+CME ERROR: 321\r\n", 0, 0, NULL, 0},
    {"AT+QLTS=1", "\r\n+QLTS: \"2026/12/07,04:39:30+28,0\"\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QLTS=2", "\r\n+QLTS: \"\"\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QNTP=1,\"pool.ntp.org\",123,1", "\r\nOK\r\n\r\n+QNTP: 0,\"2026/12/07,11:39:30+28\"\r\n", 0, 0, NULL, 0},
};

static void test_basic(void) {
    printf("[basic] init, info, jaringan, PDP, SMS, GNSS\n");
    SET_RULES(r_basic);
    char s[64];
    int rssi, ber, a, b, c, act;
    ec20_sim_t sim;
    CHECK(ec20_modem_init(&dev) == EC20_OK);
    CHECK(ec20_get_imei(&dev, s, sizeof(s)) == EC20_OK && strcmp(s, "861234567890123") == 0);
    CHECK(ec20_get_iccid(&dev, s, sizeof(s)) == EC20_OK && strcmp(s, "8962100012345678901F") == 0);
    CHECK(ec20_get_csq(&dev, &rssi, &ber) == EC20_OK && rssi == 24 && ber == 99);
    CHECK(ec20_sim_status(&dev, &sim) == EC20_OK && sim == EC20_SIM_READY);
    CHECK(ec20_net_reg_status(&dev, &a, &b, &c) == EC20_OK && a == 1 && b == 1 && c == 1);
    CHECK(ec20_net_wait_registered(&dev, 1000) == EC20_OK);
    CHECK(ec20_net_operator(&dev, s, sizeof(s), &act) == EC20_OK && strcmp(s, "TELKOMSEL") == 0 && act == 7);
    CHECK(ec20_pdp_config(&dev, 1, "internet", NULL, NULL, EC20_AUTH_NONE) == EC20_OK);
    CHECK(ec20_pdp_config(&dev, 1, "bad\"apn", NULL, NULL, EC20_AUTH_NONE) == EC20_ERR_PARAM);
    CHECK(ec20_pdp_activate(&dev, 1) == EC20_OK);
    CHECK(ec20_pdp_get_ip(&dev, 1, s, sizeof(s)) == EC20_OK && strcmp(s, "10.20.30.40") == 0);

    char num[24], txt[64];
    CHECK(ec20_sms_read(&dev, 3, num, sizeof(num), txt, sizeof(txt)) == EC20_OK);
    CHECK(strcmp(num, "+6281234567") == 0 && strcmp(txt, "Halo\nbaris2") == 0);
    CHECK(ec20_sms_read(&dev, 9, num, sizeof(num), txt, sizeof(txt)) == EC20_ERR_CME && dev.last_err == 321);

    ec20_gnss_loc_t loc;
    CHECK(ec20_gnss_get_location(&dev, &loc) == EC20_OK);
    CHECK(loc.latitude < -6.19 && loc.latitude > -6.21 && loc.longitude > 106.8 && loc.fix == 3 && loc.nsat == 7);
    CHECK(strcmp(loc.date, "071226") == 0);

    CHECK(ec20_cmd(&dev, "AT+UNKNOWN", 100) == EC20_ERR);

    /* Waktu: QLTS=1 sudah GMT, QNTP waktu lokal + zona */
    char tm[40];
    uint32_t ut = 0;
    CHECK(ec20_get_network_time(&dev, 1, tm, sizeof(tm)) == EC20_OK && strcmp(tm, "2026/12/07,04:39:30+28") == 0);
    CHECK(ec20_time_to_unix(tm, false, &ut) && ut == 1796618370u);
    CHECK(ec20_get_network_time(&dev, 2, tm, sizeof(tm)) == EC20_ERR);
    CHECK(ec20_ntp_sync(&dev, 1, "pool.ntp.org", 1000, tm, sizeof(tm)) == EC20_OK);
    CHECK(ec20_time_to_unix(tm, true, &ut) && ut == 1796618370u);
    CHECK(ec20_time_to_unix("26/12/07,11:39:30+28", true, &ut) && ut == 1796618370u);
    CHECK(ec20_time_to_unix("1970/01/01,00:00:00-04", true, &ut) && ut == 3600u);
    CHECK(!ec20_time_to_unix("2026/13/07,11:39:30", false, &ut));
}

/* Data biner berisi "\r\nOK\r\n" untuk memastikan mode raw tidak tertipu */
static const char bin7[] = "A\r\nOK\r\nZ";

static const rule_t r_sock[] = {
    {"AT+QIOPEN=1,0,\"TCP\",\"example.com\",80,0,0", "\r\nOK\r\n\r\n+QIOPEN: 0,0\r\n", 0, 0, NULL, 0},
    {"AT+QIOPEN=1,1,\"TCP\",\"bad.host\",80,0,0", "\r\nOK\r\n\r\n+QIOPEN: 1,565\r\n", 0, 0, NULL, 0},
    {"AT+QISEND=0,5", "\r\n> ", 0, 5, "\r\nSEND OK\r\n", 0},
    /* URC recv datang di tengah perintah, sebelum OK */
    {"AT+QIRD=0,64", "\r\n+QIURC: \"recv\",0\r\n+QIRD: 8\r\nA\r\nOK\r\nZ\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QIRD=0,100", "\r\n+QIRD: 0\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QICLOSE=0,10", "\r\nOK\r\n", 0, 0, NULL, 0},
};

static void test_sock(void) {
    printf("[socket] open, send, URC, read biner, close\n");
    SET_RULES(r_sock);
    char buf[64];
    size_t n = 0;
    CHECK(ec20_sock_open(&dev, 1, 0, EC20_SOCK_TCP, "example.com", 80, 1000) == EC20_OK);
    CHECK(ec20_sock_open(&dev, 1, 1, EC20_SOCK_TCP, "bad.host", 80, 1000) == EC20_ERR_RESULT && dev.last_err == 565);
    CHECK(ec20_sock_send(&dev, 0, "hello", 5) == EC20_OK);
    CHECK(last_data_len == 5 && memcmp(last_data, "hello", 5) == 0);

    /* URC dari modul saat idle */
    pushs("\r\n+QIURC: \"recv\",0\r\n");
    ev_sock_recv = -1;
    ec20_process(&dev);
    CHECK(ev_sock_recv == 0);
    CHECK(ec20_sock_has_data(&dev, 0) == true);
    CHECK(ec20_sock_has_data(&dev, 0) == false);

    ev_sock_recv = -1;
    CHECK(ec20_sock_read(&dev, 0, buf, sizeof(buf), &n) == EC20_OK);
    CHECK(n == 8 && memcmp(buf, bin7, 8) == 0);
    CHECK(ev_sock_recv == 0);
    CHECK(ec20_sock_read(&dev, 0, buf, 100, &n) == EC20_OK && n == 0);

    pushs("\r\n+QIURC: \"closed\",0\r\n");
    ec20_process(&dev);
    CHECK(ev_closed == 0 && ec20_sock_is_closed(&dev, 0));
    CHECK(ec20_sock_close(&dev, 0) == EC20_OK && !ec20_sock_is_closed(&dev, 0));
}

static const rule_t r_http[] = {
    {"AT+QHTTPURL=22,10", "\r\nCONNECT\r\n", 0, 22, "\r\nOK\r\n", 0},
    {"AT+QHTTPGET=30", "\r\nOK\r\n\r\n+QHTTPGET: 0,200,11\r\n", 0, 0, NULL, 0},
    {"AT+QHTTPREAD=30", "\r\nCONNECT\r\nhello\r\nOK\r\n\r\nOK\r\n\r\n+QHTTPREAD: 0\r\n", 0, 0, NULL, 0},
    {"AT+QHTTPPOST=7,15,30", "\r\nCONNECT\r\n", 0, 7, "\r\nOK\r\n\r\n+QHTTPPOST: 0,201\r\n", 0},
    {"AT+QHTTPREAD=31", "\r\nCONNECT\r\n{\"ok\":1}\r\nOK\r\n\r\n+QHTTPREAD: 0\r\n", 0, 0, NULL, 0},
};

static void test_http(void) {
    printf("[http] GET dengan content-length, POST tanpa content-length\n");
    SET_RULES(r_http);
    ec20_http_resp_t resp;
    char body[128] = "";
    CHECK(ec20_http_get(&dev, "http://example.com/abc", 30, &resp) == EC20_OK);
    CHECK(strcmp(last_data, "http://example.com/abc") == 0);
    CHECK(resp.status == 200 && resp.content_len == 11);
    CHECK(ec20_http_read(&dev, resp.content_len, sink_buf, body, 30) == EC20_OK);
    CHECK(strcmp(body, "hello\r\nOK\r\n") == 0);

    body[0] = '\0';
    CHECK(ec20_http_post(&dev, "http://example.com/abc", "{\"a\":1}", 7, 30, &resp) == EC20_OK);
    CHECK(resp.status == 201 && resp.content_len == -1);
    CHECK(ec20_http_read(&dev, -1, sink_buf, body, 31) == EC20_OK);
    CHECK(strcmp(body, "{\"ok\":1}") == 0);
}

static const rule_t r_mqtt[] = {
    {"AT+QMTOPEN=0,\"broker.hivemq.com\",1883", "\r\nOK\r\n\r\n+QMTOPEN: 0,0\r\n", 0, 0, NULL, 0},
    {"AT+QMTCONN=0,\"ec20\"", "\r\nOK\r\n\r\n+QMTCONN: 0,0,0\r\n", 0, 0, NULL, 0},
    {"AT+QMTCONN=0,\"x\",\"u\",\"p\"", "\r\nOK\r\n\r\n+QMTCONN: 0,0,4\r\n", 0, 0, NULL, 0},
    {"AT+QMTSUB=0,1,\"dev/cmd\",1", "\r\nOK\r\n\r\n+QMTSUB: 0,1,0,1\r\n", 0, 0, NULL, 0},
    {"AT+QMTPUBEX=0,0,0,0,\"dev/up\",4", "\r\n> ", 0, 4, "\r\nOK\r\n\r\n+QMTPUBEX: 0,0,0\r\n", 0},
};

static void test_mqtt(void) {
    printf("[mqtt] open, connect, sub, pub, URC payload dengan CRLF/kutip\n");
    SET_RULES(r_mqtt);
    CHECK(ec20_mqtt_open(&dev, 0, "broker.hivemq.com", 1883) == EC20_OK);
    CHECK(ec20_mqtt_connect(&dev, 0, "ec20", NULL, NULL) == EC20_OK);
    CHECK(ec20_mqtt_connect(&dev, 0, "x", "u", "p") == EC20_ERR_RESULT && dev.last_err == 4);
    CHECK(ec20_mqtt_subscribe(&dev, 0, 1, "dev/cmd", 1) == EC20_OK);
    CHECK(ec20_mqtt_publish(&dev, 0, 5, 0, false, "dev/up", "ping", 4) == EC20_OK);
    CHECK(memcmp(last_data, "ping", 4) == 0);

    pushs("\r\n+QMTRECV: 0,1,\"dev/cmd\",12,\"a,\"b\"\r\nc\r\nOK\"\r\n");
    ec20_process(&dev);
    CHECK(strcmp(ev_topic, "dev/cmd") == 0);
    CHECK(ev_payload_len == 12 && memcmp(ev_payload, "a,\"b\"\r\nc\r\nOK", 12) == 0);

    pushs("\r\n+QMTSTAT: 0,1\r\n");
    ec20_process(&dev);
    CHECK(ev_stat == 1);
}

static const rule_t r_misc[] = {
    {"AT+CMGS=\"+6281234567\"", "\r\n> ", 0, 0, "\r\n+CMGS: 12\r\n\r\nOK\r\n", 1},
    {"AT+QFOPEN=\"UFS:a.txt\",2", "\r\n+QFOPEN: 1027\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QFREAD=1027,1024", "\r\nCONNECT 6\r\nab\r\ncd\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QFCLOSE=1027", "\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+QFUPL=\"UFS:ca.pem\",3,60", "\r\nCONNECT\r\n", 0, 3, "\r\n+QFUPL: 3,abcd\r\n\r\nOK\r\n", 0},
    {"AT+QFLST=\"*\"", "\r\n+QFLST: \"UFS:a.txt\",6\r\n+QFLST: \"UFS:ca.pem\",3\r\n\r\nOK\r\n", 0, 0, NULL, 0},
    {"AT+SLOW", "", 0, 0, NULL, 0},
};

static int nfiles;
static void on_file(void *arg, const char *name, uint32_t size) { (void)arg; (void)name; nfiles += (int)size; }

static void test_misc(void) {
    printf("[misc] SMS kirim, file read/upload/list, timeout, URC idle\n");
    SET_RULES(r_misc);
    char body[64] = "";
    CHECK(ec20_sms_send(&dev, "+6281234567", "Tes ec20") == EC20_OK);
    CHECK(last_data_len == 8 && memcmp(last_data, "Tes ec20", 8) == 0);
    CHECK(ec20_file_read(&dev, "UFS:a.txt", sink_buf, body) == EC20_OK && strcmp(body, "ab\r\ncd") == 0);
    CHECK(ec20_file_upload(&dev, "UFS:ca.pem", "xyz", 3) == EC20_OK);
    nfiles = 0;
    CHECK(ec20_file_list(&dev, NULL, on_file, NULL) == EC20_OK && nfiles == 9);
    CHECK(ec20_cmd(&dev, "AT+SLOW", 50) == EC20_ERR_TIMEOUT);

    pushs("\r\nRDY\r\n\r\n+CMTI: \"SM\",4\r\n");
    ec20_process(&dev);
    CHECK(ev_ready == 1 && ev_sms == 4);
}

int main(void) {
    ec20_hal_t hal = {0};
    hal.send = m_send;
    hal.recv = m_recv;
    hal.get_tick_ms = m_tick;
    for (int pass = 0; pass < 2; ++pass) {
        rx_chunk = pass == 0 ? 1 : 64;  /* byte per byte, lalu blok */
        printf("== rx_chunk=%zu ==\n", rx_chunk);
        ec20_init(&dev, &hal, on_evt, NULL);
        test_basic();
        test_sock();
        test_http();
        test_mqtt();
        test_misc();
    }
    printf("\n%d lulus, %d gagal\n", passes, fails);
    return fails ? 1 : 0;
}
