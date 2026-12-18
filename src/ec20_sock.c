/**
 * \file    ec20_sock.c
 * \brief   Socket TCP/UDP via AT+QIOPEN/QISEND/QIRD/QICLOSE (buffer access mode).
 *
 * SPDX-License-Identifier: MIT
 */
#include "ec20.h"
#include "ec20_priv.h"
#include <string.h>

#if EC20_CFG_USE_SOCKET

static bool id_ok(int id) {
    return id >= 0 && id < EC20_CFG_MAX_SOCKETS && id < 16;
}

ec20_res_t ec20_sock_open(ec20_t *dev, int ctx_id, int conn_id, ec20_sock_type_t type,
                              const char *host, uint16_t port, uint32_t timeout_ms) {
    char line[32];
    if (!id_ok(conn_id) || !ec20_str_ok(host)) {
        return EC20_ERR_PARAM;
    }
    dev->sock_pending &= (uint16_t)~(1u << conn_id);
    dev->sock_closed &= (uint16_t)~(1u << conn_id);

    ec20_cmd_t c;
    /* AT+QIOPEN=<ctx>,<id>,"TCP"/"UDP","<host>",<port>,0,0  (local port 0, access mode 0 = buffer) */
    ec20_cmd_init(&c, ec20_fmt(dev, "AT+QIOPEN=%d,%d,\"%s\",\"%s\",%u,0,0", ctx_id, conn_id,
                                   type == EC20_SOCK_UDP ? "UDP" : "TCP", host, (unsigned)port),
                    EC20_CFG_DEFAULT_TIMEOUT * 5);
    c.expect = "+QIOPEN:";
    c.expect_buf = line;
    c.expect_len = sizeof(line);
    c.expect_timeout = timeout_ms;
    ec20_res_t res = ec20_exec(dev, &c);
    if (res == EC20_OK) {
        int32_t id = -1, err = -1;
        ec20_field_int(line, 0, &id);
        ec20_field_int(line, 1, &err);
        if (id != conn_id || err != 0) {
            dev->last_err = (int)err;   /* mis. 563 = socket sudah dipakai, 565 = DNS gagal */
            res = EC20_ERR_RESULT;
        }
    }
    return res;
}

ec20_res_t ec20_sock_send(ec20_t *dev, int conn_id, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    if (!id_ok(conn_id) || (data == NULL && len > 0)) {
        return EC20_ERR_PARAM;
    }
    while (len > 0) {
        size_t n = len > EC20_CFG_SOCK_SEND_CHUNK ? EC20_CFG_SOCK_SEND_CHUNK : len;
        ec20_cmd_t c;
        ec20_cmd_init(&c, ec20_fmt(dev, "AT+QISEND=%d,%u", conn_id, (unsigned)n), 10000);
        c.prompt = EC20_PROMPT_GT;
        c.data = p;
        c.data_len = n;
        ec20_res_t res = ec20_exec(dev, &c);
        if (res != EC20_OK) {
            return res;
        }
        p += n;
        len -= n;
    }
    return EC20_OK;
}

typedef struct {
    uint8_t *buf;
    size_t max;
    size_t got;
} rd_ctx_t;

static void rd_sink(void *arg, const uint8_t *data, size_t len) {
    rd_ctx_t *r = (rd_ctx_t *)arg;
    size_t room = r->max - r->got;
    if (len > room) {
        len = room;
    }
    memcpy(r->buf + r->got, data, len);
    r->got += len;
}

static bool qird_line(ec20_t *dev, const char *line, void *arg) {
    if (!ec20_starts_with(line, "+QIRD:")) {
        return false;
    }
    int32_t n = 0;
    if (ec20_field_int(line, 0, &n) && n > 0) {
        /* +QIRD: <len>[,<ip>,<port>]\r\n<data> */
        ec20_raw_begin(dev, EC20_RAW_LEN, (size_t)n, rd_sink, arg);
    }
    return true;
}

ec20_res_t ec20_sock_read(ec20_t *dev, int conn_id, void *buf, size_t max_len, size_t *out_len) {
    if (!id_ok(conn_id) || buf == NULL || max_len == 0) {
        return EC20_ERR_PARAM;
    }
    if (max_len > 1500) {
        max_len = 1500;
    }
    rd_ctx_t r = {(uint8_t *)buf, max_len, 0};
    ec20_cmd_t c;
    ec20_cmd_init(&c, ec20_fmt(dev, "AT+QIRD=%d,%u", conn_id, (unsigned)max_len), 5000);
    c.line_fn = qird_line;
    c.line_arg = &r;
    ec20_res_t res = ec20_exec(dev, &c);
    if (out_len != NULL) {
        *out_len = r.got;
    }
    return res;
}

ec20_res_t ec20_sock_close(ec20_t *dev, int conn_id) {
    if (!id_ok(conn_id)) {
        return EC20_ERR_PARAM;
    }
    ec20_res_t res = ec20_cmdf(dev, 11000, "AT+QICLOSE=%d,10", conn_id);
    dev->sock_pending &= (uint16_t)~(1u << conn_id);
    dev->sock_closed &= (uint16_t)~(1u << conn_id);
    return res;
}

bool ec20_sock_has_data(ec20_t *dev, int conn_id) {
    if (!id_ok(conn_id)) {
        return false;
    }
    uint16_t m = (uint16_t)(1u << conn_id);
    bool r = (dev->sock_pending & m) != 0;
    dev->sock_pending &= (uint16_t)~m;
    return r;
}

bool ec20_sock_is_closed(ec20_t *dev, int conn_id) {
    return id_ok(conn_id) && (dev->sock_closed & (1u << conn_id)) != 0;
}

#endif /* EC20_CFG_USE_SOCKET */
