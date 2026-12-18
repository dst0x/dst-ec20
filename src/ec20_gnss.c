/**
 * \file    ec20_gnss.c
 * \brief   GNSS via AT+QGPS/QGPSLOC/QGPSEND (EC20 dengan GNSS, mis. EC20-CE/R2.1).
 *
 * SPDX-License-Identifier: MIT
 */
#include "ec20.h"
#include "ec20_priv.h"
#include <string.h>
#include <stdlib.h>

#if EC20_CFG_USE_GNSS

ec20_res_t ec20_gnss_on(ec20_t *dev) {
    ec20_res_t res = ec20_cmd(dev, "AT+QGPS=1", EC20_CFG_DEFAULT_TIMEOUT);
    if (res == EC20_ERR_CME && dev->last_err == 504) {
        res = EC20_OK; /* 504 = session sudah aktif */
    }
    return res;
}

ec20_res_t ec20_gnss_off(ec20_t *dev) {
    ec20_res_t res = ec20_cmd(dev, "AT+QGPSEND", EC20_CFG_DEFAULT_TIMEOUT);
    if (res == EC20_ERR_CME && dev->last_err == 505) {
        res = EC20_OK; /* 505 = session belum aktif */
    }
    return res;
}

/* Terima "(-)dd.ddddd" (mode 2) atau "ddmm.mmmmN" (mode 1) */
static double parse_coord(const char *s) {
    char *end;
    double v = strtod(s, &end);
    if (*end == 'N' || *end == 'S' || *end == 'E' || *end == 'W') {
        int deg = (int)(v / 100.0);
        v = deg + (v - deg * 100.0) / 60.0;
        if (*end == 'S' || *end == 'W') {
            v = -v;
        }
    }
    return v;
}

ec20_res_t ec20_gnss_get_location(ec20_t *dev, ec20_gnss_loc_t *loc) {
    char line[128];
    char f[24];
    if (loc == NULL) {
        return EC20_ERR_PARAM;
    }
    /* +QGPSLOC: <UTC>,<lat>,<lon>,<hdop>,<alt>,<fix>,<cog>,<spkm>,<spkn>,<date>,<nsat> */
    ec20_res_t res = ec20_cmd_query(dev, "AT+QGPSLOC=2", "+QGPSLOC:", line, sizeof(line),
                                        EC20_CFG_DEFAULT_TIMEOUT);
    if (res != EC20_OK) {
        return res; /* +CME ERROR: 516 = belum fix */
    }
    memset(loc, 0, sizeof(*loc));
    ec20_field(line, 0, loc->utc, sizeof(loc->utc));
    if (!ec20_field(line, 1, f, sizeof(f))) return EC20_ERR_PARSE;
    loc->latitude = parse_coord(f);
    if (!ec20_field(line, 2, f, sizeof(f))) return EC20_ERR_PARSE;
    loc->longitude = parse_coord(f);
    if (ec20_field(line, 3, f, sizeof(f))) loc->hdop = (float)strtod(f, NULL);
    if (ec20_field(line, 4, f, sizeof(f))) loc->altitude = (float)strtod(f, NULL);
    int32_t v = 0;
    if (ec20_field_int(line, 5, &v)) loc->fix = (int)v;
    if (ec20_field(line, 6, f, sizeof(f))) loc->cog = (float)strtod(f, NULL);
    if (ec20_field(line, 7, f, sizeof(f))) loc->speed_kmh = (float)strtod(f, NULL);
    ec20_field(line, 9, loc->date, sizeof(loc->date));
    if (ec20_field(line, 10, f, sizeof(f))) loc->nsat = atoi(f);
    return EC20_OK;
}

#endif /* EC20_CFG_USE_GNSS */
