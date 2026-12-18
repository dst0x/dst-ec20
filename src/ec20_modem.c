/**
 * \file    ec20_modem.c
 * \brief   Power, init, info modul, SIM, registrasi jaringan, PDP, NTP, SSL.
 *
 * SPDX-License-Identifier: MIT
 */
#include "ec20.h"
#include "ec20_priv.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define T_DEF   EC20_CFG_DEFAULT_TIMEOUT

/* ------------------------------------------------------------------------- */
/* Power & init                                                              */
/* ------------------------------------------------------------------------- */

ec20_res_t ec20_power_on(ec20_t *dev, uint32_t timeout_ms) {
    if (dev->hal.pwrkey != NULL) {
        dev->ready = false;
        dev->hal.pwrkey(dev->hal.ctx, 1);
        ec20_delay(dev, EC20_CFG_PWRKEY_ON_MS);
        dev->hal.pwrkey(dev->hal.ctx, 0);
    }
    /* Tunggu "RDY" (biasanya ~10-13 detik setelah PWRKEY) */
    uint32_t start = dev->hal.get_tick_ms(dev->hal.ctx);
    while (!dev->ready && (uint32_t)(dev->hal.get_tick_ms(dev->hal.ctx) - start) < timeout_ms) {
        ec20_process(dev);
        if (dev->hal.idle != NULL) {
            dev->hal.idle(dev->hal.ctx);
        }
    }
    if (dev->ready) {
        return EC20_OK;
    }
    /* RDY bisa terlewat (mis. modul sudah ON), coba sinkron AT */
    return ec20_cmd(dev, "AT", 500);
}

ec20_res_t ec20_power_off(ec20_t *dev) {
    /* AT+QPOWD=1: OK lalu "POWERED DOWN" */
    return ec20_cmd(dev, "AT+QPOWD=1", 300);
}

ec20_res_t ec20_reboot(ec20_t *dev) {
    dev->ready = false;
    return ec20_cmd(dev, "AT+CFUN=1,1", 15000);
}

ec20_res_t ec20_modem_init(ec20_t *dev) {
    ec20_res_t res = EC20_ERR_TIMEOUT;
    /* Sinkronisasi baudrate/AT, modul butuh beberapa "AT" setelah boot */
    for (int i = 0; i < 10; ++i) {
        res = ec20_cmd(dev, "AT", 500);
        if (res == EC20_OK) {
            break;
        }
    }
    if (res != EC20_OK) {
        return res;
    }
    if ((res = ec20_cmd(dev, "ATE0", T_DEF)) != EC20_OK) {
        return res;
    }
    if ((res = ec20_cmd(dev, "AT+CMEE=1", T_DEF)) != EC20_OK) {
        return res;
    }
    /* Default URC keluar di USB AT port, arahkan ke port yang dipakai (default UART) */
    const char *port = dev->urc_port;
#ifdef EC20_CFG_URC_PORT
    if (port == NULL) {
        port = EC20_CFG_URC_PORT;
    }
#endif
    if (port != NULL && port[0] != '\0') {
        if ((res = ec20_cmdf(dev, T_DEF, "AT+QURCCFG=\"urcport\",\"%s\"", port)) != EC20_OK) {
            return res;
        }
    }
    return EC20_OK;
}

ec20_res_t ec20_set_cfun(ec20_t *dev, int fun) {
    return ec20_cmdf(dev, 15000, "AT+CFUN=%d", fun);
}

ec20_res_t ec20_set_sleep(ec20_t *dev, bool enable) {
    return ec20_cmdf(dev, T_DEF, "AT+QSCLK=%d", enable ? 1 : 0);
}

/* ------------------------------------------------------------------------- */
/* Info                                                                      */
/* ------------------------------------------------------------------------- */

ec20_res_t ec20_get_imei(ec20_t *dev, char *out, size_t len) {
    return ec20_cmd_query(dev, "AT+GSN", NULL, out, len, T_DEF);
}

ec20_res_t ec20_get_imsi(ec20_t *dev, char *out, size_t len) {
    return ec20_cmd_query(dev, "AT+CIMI", NULL, out, len, T_DEF);
}

ec20_res_t ec20_get_revision(ec20_t *dev, char *out, size_t len) {
    return ec20_cmd_query(dev, "AT+GMR", NULL, out, len, T_DEF);
}

ec20_res_t ec20_get_iccid(ec20_t *dev, char *out, size_t len) {
    char line[48];
    ec20_res_t res = ec20_cmd_query(dev, "AT+QCCID", "+QCCID:", line, sizeof(line), T_DEF);
    if (res == EC20_OK) {
        ec20_strlcpy(out, ec20_skip_prefix(line, "+QCCID:"), len);
    }
    return res;
}

