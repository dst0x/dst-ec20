/**
 * \file    ec20_mqtt.c
 * \brief   MQTT client via AT+QMTCFG/QMTOPEN/QMTCONN/QMTSUB/QMTPUBEX/QMTDISC/QMTCLOSE.
 *          Pesan masuk dilaporkan sebagai event EC20_EVT_MQTT_RECV.
 *
 * SPDX-License-Identifier: MIT
 */
#include "ec20.h"
#include "ec20_priv.h"
#include <string.h>

#if EC20_CFG_USE_MQTT

#define T_DEF EC20_CFG_DEFAULT_TIMEOUT
#define T_PKT 20000  /* pkt_timeout (5 s) x retry (3) + margin */

ec20_res_t ec20_mqtt_config(ec20_t *dev, int client, const ec20_mqtt_cfg_t *cfg) {
    ec20_res_t res;
    ec20_mqtt_cfg_t d = {1, 4, 120, -1, true};
    if (cfg == NULL) {
        cfg = &d;
    }
    if ((res = ec20_cmdf(dev, T_DEF, "AT+QMTCFG=\"version\",%d,%d", client, cfg->version)) != EC20_OK) return res;
    if ((res = ec20_cmdf(dev, T_DEF, "AT+QMTCFG=\"pdpcid\",%d,%d", client, cfg->ctx_id)) != EC20_OK) return res;
    if ((res = ec20_cmdf(dev, T_DEF, "AT+QMTCFG=\"keepalive\",%d,%d", client, cfg->keepalive_s)) != EC20_OK) return res;
    if ((res = ec20_cmdf(dev, T_DEF, "AT+QMTCFG=\"session\",%d,%d", client, cfg->clean_session ? 1 : 0)) != EC20_OK) return res;
    if (cfg->ssl_ctx >= 0) {
        res = ec20_cmdf(dev, T_DEF, "AT+QMTCFG=\"ssl\",%d,1,%d", client, cfg->ssl_ctx);
    } else {
        res = ec20_cmdf(dev, T_DEF, "AT+QMTCFG=\"ssl\",%d,0", client);
    }
    if (res != EC20_OK) return res;
    /* Pesan langsung dilaporkan lewat URC + sertakan panjang payload (aman untuk biner/CRLF) */
    return ec20_cmdf(dev, T_DEF, "AT+QMTCFG=\"recv/mode\",%d,0,1", client);
}

/* Jalankan perintah dan tunggu URC hasil; result di field ke-idx harus 0. */
static ec20_res_t exec_result(ec20_t *dev, const char *cmd, const char *expect, int idx,
                                uint32_t timeout, ec20_prompt_t prompt, const void *data, size_t len,
                                char *line, size_t line_len) {
    ec20_cmd_t c;
    ec20_cmd_init(&c, cmd, prompt != EC20_PROMPT_NONE ? 10000 : T_DEF * 5);
    c.prompt = prompt;
    c.data = (const uint8_t *)data;
    c.data_len = len;
    c.expect = expect;
    c.expect_buf = line;
    c.expect_len = line_len;
    c.expect_timeout = timeout;
    ec20_res_t res = ec20_exec(dev, &c);
    if (res == EC20_OK) {
        int32_t r = -1;
        ec20_field_int(line, idx, &r);
        if (r != 0) {
            dev->last_err = (int)r;
            res = EC20_ERR_RESULT;
        }
    }
    return res;
}

ec20_res_t ec20_mqtt_open(ec20_t *dev, int client, const char *host, uint16_t port) {
    char line[32];
    if (!ec20_str_ok(host)) {
        return EC20_ERR_PARAM;
    }
    /* +QMTOPEN: <client>,<result>; result 0 = OK, 1 = param salah, 2 = sudah terbuka, 3 = PDP gagal,
       4 = DNS gagal, 5 = network disconnect */
    return exec_result(dev, ec20_fmt(dev, "AT+QMTOPEN=%d,\"%s\",%u", client, host, (unsigned)port),
                       "+QMTOPEN:", 1, 75000, EC20_PROMPT_NONE, NULL, 0, line, sizeof(line));
}

