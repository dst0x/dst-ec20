/**
 * \file    ec20_priv.h
 * \brief   Fungsi internal ec20 (tidak untuk aplikasi).
 */
#ifndef EC20_PRIV_H
#define EC20_PRIV_H

#include "ec20.h"

bool         ec20_starts_with(const char *s, const char *prefix);
void         ec20_strlcpy(char *dst, const char *src, size_t len);
ec20_res_t ec20_send_raw(ec20_t *dev, const void *data, size_t len);
void         ec20_delay(ec20_t *dev, uint32_t ms);
/** Format ke buffer perintah internal; NULL jika terlalu panjang. */
const char  *ec20_fmt(ec20_t *dev, const char *fmt, ...);

/** Inisialisasi deskriptor perintah dengan default. */
static inline void ec20_cmd_init(ec20_cmd_t *c, const char *cmd, uint32_t timeout) {
    c->cmd = cmd; c->timeout = timeout; c->line_fn = NULL; c->line_arg = NULL;
    c->prompt = EC20_PROMPT_NONE; c->data = NULL; c->data_len = 0; c->data_term = -1;
    c->expect = NULL; c->expect_buf = NULL; c->expect_len = 0; c->expect_timeout = 0;
}

/** Cek tanda kutip / karakter terlarang di argumen string AT. */
static inline bool ec20_str_ok(const char *s) {
    if (s == NULL) return false;
    for (; *s; ++s) { if (*s == '"' || *s == '\r' || *s == '\n') return false; }
    return true;
}

#endif