ec20_res_t ec20_get_csq(ec20_t *dev, int *rssi, int *ber) {
    char line[32];
    int32_t r = 99, b = 99;
    ec20_res_t res = ec20_cmd_query(dev, "AT+CSQ", "+CSQ:", line, sizeof(line), T_DEF);
    if (res == EC20_OK) {
        if (!ec20_field_int(line, 0, &r) || !ec20_field_int(line, 1, &b)) {
            return EC20_ERR_PARSE;
        }
    }
    if (rssi != NULL) *rssi = (int)r;
    if (ber != NULL) *ber = (int)b;
    return res;
}

/* ------------------------------------------------------------------------- */
/* SIM                                                                       */
/* ------------------------------------------------------------------------- */

ec20_res_t ec20_sim_status(ec20_t *dev, ec20_sim_t *state) {
    char line[40];
    ec20_res_t res = ec20_cmd_query(dev, "AT+CPIN?", "+CPIN:", line, sizeof(line), 5000);
    if (res == EC20_OK) {
        const char *s = ec20_skip_prefix(line, "+CPIN:");
        if (strcmp(s, "READY") == 0) {
            *state = EC20_SIM_READY;
        } else if (strstr(s, "PUK") != NULL) {
            *state = EC20_SIM_PUK;
        } else if (strstr(s, "PIN") != NULL) {
            *state = EC20_SIM_PIN;
        } else {
            *state = EC20_SIM_ERROR;
        }
    } else if (res == EC20_ERR_CME && dev->last_err == 10) {
        *state = EC20_SIM_NOT_INSERTED; /* +CME ERROR: 10 = SIM not inserted */
        res = EC20_OK;
    } else {
        *state = EC20_SIM_ERROR;
    }
    return res;
}

ec20_res_t ec20_sim_enter_pin(ec20_t *dev, const char *pin) {
    if (!ec20_str_ok(pin)) {
        return EC20_ERR_PARAM;
    }
    return ec20_cmdf(dev, 5000, "AT+CPIN=\"%s\"", pin);
}

ec20_res_t ec20_sim_wait_ready(ec20_t *dev, uint32_t timeout_ms) {
    uint32_t start = dev->hal.get_tick_ms(dev->hal.ctx);
    ec20_sim_t st = EC20_SIM_ERROR;
    do {
        if (ec20_sim_status(dev, &st) == EC20_OK) {
            if (st == EC20_SIM_READY) {
                return EC20_OK;
            }
            if (st == EC20_SIM_PIN || st == EC20_SIM_PUK || st == EC20_SIM_NOT_INSERTED) {
                return EC20_ERR;  /* tidak akan berubah sendiri */
            }
        }
        ec20_delay(dev, 1000);
    } while ((uint32_t)(dev->hal.get_tick_ms(dev->hal.ctx) - start) < timeout_ms);
    return EC20_ERR_TIMEOUT;
}

/* ------------------------------------------------------------------------- */
/* Jaringan                                                                  */
/* ------------------------------------------------------------------------- */

static int query_reg(ec20_t *dev, const char *cmd, const char *prefix) {
    char line[64];
    int32_t stat = 0;
    if (ec20_cmd_query(dev, cmd, prefix, line, sizeof(line), T_DEF) != EC20_OK) {
        return -1;
    }
    /* Respons: +CxREG: <n>,<stat>[,...] */
    if (!ec20_field_int(line, 1, &stat)) {
        return -1;
    }
    return (int)stat;
}

ec20_res_t ec20_net_reg_status(ec20_t *dev, int *creg, int *cgreg, int *cereg) {
    int a = query_reg(dev, "AT+CREG?", "+CREG:");
    int b = query_reg(dev, "AT+CGREG?", "+CGREG:");
    int c = query_reg(dev, "AT+CEREG?", "+CEREG:");
    if (creg != NULL) *creg = a;
    if (cgreg != NULL) *cgreg = b;
    if (cereg != NULL) *cereg = c;
    return (a < 0 && b < 0 && c < 0) ? EC20_ERR : EC20_OK;
}

static bool is_reg(int s) {
    return s == 1 || s == 5;
}

ec20_res_t ec20_net_wait_registered(ec20_t *dev, uint32_t timeout_ms) {
    uint32_t start = dev->hal.get_tick_ms(dev->hal.ctx);
    do {
        int creg, cgreg, cereg;
        if (ec20_net_reg_status(dev, &creg, &cgreg, &cereg) == EC20_OK
            && (is_reg(cgreg) || is_reg(cereg))) {
            return EC20_OK;
        }
        ec20_delay(dev, 1000);
    } while ((uint32_t)(dev->hal.get_tick_ms(dev->hal.ctx) - start) < timeout_ms);
    return EC20_ERR_TIMEOUT;
}

