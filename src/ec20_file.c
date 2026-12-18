/**
 * \file    ec20_file.c
 * \brief   File system modul (UFS/RAM) via AT+QFLST/QFDEL/QFUPL/QFOPEN/QFREAD/QFCLOSE.
 *
 * SPDX-License-Identifier: MIT
 */
#include "ec20.h"
#include "ec20_priv.h"
#include <string.h>

#if EC20_CFG_USE_FILE

#define FILE_READ_CHUNK 1024

typedef struct {
    ec20_file_list_fn fn;
    void *arg;
} lst_ctx_t;

static bool qflst_line(ec20_t *dev, const char *line, void *arg) {
    (void)dev;
    lst_ctx_t *l = (lst_ctx_t *)arg;
    if (!ec20_starts_with(line, "+QFLST:")) {
        return false;
    }
    char name[80];
    int32_t size = 0;
    if (ec20_field(line, 0, name, sizeof(name)) && ec20_field_int(line, 1, &size) && l->fn != NULL) {
        l->fn(l->arg, name, (uint32_t)size);
    }
    return true;
}

ec20_res_t ec20_file_list(ec20_t *dev, const char *pattern, ec20_file_list_fn fn, void *arg) {
    if (pattern == NULL) {
        pattern = "*";
    }
    if (!ec20_str_ok(pattern)) {
        return EC20_ERR_PARAM;
    }
    lst_ctx_t l = {fn, arg};
    ec20_cmd_t c;
    ec20_cmd_init(&c, ec20_fmt(dev, "AT+QFLST=\"%s\"", pattern), 5000);
    c.line_fn = qflst_line;
    c.line_arg = &l;
    return ec20_exec(dev, &c);
}

ec20_res_t ec20_file_delete(ec20_t *dev, const char *name) {
    if (!ec20_str_ok(name)) {
        return EC20_ERR_PARAM;
    }
    return ec20_cmdf(dev, 5000, "AT+QFDEL=\"%s\"", name);
}

ec20_res_t ec20_file_upload(ec20_t *dev, const char *name, const void *data, size_t len) {
    if (!ec20_str_ok(name) || data == NULL || len == 0) {
        return EC20_ERR_PARAM;
    }
    ec20_cmd_t c;
    /* AT+QFUPL="<name>",<size>,<timeout> -> CONNECT -> data -> +QFUPL: <size>,<checksum> -> OK */
    ec20_cmd_init(&c, ec20_fmt(dev, "AT+QFUPL=\"%s\",%u,60", name, (unsigned)len), 65000);
    c.prompt = EC20_PROMPT_CONNECT;
    c.data = (const uint8_t *)data;
    c.data_len = len;
    c.expect = "+QFUPL:";
    c.expect_timeout = 1000;
    return ec20_exec(dev, &c);
}

typedef struct {
    ec20_data_fn fn;
    void *arg;
    int32_t got;
} rd_ctx_t;

static bool qfread_line(ec20_t *dev, const char *line, void *arg) {
    rd_ctx_t *r = (rd_ctx_t *)arg;
    if (!ec20_starts_with(line, "CONNECT")) {
        return false;
    }
    /* "CONNECT <read_length>" */
    int32_t n = 0;
    const char *p = line + 7;
    while (*p == ' ') ++p;
    while (*p >= '0' && *p <= '9') {
        n = n * 10 + (*p++ - '0');
    }
    r->got = n;
    if (n > 0) {
        ec20_raw_begin(dev, EC20_RAW_LEN, (size_t)n, r->fn, r->arg);
    }
    return true;
}

ec20_res_t ec20_file_read(ec20_t *dev, const char *name, ec20_data_fn fn, void *arg) {
    char line[32];
    int32_t handle = -1;
    if (!ec20_str_ok(name)) {
        return EC20_ERR_PARAM;
    }
    /* mode 2 = read only */
    ec20_res_t res = ec20_cmd_query(dev, ec20_fmt(dev, "AT+QFOPEN=\"%s\",2", name), "+QFOPEN:",
                                        line, sizeof(line), 5000);
    if (res != EC20_OK) {
        return res;
    }
    if (!ec20_field_int(line, 0, &handle)) {
        return EC20_ERR_PARSE;
    }
    for (;;) {
        rd_ctx_t r = {fn, arg, 0};
        ec20_cmd_t c;
        ec20_cmd_init(&c, ec20_fmt(dev, "AT+QFREAD=%ld,%d", (long)handle, FILE_READ_CHUNK), 10000);
        c.line_fn = qfread_line;
        c.line_arg = &r;
        res = ec20_exec(dev, &c);
        if (res != EC20_OK || r.got < FILE_READ_CHUNK) {
            break;
        }
    }
    ec20_res_t cres = ec20_cmdf(dev, 5000, "AT+QFCLOSE=%ld", (long)handle);
    return res != EC20_OK ? res : cres;
}

#endif /* EC20_CFG_USE_FILE */
