/**
 * \file    ec20_http.c
 * \brief   HTTP(S) client via AT+QHTTPCFG/QHTTPURL/QHTTPGET/QHTTPPOST/QHTTPREAD.
 *
 * SPDX-License-Identifier: MIT
 */
#include "ec20.h"
#include "ec20_priv.h"
#include <string.h>

#if EC20_CFG_USE_HTTP

#define T_DEF EC20_CFG_DEFAULT_TIMEOUT

ec20_res_t ec20_http_config(ec20_t *dev, int ctx_id, int ssl_ctx) {
    ec20_res_t res;
    if ((res = ec20_cmdf(dev, T_DEF, "AT+QHTTPCFG=\"contextid\",%d", ctx_id)) != EC20_OK) {
        return res;
    }
    if ((res = ec20_cmd(dev, "AT+QHTTPCFG=\"responseheader\",0", T_DEF)) != EC20_OK) {
        return res;
    }
    if (ssl_ctx >= 0) {
        res = ec20_cmdf(dev, T_DEF, "AT+QHTTPCFG=\"sslctxid\",%d", ssl_ctx);
    }
    return res;
}

ec20_res_t ec20_http_set_content_type(ec20_t *dev, ec20_http_ct_t ct) {
    return ec20_cmdf(dev, T_DEF, "AT+QHTTPCFG=\"contenttype\",%d", (int)ct);
}

ec20_res_t ec20_http_stop(ec20_t *dev) {
    return ec20_cmd(dev, "AT+QHTTPSTOP", 10000);
}

ec20_res_t ec20_http_request_header(ec20_t *dev, bool enable) {
    return ec20_cmdf(dev, T_DEF, "AT+QHTTPCFG=\"requestheader\",%d", enable ? 1 : 0);
}

static ec20_res_t http_set_url(ec20_t *dev, const char *url) {
    size_t len = strlen(url);
    if (len == 0 || len > 700) {
        return EC20_ERR_PARAM;
    }
    ec20_cmd_t c;
    /* AT+QHTTPURL=<len>,<timeout s> -> CONNECT -> url -> OK */
    ec20_cmd_init(&c, ec20_fmt(dev, "AT+QHTTPURL=%u,10", (unsigned)len), 12000);
    c.prompt = EC20_PROMPT_CONNECT;
    c.data = (const uint8_t *)url;
    c.data_len = len;
    return ec20_exec(dev, &c);
}

static ec20_res_t parse_result(ec20_t *dev, const char *line, ec20_http_resp_t *resp) {
    /* +QHTTPGET: <err>[,<httprspcode>[,<content_length>]] */
    int32_t err = -1, code = 0, clen = -1;
    ec20_field_int(line, 0, &err);
    ec20_field_int(line, 1, &code);
    if (!ec20_field_int(line, 2, &clen)) {
        clen = -1;
    }
    if (resp != NULL) {
        resp->status = (int)code;
        resp->content_len = clen;
    }
    if (err != 0) {
        dev->last_err = (int)err;
        return EC20_ERR_RESULT;
    }
    return EC20_OK;
}

ec20_res_t ec20_http_get(ec20_t *dev, const char *url, uint32_t timeout_s, ec20_http_resp_t *resp) {
    char line[48];
    ec20_res_t res = http_set_url(dev, url);
    if (res != EC20_OK) {
        return res;
    }
    if (timeout_s == 0) timeout_s = 60;
    ec20_cmd_t c;
    ec20_cmd_init(&c, ec20_fmt(dev, "AT+QHTTPGET=%u", (unsigned)timeout_s), T_DEF * 5);
    c.expect = "+QHTTPGET:";
    c.expect_buf = line;
    c.expect_len = sizeof(line);
    c.expect_timeout = (timeout_s + 5) * 1000;
    res = ec20_exec(dev, &c);
    if (res == EC20_OK) {
        res = parse_result(dev, line, resp);
    }
    return res;
}

ec20_res_t ec20_http_post(ec20_t *dev, const char *url, const void *body, size_t len,
                              uint32_t timeout_s, ec20_http_resp_t *resp) {
    char line[48];
    ec20_res_t res = http_set_url(dev, url);
    if (res != EC20_OK) {
        return res;
    }
    if (timeout_s == 0) timeout_s = 60;
    ec20_cmd_t c;
    /* AT+QHTTPPOST=<len>,<input_time>,<rsptime> -> CONNECT -> body -> OK -> +QHTTPPOST: */
    ec20_cmd_init(&c, ec20_fmt(dev, "AT+QHTTPPOST=%u,15,%u", (unsigned)len, (unsigned)timeout_s),
                    (timeout_s + 25) * 1000);
    c.prompt = EC20_PROMPT_CONNECT;
    c.data = (const uint8_t *)body;
    c.data_len = len;
    c.expect = "+QHTTPPOST:";
    c.expect_buf = line;
    c.expect_len = sizeof(line);
    c.expect_timeout = (timeout_s + 5) * 1000;
    res = ec20_exec(dev, &c);
    if (res == EC20_OK) {
        res = parse_result(dev, line, resp);
    }
    return res;
}

typedef struct {
    int32_t clen;
    ec20_data_fn fn;
    void *arg;
} rd_ctx_t;

static bool httpread_line(ec20_t *dev, const char *line, void *arg) {
    rd_ctx_t *r = (rd_ctx_t *)arg;
    if (strcmp(line, "CONNECT") != 0) {
        return false;
    }
    if (r->clen > 0) {
        ec20_raw_begin(dev, EC20_RAW_LEN, (size_t)r->clen, r->fn, r->arg);
    } else if (r->clen < 0) {
        ec20_raw_begin(dev, EC20_RAW_UNTIL_OK, 0, r->fn, r->arg);
    }
    return true;
}

ec20_res_t ec20_http_read(ec20_t *dev, int32_t content_len, ec20_data_fn fn, void *arg,
                              uint32_t timeout_s) {
    char line[32];
    if (timeout_s == 0) timeout_s = 60;
    rd_ctx_t r = {content_len, fn, arg};
    ec20_cmd_t c;
    ec20_cmd_init(&c, ec20_fmt(dev, "AT+QHTTPREAD=%u", (unsigned)timeout_s), (timeout_s + 5) * 1000);
    c.line_fn = httpread_line;
    c.line_arg = &r;
    c.expect = "+QHTTPREAD:";
    c.expect_buf = line;
    c.expect_len = sizeof(line);
    c.expect_timeout = 5000;
    ec20_res_t res = ec20_exec(dev, &c);
    if (res == EC20_OK) {
        int32_t err = -1;
        ec20_field_int(line, 0, &err);
        if (err != 0) {
            dev->last_err = (int)err;
            res = EC20_ERR_RESULT;
        }
    }
    return res;
}

#endif /* EC20_CFG_USE_HTTP */
