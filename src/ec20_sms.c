/**
 * \file    ec20_sms.c
 * \brief   SMS text mode via AT+CMGF/CMGS/CMGR/CMGD.
 *
 * SPDX-License-Identifier: MIT
 */
#include "ec20.h"
#include "ec20_priv.h"
#include <string.h>

#if EC20_CFG_USE_SMS

#define T_DEF EC20_CFG_DEFAULT_TIMEOUT

ec20_res_t ec20_sms_init(ec20_t *dev) {
    ec20_res_t res;
    if ((res = ec20_cmd(dev, "AT+CMGF=1", T_DEF)) != EC20_OK) return res;
    if ((res = ec20_cmd(dev, "AT+CSCS=\"GSM\"", T_DEF)) != EC20_OK) return res;
    /* Simpan SMS di SIM dan laporkan +CMTI: "SM",<index> */
    if ((res = ec20_cmd(dev, "AT+CPMS=\"SM\",\"SM\",\"SM\"", T_DEF)) != EC20_OK) return res;
    return ec20_cmd(dev, "AT+CNMI=2,1,0,0,0", T_DEF);
}

ec20_res_t ec20_sms_send(ec20_t *dev, const char *number, const char *text) {
    if (!ec20_str_ok(number) || text == NULL || strlen(text) > 160) {
        return EC20_ERR_PARAM;
    }
    ec20_cmd_t c;
    /* AT+CMGS="<nomor>" -> '>' -> teks + Ctrl-Z -> +CMGS: <mr> -> OK (maks 120 s) */
    ec20_cmd_init(&c, ec20_fmt(dev, "AT+CMGS=\"%s\"", number), 120000);
    c.prompt = EC20_PROMPT_GT;
    c.data = (const uint8_t *)text;
    c.data_len = strlen(text);
    c.data_term = 0x1A;
    c.expect = "+CMGS:";    /* tertangkap sebelum OK, tidak diteruskan sebagai URC */
    c.expect_timeout = 1000;
    return ec20_exec(dev, &c);
}

typedef struct {
    char *number;
    size_t number_len;
    char *text;
    size_t text_len;
    size_t pos;
    bool header;
} cmgr_ctx_t;

static bool cmgr_line(ec20_t *dev, const char *line, void *arg) {
    (void)dev;
    cmgr_ctx_t *r = (cmgr_ctx_t *)arg;
    if (!r->header) {
        if (!ec20_starts_with(line, "+CMGR:")) {
            return false;
        }
        /* +CMGR: <stat>,<oa>,[<alpha>],<scts> */
        if (r->number != NULL && !ec20_field(line, 1, r->number, r->number_len)) {
            r->number[0] = '\0';
        }
        r->header = true;
        return true;
    }
    /* Baris setelah header adalah isi pesan (bisa multi baris) */
    if (r->text != NULL && r->text_len > 0) {
        if (r->pos > 0 && r->pos + 1 < r->text_len) {
            r->text[r->pos++] = '\n';
        }
        size_t l = strlen(line);
        if (r->pos + l >= r->text_len) {
            l = r->text_len - r->pos - 1;
        }
        memcpy(&r->text[r->pos], line, l);
        r->pos += l;
        r->text[r->pos] = '\0';
    }
    return true;
}

ec20_res_t ec20_sms_read(ec20_t *dev, int index, char *number, size_t number_len,
                             char *text, size_t text_len) {
    cmgr_ctx_t r = {number, number_len, text, text_len, 0, false};
    if (text != NULL && text_len > 0) {
        text[0] = '\0';
    }
    ec20_cmd_t c;
    ec20_cmd_init(&c, ec20_fmt(dev, "AT+CMGR=%d", index), 5000);
    c.line_fn = cmgr_line;
    c.line_arg = &r;
    ec20_res_t res = ec20_exec(dev, &c);
    if (res == EC20_OK && !r.header) {
        res = EC20_ERR; /* slot kosong */
    }
    return res;
}

ec20_res_t ec20_sms_delete(ec20_t *dev, int index) {
    return ec20_cmdf(dev, 5000, "AT+CMGD=%d", index);
}

ec20_res_t ec20_sms_delete_all(ec20_t *dev) {
    return ec20_cmd(dev, "AT+CMGD=1,4", 25000);
}

#endif /* EC20_CFG_USE_SMS */