ec20_res_t ec20_net_operator(ec20_t *dev, char *name, size_t len, int *act) {
    char line[80];
    int32_t a = -1;
    ec20_res_t res = ec20_cmd_query(dev, "AT+COPS?", "+COPS:", line, sizeof(line), 5000);
    if (res != EC20_OK) {
        return res;
    }
    /* +COPS: <mode>[,<format>,<oper>[,<AcT>]] */
    if (name != NULL && !ec20_field(line, 2, name, len)) {
        name[0] = '\0';
    }
    ec20_field_int(line, 3, &a);
    if (act != NULL) *act = (int)a;
    return EC20_OK;
}

/* ------------------------------------------------------------------------- */
/* PDP context                                                               */
/* ------------------------------------------------------------------------- */

ec20_res_t ec20_pdp_config(ec20_t *dev, int ctx_id, const char *apn,
                               const char *user, const char *pass, ec20_auth_t auth) {
    if (user == NULL) user = "";
    if (pass == NULL) pass = "";
    if (!ec20_str_ok(apn) || !ec20_str_ok(user) || !ec20_str_ok(pass) || ctx_id < 1 || ctx_id > 16) {
        return EC20_ERR_PARAM;
    }
    /* AT+QICSGP=<ctx>,<type 1=IPv4>,"apn","user","pass",<auth> */
    return ec20_cmdf(dev, T_DEF, "AT+QICSGP=%d,1,\"%s\",\"%s\",\"%s\",%d",
                       ctx_id, apn, user, pass, (int)auth);
}

ec20_res_t ec20_pdp_activate(ec20_t *dev, int ctx_id) {
    return ec20_cmdf(dev, 150000, "AT+QIACT=%d", ctx_id);
}

ec20_res_t ec20_pdp_deactivate(ec20_t *dev, int ctx_id) {
    return ec20_cmdf(dev, 40000, "AT+QIDEACT=%d", ctx_id);
}

typedef struct {
    int ctx_id;
    char *ip;
    size_t len;
    bool found;
} qiact_ctx_t;

static bool qiact_line(ec20_t *dev, const char *line, void *arg) {
    (void)dev;
    qiact_ctx_t *q = (qiact_ctx_t *)arg;
    if (!ec20_starts_with(line, "+QIACT:")) {
        return false;
    }
    int32_t id = 0, state = 0;
    /* +QIACT: <ctx>,<state>,<type>[,"<ip>"] */
    if (ec20_field_int(line, 0, &id) && id == q->ctx_id
        && ec20_field_int(line, 1, &state) && state == 1) {
        q->found = ec20_field(line, 3, q->ip, q->len);
    }
    return true;
}

ec20_res_t ec20_pdp_get_ip(ec20_t *dev, int ctx_id, char *ip, size_t len) {
    qiact_ctx_t q = {ctx_id, ip, len, false};
    ec20_cmd_t c;
    ec20_cmd_init(&c, "AT+QIACT?", 150000);
    c.line_fn = qiact_line;
    c.line_arg = &q;
    ec20_res_t res = ec20_exec(dev, &c);
    if (res == EC20_OK && !q.found) {
        res = EC20_ERR;
    }
    return res;
}

/* ------------------------------------------------------------------------- */
/* Waktu                                                                     */
/* ------------------------------------------------------------------------- */

ec20_res_t ec20_ntp_sync(ec20_t *dev, int ctx_id, const char *server, uint32_t timeout_ms,
                             char *time_out, size_t time_len) {
    char line[64];
    if (!ec20_str_ok(server)) {
        return EC20_ERR_PARAM;
    }
    ec20_cmd_t c;
    ec20_cmd_init(&c, ec20_fmt(dev, "AT+QNTP=%d,\"%s\",123,1", ctx_id, server), T_DEF);
    c.expect = "+QNTP:";
    c.expect_buf = line;
    c.expect_len = sizeof(line);
    c.expect_timeout = timeout_ms;
    ec20_res_t res = ec20_exec(dev, &c);
    if (res == EC20_OK) {
        int32_t err = -1;
        ec20_field_int(line, 0, &err);
        if (err != 0) {
            dev->last_err = (int)err;
            res = EC20_ERR_RESULT;
        } else if (time_out != NULL && !ec20_field(line, 1, time_out, time_len)) {
            res = EC20_ERR_PARSE;
        }
    }
    return res;
}

