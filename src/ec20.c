/**
 * \file    ec20.c
 * \brief   Core ec20: parser AT, eksekusi perintah, dispatch URC, utilitas.
 *
 * SPDX-License-Identifier: MIT
 */
#include "ec20.h"
#include "ec20_priv.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>

/* ------------------------------------------------------------------------- */
/* Utilitas string                                                           */
/* ------------------------------------------------------------------------- */

bool ec20_starts_with(const char *s, const char *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

void ec20_strlcpy(char *dst, const char *src, size_t len) {
    if (dst == NULL || len == 0) {
        return;
    }
    size_t i = 0;
    if (src != NULL) {
        for (; i + 1 < len && src[i] != '\0'; ++i) {
            dst[i] = src[i];
        }
    }
    dst[i] = '\0';
}

const char *ec20_skip_prefix(const char *line, const char *prefix) {
    if (prefix != NULL && ec20_starts_with(line, prefix)) {
        line += strlen(prefix);
    } else if (line[0] == '+') {
        const char *c = strchr(line, ':');
        if (c != NULL) {
            line = c + 1;
        }
    }
    while (*line == ' ') {
        ++line;
    }
    return line;
}

bool ec20_field(const char *s, int n, char *out, size_t out_len) {
    if (s == NULL) {
        return false;
    }
    /* Lewati "+XXX:" bila ada */
    if (s[0] == '+') {
        const char *c = strchr(s, ':');
        if (c != NULL) {
            s = c + 1;
        }
    }
    while (*s == ' ') {
        ++s;
    }
    int idx = 0;
    bool inq = false;
    const char *start = s;
    for (const char *p = s;; ++p) {
        if (*p == '"') {
            inq = !inq;
        }
        if ((*p == ',' && !inq) || *p == '\0') {
            if (idx == n) {
                const char *b = start;
                const char *e = p;
                while (b < e && *b == ' ') ++b;
                while (e > b && e[-1] == ' ') --e;
                if (e - b >= 2 && *b == '"' && e[-1] == '"') {
                    ++b;
                    --e;
                }
                if (out != NULL && out_len > 0) {
                    size_t l = (size_t)(e - b);
                    if (l >= out_len) {
                        l = out_len - 1;
                    }
                    memcpy(out, b, l);
                    out[l] = '\0';
                }
                return true;
            }
            if (*p == '\0') {
                return false;
            }
            ++idx;
            start = p + 1;
        }
    }
}

bool ec20_field_int(const char *s, int n, int32_t *out) {
    char tmp[16];
    if (!ec20_field(s, n, tmp, sizeof(tmp)) || tmp[0] == '\0') {
        return false;
    }
    char *end;
    long v = strtol(tmp, &end, 0);
    if (end == tmp) {
        return false;
    }
    if (out != NULL) {
        *out = (int32_t)v;
    }
    return true;
}

/* ------------------------------------------------------------------------- */
/* Dispatch URC                                                              */
/* ------------------------------------------------------------------------- */

static void emit(ec20_t *dev, ec20_evt_t *e) {
    if (dev->evt_fn != NULL) {
        bool prev = dev->in_process;
        dev->in_process = true;
        dev->evt_fn(dev, e, dev->evt_arg);
        dev->in_process = prev;
    }
}

static void dispatch_urc(ec20_t *dev, const char *line) {
    ec20_evt_t e;
    memset(&e, 0, sizeof(e));
    char tmp[32];
    int32_t a = 0, b = -1;

    if (strcmp(line, "RDY") == 0) {
        dev->ready = true;
        e.type = EC20_EVT_READY;
    } else if (strcmp(line, "POWERED DOWN") == 0) {
        dev->ready = false;
        e.type = EC20_EVT_POWERED_DOWN;
    } else if (ec20_starts_with(line, "+CPIN:")) {
        e.type = EC20_EVT_SIM_STATE;
        e.u.sim.state = ec20_skip_prefix(line, "+CPIN:");
    } else if (ec20_starts_with(line, "+CREG:") || ec20_starts_with(line, "+CGREG:")
               || ec20_starts_with(line, "+CEREG:")) {
        e.type = EC20_EVT_NET_REG;
        ec20_field_int(line, 0, &a);
        e.u.net.stat = (int)a;
    } else if (ec20_starts_with(line, "+QIURC:")) {
        ec20_field(line, 0, tmp, sizeof(tmp));
        ec20_field_int(line, 1, &a);
        if (strcmp(tmp, "recv") == 0) {
            e.type = EC20_EVT_SOCK_RECV;
            if (!ec20_field_int(line, 2, &b)) {
                b = -1;
            }
            if (a >= 0 && a < 16) {
                dev->sock_pending |= (uint16_t)(1u << a);
            }
            e.u.sock.conn_id = (int)a;
            e.u.sock.len = (int)b;
        } else if (strcmp(tmp, "closed") == 0) {
            e.type = EC20_EVT_SOCK_CLOSED;
            if (a >= 0 && a < 16) {
                dev->sock_closed |= (uint16_t)(1u << a);
            }
            e.u.sock.conn_id = (int)a;
            e.u.sock.len = -1;
        } else if (strcmp(tmp, "pdpdeact") == 0) {
            e.type = EC20_EVT_PDP_DEACT;
            e.u.pdp.ctx_id = (int)a;
        } else {
            e.type = EC20_EVT_UNKNOWN_URC;
            e.u.urc.line = line;
        }
    } else if (ec20_starts_with(line, "+QMTRECV:")) {
        char *topic = dev->mqtt_topic;
        int32_t cl = 0, mid = 0;
        ec20_field_int(line, 0, &cl);
        ec20_field_int(line, 1, &mid);
        ec20_field(line, 2, topic, sizeof(dev->mqtt_topic));
        e.type = EC20_EVT_MQTT_RECV;
        e.u.mqtt_recv.client = (int)cl;
        e.u.mqtt_recv.msg_id = (int)mid;
        e.u.mqtt_recv.topic = topic;
        if (!dev->mqtt_payload_raw) {
            /* Format tanpa panjang: +QMTRECV: c,id,"topic","payload" */
            char *p = (char *)dev->mqtt_payload;
            if (!ec20_field(line, 3, p, sizeof(dev->mqtt_payload))) {
                p[0] = '\0';
            }
            dev->mqtt_payload_len = strlen(p);
        }
        e.u.mqtt_recv.payload = dev->mqtt_payload;
        e.u.mqtt_recv.len = dev->mqtt_payload_len;
        dev->mqtt_payload_raw = false;
    } else if (ec20_starts_with(line, "+QMTSTAT:")) {
        e.type = EC20_EVT_MQTT_STAT;
        ec20_field_int(line, 0, &a);
        ec20_field_int(line, 1, &b);
        e.u.mqtt_stat.client = (int)a;
        e.u.mqtt_stat.err = (int)b;
    } else if (ec20_starts_with(line, "+CMTI:")) {
        char *mem = dev->sms_mem;
        e.type = EC20_EVT_SMS_RECV;
        ec20_field(line, 0, mem, sizeof(dev->sms_mem));
        ec20_field_int(line, 1, &a);
        e.u.sms.mem = mem;
        e.u.sms.index = (int)a;
    } else if (strcmp(line, "RING") == 0 || ec20_starts_with(line, "+CLIP:")) {
        e.type = EC20_EVT_RING;
    } else {
        e.type = EC20_EVT_UNKNOWN_URC;
        e.u.urc.line = line;
    }
    emit(dev, &e);
}

/* ------------------------------------------------------------------------- */
/* Penanganan baris                                                          */
/* ------------------------------------------------------------------------- */

static void finish(ec20_t *dev, ec20_res_t res) {
    if (!dev->cmd_done) {
        dev->cmd_res = res;
        dev->cmd_done = true;
    }
}

static void handle_line(ec20_t *dev, char *line) {
    while (*line == ' ') {
        ++line;
    }
    if (*line == '\0') {
        return;
    }
    EC20_DEBUG("[EC20] < %s\r\n", line);

    const ec20_cmd_t *c = dev->cur;
    if (c != NULL) {
        if (c->expect != NULL && !dev->expect_seen && ec20_starts_with(line, c->expect)) {
            if (c->expect_buf != NULL) {
                ec20_strlcpy(c->expect_buf, line, c->expect_len);
            }
            dev->expect_seen = true;
            return;
        }
        if (!dev->cmd_done) {
            if (strcmp(line, "OK") == 0 || strcmp(line, "SEND OK") == 0) {
                finish(dev, EC20_OK);
                return;
            } else if (strcmp(line, "ERROR") == 0) {
                finish(dev, EC20_ERR);
                return;
            } else if (ec20_starts_with(line, "+CME ERROR:")) {
                dev->last_err = atoi(ec20_skip_prefix(line, "+CME ERROR:"));
                finish(dev, EC20_ERR_CME);
                return;
            } else if (ec20_starts_with(line, "+CMS ERROR:")) {
                dev->last_err = atoi(ec20_skip_prefix(line, "+CMS ERROR:"));
                finish(dev, EC20_ERR_CMS);
                return;
            } else if (strcmp(line, "SEND FAIL") == 0) {
                finish(dev, EC20_ERR_SEND_FAIL);
                return;
            } else if (strcmp(line, "NO CARRIER") == 0) {
                finish(dev, EC20_ERR_NO_CARRIER);
                return;
            }
            if (c->prompt == EC20_PROMPT_CONNECT && !dev->prompt_seen
                && ec20_starts_with(line, "CONNECT")) {
                dev->prompt_seen = true;
                return;
            }
            if (c->line_fn != NULL && c->line_fn(dev, line, c->line_arg)) {
                return;
            }
        }
    }
    dispatch_urc(dev, line);
}

static void mqtt_payload_sink(void *arg, const uint8_t *data, size_t len) {
    ec20_t *dev = (ec20_t *)arg;
    size_t room = sizeof(dev->mqtt_payload) - dev->mqtt_payload_len;
    if (len > room) {
        len = room;
    }
    memcpy(&dev->mqtt_payload[dev->mqtt_payload_len], data, len);
    dev->mqtt_payload_len += len;
}

/* Deteksi +QMTRECV: c,id,"topic",len,"  -> payload dibaca mentah sepanjang len */
static void check_mqtt_midline(ec20_t *dev) {
    if (dev->line_len < 10 || strncmp(dev->line, "+QMTRECV:", 9) != 0) {
        return;
    }
    int commas = 0, quotes = 0;
    for (size_t i = 0; i < dev->line_len; ++i) {
        if (dev->line[i] == '"') {
            ++quotes;
        } else if (dev->line[i] == ',' && (quotes & 1) == 0) {
            ++commas;
        }
    }
    if (commas == 4 && (quotes & 1) == 1) {
        int32_t len = 0;
        dev->line[dev->line_len] = '\0';
        if (ec20_field_int(dev->line, 3, &len) && len >= 0) {
            dev->mqtt_payload_len = 0;
            dev->mqtt_payload_raw = true;
            if (len > 0) {
                ec20_raw_begin(dev, EC20_RAW_LEN, (size_t)len, mqtt_payload_sink, dev);
            }
        }
    }
}

void ec20_raw_begin(ec20_t *dev, ec20_raw_mode_t mode, size_t len,
                      ec20_data_fn fn, void *arg) {
    dev->raw_mode = mode;
    dev->raw_remaining = len;
    dev->raw_fn = fn;
    dev->raw_arg = arg;
    dev->raw_win_len = 0;
    if (mode == EC20_RAW_LEN && len == 0) {
        dev->raw_mode = EC20_RAW_NONE;
    }
}

static const uint8_t ok_term[6] = {'\r', '\n', 'O', 'K', '\r', '\n'};

void ec20_input(ec20_t *dev, const uint8_t *data, size_t len) {
    size_t i = 0;
    while (i < len) {
        if (dev->raw_mode == EC20_RAW_LEN) {
            size_t n = len - i;
            if (n > dev->raw_remaining) {
                n = dev->raw_remaining;
            }
            if (dev->raw_fn != NULL) {
                dev->raw_fn(dev->raw_arg, &data[i], n);
            }
            i += n;
            dev->raw_remaining -= n;
            if (dev->raw_remaining == 0) {
                dev->raw_mode = EC20_RAW_NONE;
            }
            continue;
        }
        if (dev->raw_mode == EC20_RAW_UNTIL_OK) {
            /* Jendela geser 6 byte untuk mendeteksi "\r\nOK\r\n" */
            dev->raw_win[dev->raw_win_len++] = data[i++];
            /* Pastikan jendela adalah prefix dari terminator, jika tidak keluarkan byte depan */
            while (dev->raw_win_len > 0 && memcmp(dev->raw_win, ok_term, dev->raw_win_len) != 0) {
                if (dev->raw_fn != NULL) {
                    dev->raw_fn(dev->raw_arg, dev->raw_win, 1);
                }
                memmove(dev->raw_win, dev->raw_win + 1, --dev->raw_win_len);
            }
            if (dev->raw_win_len == sizeof(ok_term)) {
                dev->raw_mode = EC20_RAW_NONE;
                dev->raw_win_len = 0;
                char ok[] = "OK";
                handle_line(dev, ok);
            }
            continue;
        }

        uint8_t ch = data[i++];
        if (dev->skip_space) {
            dev->skip_space = false;
            if (ch == ' ') {
                continue;
            }
        }
        if (ch == '\r') {
            continue;
        }
        if (ch == '\n') {
            if (dev->line_len > 0 && !dev->line_overflow) {
                dev->line[dev->line_len] = '\0';
                handle_line(dev, dev->line);
            }
            dev->line_len = 0;
            dev->line_overflow = false;
            continue;
        }
        if (dev->line_len + 1 < sizeof(dev->line)) {
            dev->line[dev->line_len++] = (char)ch;
        } else {
            dev->line_overflow = true;
        }
        /* Prompt "> " untuk QISEND/CMGS/QMTPUBEX (tidak diakhiri CRLF) */
        if (ch == '>' && dev->line_len == 1 && dev->cur != NULL
            && dev->cur->prompt == EC20_PROMPT_GT && !dev->prompt_seen) {
            dev->prompt_seen = true;
            dev->line_len = 0;
            dev->skip_space = true;
            continue;
        }
        if (ch == '"') {
            check_mqtt_midline(dev);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Eksekusi perintah                                                         */
/* ------------------------------------------------------------------------- */

static void poll_rx(ec20_t *dev) {
    uint8_t buf[EC20_CFG_RX_CHUNK];
    int32_t n;
    while ((n = dev->hal.recv(dev->hal.ctx, buf, sizeof(buf))) > 0) {
        ec20_input(dev, buf, (size_t)n);
    }
}

static uint32_t now(ec20_t *dev) {
    return dev->hal.get_tick_ms(dev->hal.ctx);
}

/* Tunggu sampai *flag true atau timeout. Return true jika flag tercapai. */
static bool wait_flag(ec20_t *dev, volatile bool *flag, volatile bool *abort_flag, uint32_t timeout) {
    uint32_t start = now(dev);
    for (;;) {
        poll_rx(dev);
        if (*flag) {
            return true;
        }
        if (abort_flag != NULL && *abort_flag) {
            return false;
        }
        if ((uint32_t)(now(dev) - start) >= timeout) {
            return false;
        }
        if (dev->hal.idle != NULL) {
            dev->hal.idle(dev->hal.ctx);
        }
    }
}

ec20_res_t ec20_send_raw(ec20_t *dev, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    while (len > 0) {
        int32_t n = dev->hal.send(dev->hal.ctx, p, len);
        if (n <= 0) {
            return EC20_ERR_HAL;
        }
        p += n;
        len -= (size_t)n;
    }
    return EC20_OK;
}

void ec20_delay(ec20_t *dev, uint32_t ms) {
    if (dev->hal.delay_ms != NULL) {
        dev->hal.delay_ms(dev->hal.ctx, ms);
    } else {
        uint32_t start = now(dev);
        while ((uint32_t)(now(dev) - start) < ms) {
            poll_rx(dev);
        }
    }
}

ec20_res_t ec20_exec(ec20_t *dev, const ec20_cmd_t *c) {
    if (dev == NULL || c == NULL || c->cmd == NULL) {
        return EC20_ERR_PARAM;
    }
    if (dev->hal.lock != NULL) {
        dev->hal.lock(dev->hal.ctx);    /* RTOS: mutex sebaiknya rekursif (mis. ThreadX TX_MUTEX) */
    }
    if (dev->cur != NULL || dev->in_process) {  /* in_process: dipanggil dari callback event */
        if (dev->hal.unlock != NULL) {
            dev->hal.unlock(dev->hal.ctx);
        }
        return EC20_ERR_BUSY;
    }

    /* Habiskan data/URC yang tertunda sebelum mulai */
    poll_rx(dev);

    dev->cur = c;
    dev->cmd_done = false;
    dev->prompt_seen = false;
    dev->expect_seen = false;
    dev->cmd_res = EC20_ERR_TIMEOUT;
    dev->last_err = 0;

    EC20_DEBUG("[EC20] > %s\r\n", c->cmd);
    ec20_res_t res = ec20_send_raw(dev, c->cmd, strlen(c->cmd));
    if (res == EC20_OK) {
        res = ec20_send_raw(dev, "\r", 1);
    }
    if (res != EC20_OK) {
        goto out;
    }

    if (c->prompt != EC20_PROMPT_NONE) {
        if (!wait_flag(dev, &dev->prompt_seen, &dev->cmd_done, c->timeout)) {
            res = dev->cmd_done ? dev->cmd_res : EC20_ERR_TIMEOUT;
            goto out;
        }
        if (c->data != NULL && c->data_len > 0) {
            res = ec20_send_raw(dev, c->data, c->data_len);
        }
        if (res == EC20_OK && c->data_term >= 0) {
            uint8_t t = (uint8_t)c->data_term;
            res = ec20_send_raw(dev, &t, 1);
        }
        if (res != EC20_OK) {
            goto out;
        }
    }

    if (!wait_flag(dev, &dev->cmd_done, NULL, c->timeout)) {
        res = EC20_ERR_TIMEOUT;
        goto out;
    }
    res = dev->cmd_res;

    if (res == EC20_OK && c->expect != NULL) {
        if (!wait_flag(dev, &dev->expect_seen, NULL, c->expect_timeout)) {
            res = EC20_ERR_TIMEOUT;
        }
    }

out:
    dev->cur = NULL;
    if (dev->raw_mode != EC20_RAW_NONE && res != EC20_OK) {
        dev->raw_mode = EC20_RAW_NONE; /* jangan biarkan parser terjebak di mode mentah */
    }
    if (dev->hal.unlock != NULL) {
        dev->hal.unlock(dev->hal.ctx);
    }
    if (res != EC20_OK) {
        EC20_DEBUG("[EC20] ! %s -> res=%d err=%d\r\n", c->cmd, (int)res, dev->last_err);
    }
    return res;
}

ec20_res_t ec20_cmd(ec20_t *dev, const char *cmd, uint32_t timeout) {
    ec20_cmd_t c;
    memset(&c, 0, sizeof(c));
    c.cmd = cmd;
    c.timeout = timeout;
    c.data_term = -1;
    return ec20_exec(dev, &c);
}

typedef struct {
    const char *prefix;
    char *out;
    size_t len;
    bool found;
} query_ctx_t;

static bool query_line(ec20_t *dev, const char *line, void *arg) {
    (void)dev;
    query_ctx_t *q = (query_ctx_t *)arg;
    if (q->found) {
        return false;
    }
    if (q->prefix == NULL) {
        /* Tanpa prefix: ambil baris pertama yang bukan URC dikenal (mis. AT+GSN) */
        if (line[0] == '+') {
            return false;
        }
    } else if (!ec20_starts_with(line, q->prefix)) {
        return false;
    }
    ec20_strlcpy(q->out, line, q->len);
    q->found = true;
    return true;
}

ec20_res_t ec20_cmd_query(ec20_t *dev, const char *cmd, const char *prefix,
                              char *out, size_t out_len, uint32_t timeout) {
    query_ctx_t q = {prefix, out, out_len, false};
    ec20_cmd_t c;
    memset(&c, 0, sizeof(c));
    c.cmd = cmd;
    c.timeout = timeout;
    c.line_fn = query_line;
    c.line_arg = &q;
    c.data_term = -1;
    if (out != NULL && out_len > 0) {
        out[0] = '\0';
    }
    ec20_res_t res = ec20_exec(dev, &c);
    if (res == EC20_OK && !q.found) {
        res = EC20_ERR_PARSE;
    }
    return res;
}

ec20_res_t ec20_cmdf(ec20_t *dev, uint32_t timeout, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(dev->cmdbuf, sizeof(dev->cmdbuf), fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sizeof(dev->cmdbuf)) {
        return EC20_ERR_PARAM;
    }
    return ec20_cmd(dev, dev->cmdbuf, timeout);
}

const char *ec20_fmt(ec20_t *dev, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(dev->cmdbuf, sizeof(dev->cmdbuf), fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sizeof(dev->cmdbuf)) {
        return NULL;
    }
    return dev->cmdbuf;
}

/* ------------------------------------------------------------------------- */
/* Init & process                                                            */
/* ------------------------------------------------------------------------- */

ec20_res_t ec20_init(ec20_t *dev, const ec20_hal_t *hal, ec20_evt_fn evt_fn, void *evt_arg) {
    if (dev == NULL || hal == NULL || hal->send == NULL || hal->recv == NULL || hal->get_tick_ms == NULL) {
        return EC20_ERR_PARAM;
    }
    memset(dev, 0, sizeof(*dev));
    dev->hal = *hal;
    dev->evt_fn = evt_fn;
    dev->evt_arg = evt_arg;
    return EC20_OK;
}

void ec20_process(ec20_t *dev) {
    if (dev->in_process) {
        return;
    }
    if (dev->hal.lock != NULL) {
        dev->hal.lock(dev->hal.ctx);
    }
    if (dev->cur == NULL) {
        poll_rx(dev);
    }
    if (dev->hal.unlock != NULL) {
        dev->hal.unlock(dev->hal.ctx);
    }
}