ec20_res_t ec20_mqtt_connect(ec20_t *dev, int client, const char *client_id,
                                 const char *user, const char *pass) {
    char line[32];
    const char *cmd;
    if (!ec20_str_ok(client_id)) {
        return EC20_ERR_PARAM;
    }
    if (user != NULL) {
        if (!ec20_str_ok(user) || !ec20_str_ok(pass != NULL ? pass : "")) {
            return EC20_ERR_PARAM;
        }
        cmd = ec20_fmt(dev, "AT+QMTCONN=%d,\"%s\",\"%s\",\"%s\"", client, client_id, user,
                         pass != NULL ? pass : "");
    } else {
        cmd = ec20_fmt(dev, "AT+QMTCONN=%d,\"%s\"", client, client_id);
    }
    /* +QMTCONN: <client>,<result>[,<ret_code>] */
    ec20_res_t res = exec_result(dev, cmd, "+QMTCONN:", 1, T_PKT, EC20_PROMPT_NONE, NULL, 0,
                                   line, sizeof(line));
    if (res == EC20_OK) {
        int32_t ret = 0;
        if (ec20_field_int(line, 2, &ret) && ret != 0) {
            dev->last_err = (int)ret; /* 4 = user/pass salah, 5 = tidak diizinkan */
            res = EC20_ERR_RESULT;
        }
    }
    return res;
}

ec20_res_t ec20_mqtt_subscribe(ec20_t *dev, int client, int msg_id, const char *topic, int qos) {
    char line[40];
    if (!ec20_str_ok(topic) || msg_id < 1) {
        return EC20_ERR_PARAM;
    }
    /* +QMTSUB: <client>,<msgid>,<result>[,<value>] */
    return exec_result(dev, ec20_fmt(dev, "AT+QMTSUB=%d,%d,\"%s\",%d", client, msg_id, topic, qos),
                       "+QMTSUB:", 2, T_PKT, EC20_PROMPT_NONE, NULL, 0, line, sizeof(line));
}

ec20_res_t ec20_mqtt_unsubscribe(ec20_t *dev, int client, int msg_id, const char *topic) {
    char line[40];
    if (!ec20_str_ok(topic) || msg_id < 1) {
        return EC20_ERR_PARAM;
    }
    return exec_result(dev, ec20_fmt(dev, "AT+QMTUNS=%d,%d,\"%s\"", client, msg_id, topic),
                       "+QMTUNS:", 2, T_PKT, EC20_PROMPT_NONE, NULL, 0, line, sizeof(line));
}

ec20_res_t ec20_mqtt_publish(ec20_t *dev, int client, int msg_id, int qos, bool retain,
                                 const char *topic, const void *payload, size_t len) {
    char line[40];
    if (!ec20_str_ok(topic) || len > 1500 || (payload == NULL && len > 0)) {
        return EC20_ERR_PARAM;
    }
    if (qos == 0) {
        msg_id = 0; /* wajib 0 untuk QoS 0 */
    }
    /* AT+QMTPUBEX=<client>,<msgid>,<qos>,<retain>,"<topic>",<len> -> '>' -> payload -> OK
       -> +QMTPUBEX: <client>,<msgid>,<result> */
    return exec_result(dev, ec20_fmt(dev, "AT+QMTPUBEX=%d,%d,%d,%d,\"%s\",%u", client, msg_id, qos,
                                       retain ? 1 : 0, topic, (unsigned)len),
                       "+QMTPUBEX:", 2, T_PKT, EC20_PROMPT_GT, payload, len, line, sizeof(line));
}

ec20_res_t ec20_mqtt_disconnect(ec20_t *dev, int client) {
    char line[32];
    return exec_result(dev, ec20_fmt(dev, "AT+QMTDISC=%d", client), "+QMTDISC:", 1, 30000,
                       EC20_PROMPT_NONE, NULL, 0, line, sizeof(line));
}

ec20_res_t ec20_mqtt_close(ec20_t *dev, int client) {
    char line[32];
    return exec_result(dev, ec20_fmt(dev, "AT+QMTCLOSE=%d", client), "+QMTCLOSE:", 1, 30000,
                       EC20_PROMPT_NONE, NULL, 0, line, sizeof(line));
}

#endif /* EC20_CFG_USE_MQTT */