ec20_res_t ec20_get_clock(ec20_t *dev, char *out, size_t len) {
    char line[48];
    ec20_res_t res = ec20_cmd_query(dev, "AT+CCLK?", "+CCLK:", line, sizeof(line), T_DEF);
    if (res == EC20_OK && !ec20_field(line, 0, out, len)) {
        res = EC20_ERR_PARSE;
    }
    return res;
}

ec20_res_t ec20_get_network_time(ec20_t *dev, int mode, char *out, size_t len) {
    char line[64];
    ec20_res_t res = ec20_cmd_query(dev, ec20_fmt(dev, "AT+QLTS=%d", mode), "+QLTS:",
                                        line, sizeof(line), T_DEF);
    if (res != EC20_OK) {
        return res;
    }
    /* +QLTS: "2017/10/13,03:41:22+32,0"  (string kosong jika belum tersinkron) */
    char tmp[40];
    if (!ec20_field(line, 0, tmp, sizeof(tmp)) || tmp[0] == '\0') {
        return EC20_ERR;
    }
    char *comma = strrchr(tmp, ',');
    if (comma != NULL && comma > strchr(tmp, ',')) {
        *comma = '\0';     /* buang ",<dst>" */
    }
    ec20_strlcpy(out, tmp, len);
    return EC20_OK;
}

static int parse_num(const char **p, int digits_max) {
    int v = 0, n = 0;
    while (**p >= '0' && **p <= '9' && n < digits_max) {
        v = v * 10 + (**p - '0');
        ++(*p);
        ++n;
    }
    return n == 0 ? -1 : v;
}

/* Hari sejak 1970-01-01 (algoritma days_from_civil, Howard Hinnant) */
static int32_t days_from_civil(int32_t y, int32_t m, int32_t d) {
    y -= m <= 2;
    int32_t era = (y >= 0 ? y : y - 399) / 400;
    int32_t yoe = y - era * 400;
    int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

bool ec20_time_to_unix(const char *s, bool is_local, uint32_t *unix_time) {
    if (s == NULL || unix_time == NULL) {
        return false;
    }
    const char *p = s;
    if (*p == '"') ++p;
    int y = parse_num(&p, 4);
    if (y < 0 || *p++ != '/') return false;
    int mo = parse_num(&p, 2);
    if (mo < 1 || mo > 12 || *p++ != '/') return false;
    int d = parse_num(&p, 2);
    if (d < 1 || d > 31 || *p++ != ',') return false;
    int h = parse_num(&p, 2);
    if (h < 0 || h > 23 || *p++ != ':') return false;
    int mi = parse_num(&p, 2);
    if (mi < 0 || mi > 59 || *p++ != ':') return false;
    int se = parse_num(&p, 2);
    if (se < 0 || se > 60) return false;
    int tz = 0;
    if (*p == '+' || *p == '-') {
        int sign = (*p == '-') ? -1 : 1;
        ++p;
        tz = parse_num(&p, 2);
        if (tz < 0) return false;
        tz *= sign;
    }
    if (y < 100) {
        y += 2000;
    }
    if (y < 1970) {
        return false;
    }
    int64_t t = (int64_t)days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se;
    if (is_local) {
        t -= (int64_t)tz * 15 * 60;
    }
    if (t < 0 || t > 0xFFFFFFFFLL) {
        return false;
    }
    *unix_time = (uint32_t)t;
    return true;
}

/* ------------------------------------------------------------------------- */
/* SSL                                                                       */
/* ------------------------------------------------------------------------- */

ec20_res_t ec20_ssl_config(ec20_t *dev, int ssl_ctx, int seclevel, const char *cacert) {
    ec20_res_t res;
    if ((res = ec20_cmdf(dev, T_DEF, "AT+QSSLCFG=\"sslversion\",%d,4", ssl_ctx)) != EC20_OK) {
        return res;
    }
    if ((res = ec20_cmdf(dev, T_DEF, "AT+QSSLCFG=\"ciphersuite\",%d,0xFFFF", ssl_ctx)) != EC20_OK) {
        return res;
    }
    if ((res = ec20_cmdf(dev, T_DEF, "AT+QSSLCFG=\"seclevel\",%d,%d", ssl_ctx, seclevel)) != EC20_OK) {
        return res;
    }
    if (cacert != NULL) {
        if (!ec20_str_ok(cacert)) {
            return EC20_ERR_PARAM;
        }
        res = ec20_cmdf(dev, T_DEF, "AT+QSSLCFG=\"cacert\",%d,\"%s\"", ssl_ctx, cacert);
    }
    return res;
}
