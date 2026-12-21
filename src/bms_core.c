#include "bms_core.h"

/* Placed in .econst (Flash) on C28x; no .cinit RAM copy required. */
static const uint16_t HEX_DIGITS[16] = {
    '0', '1', '2', '3', '4', '5', '6', '7',
    '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'
};

static uint16_t hex_nibble(uint16_t ch, uint16_t *ok)
{
    ch &= 0xFFU;
    if (ch >= '0' && ch <= '9') {
        return (uint16_t)(ch - '0');
    }
    if (ch >= 'A' && ch <= 'F') {
        return (uint16_t)(ch - 'A' + 10U);
    }
    if (ch >= 'a' && ch <= 'f') {
        return (uint16_t)(ch - 'a' + 10U);
    }
    *ok = 0U;
    return 0U;
}

static uint16_t parse_hex_u8(const uint16_t *p, uint16_t *ok)
{
    uint16_t hi = hex_nibble(p[0], ok);
    uint16_t lo = hex_nibble(p[1], ok);
    return (uint16_t)((hi << 4) | lo);
}

static uint16_t parse_hex_u16(const uint16_t *p, uint16_t *ok)
{
    uint16_t b0 = parse_hex_u8(p, ok);
    uint16_t b1 = parse_hex_u8(p + 2, ok);
    return (uint16_t)((b0 << 8) | b1);
}

static void bms_clear_telemetry(bms_state_t *st)
{
    st->data.has_soc = 0U;
    st->data.soc_updated = 0U;
    st->data.has_limits = 0U;
    st->data.has_alarms = 0U;
    st->limits_age = 0U;
    st->soc_age = 0U;
    st->soc_warn_cnt = 0U;
    st->soc_crit_cnt = 0U;
    st->soc_stop_cnt = 0U;

    st->jk.cell_uv_mv = 0U;
    st->jk.cell_ov_mv = 0U;
    st->jk.cell_soc100_mv = 0U;
    st->jk.cell_rcv_mv = 0U;
    st->jk.ccl_0p1a = 0U;
    st->jk.dcl_0p1a = 0U;
    st->jk.cell_count = 0U;
    st->jk.chg_en = 1U;
    st->jk.dsg_en = 1U;
    st->jk.chg_mos = 0U;
    st->jk.dsg_mos = 0U;
    st->jk.chg_alarm_blk = 0U;
    st->jk.has_cfg = 0U;
    st->jk.has_switch = 0U;
    st->jk.has_telem = 0U;
}

void bms_state_init(bms_state_t *st)
{
    uint16_t i;

    st->init_magic = 0U;
    st->init_magic2 = 0U;
    st->uart_state = (uint16_t)BMS_UART_IDLE;
    st->tx_len = 0U;
    st->tx_idx = 0U;
    st->rx_len = 0U;
    st->rx_ready = 0U;
    st->rx_started = 0U;
    st->rx_overflow = 0U;
    st->rx_mode = BMS_RX_MODE_ASCII;
    st->rx_expected_len = 0U;
    st->rx_idle_ms = 0U;

    for (i = 0U; i < BMS_TX_BUF_SIZE; i++) {
        st->tx_buf[i] = 0U;
    }
    for (i = 0U; i < BMS_RX_BUF_SIZE; i++) {
        st->rx_buf[i] = 0U;
    }

    st->active_mode = 0U;
    st->online = 0U;
    st->last_proto_id = 0xFFFFU;
    st->poll_step = 0U;
    st->poll_timer = 0U;
    st->tx_wait_timer = 0U;
    st->rx_wait_timer = 0U;
    st->offline_timer = 0U;
    st->limits_age = 0U;
    st->last_cmd_adr = 0U;
    st->last_cmd_cid2 = 0U;

    st->soc_warn_cnt = 0U;
    st->soc_crit_cnt = 0U;
    st->soc_stop_cnt = 0U;

    st->snapshot_valid = 0U;
    st->saved_eq_v_12v = 0U;
    st->saved_boost_v_12v = 0U;
    st->saved_float_v_12v = 0U;
    st->saved_max_chg_a = 0U;

    st->rx_ok_count = 0U;
    st->rx_err_count = 0U;
    st->timeout_count = 0U;
    st->tx_timeout_count = 0U;

    st->data.pack_v_0p1v = 0U;
    st->data.pack_i_0p1a = 0;
    st->data.soc = 0U;
    st->data.cvl_mv = 0U;
    st->data.dvl_mv = 0U;
    st->data.ccl_0p1a = 0U;
    st->data.dcl_0p1a = 0U;
    st->data.mgmt_flags = 0U;
    st->data.alarm_word = 0U;
    bms_clear_telemetry(st);

    st->init_magic2 = BMS_INIT_MAGIC2;
    st->init_magic = BMS_INIT_MAGIC;
}

uint16_t bms_pylon_lchksum(uint16_t lenid)
{
    uint16_t sum = (uint16_t)(((lenid >> 8) & 0x0FU)
                            + ((lenid >> 4) & 0x0FU)
                            + (lenid & 0x0FU));
    return (uint16_t)((((uint16_t)(~sum) + 1U) & 0x0FU));
}

uint16_t bms_pylon_chksum(const uint16_t *ascii_buf, uint16_t len)
{
    uint16_t i;
    uint16_t sum = 0U;

    for (i = 0U; i < len; i++) {
        sum = (uint16_t)((sum + (ascii_buf[i] & 0xFFU)) & 0xFFFFU);
    }
    return (uint16_t)((((uint16_t)(~sum) + 1U) & 0xFFFFU));
}

uint16_t bms_build_request(uint16_t adr, uint16_t cid2, uint16_t with_info_01,
                           uint16_t *out_buf)
{
    uint16_t lenid = with_info_01 ? 2U : 0U;
    uint16_t lchk = bms_pylon_lchksum(lenid);
    uint16_t idx = 0U;
    uint16_t chk;

    out_buf[idx++] = '~';
    /* VER = 0x20 */
    out_buf[idx++] = '2';
    out_buf[idx++] = '0';
    /* ADR */
    out_buf[idx++] = HEX_DIGITS[(adr >> 4) & 0x0FU];
    out_buf[idx++] = HEX_DIGITS[adr & 0x0FU];
    /* CID1 = 0x46 */
    out_buf[idx++] = '4';
    out_buf[idx++] = '6';
    /* CID2 */
    out_buf[idx++] = HEX_DIGITS[(cid2 >> 4) & 0x0FU];
    out_buf[idx++] = HEX_DIGITS[cid2 & 0x0FU];
    /* LENGTH = (LCHKSUM << 12) | LENID */
    out_buf[idx++] = HEX_DIGITS[lchk & 0x0FU];
    out_buf[idx++] = HEX_DIGITS[(lenid >> 8) & 0x0FU];
    out_buf[idx++] = HEX_DIGITS[(lenid >> 4) & 0x0FU];
    out_buf[idx++] = HEX_DIGITS[lenid & 0x0FU];

    if (with_info_01) {
        out_buf[idx++] = '0';
        out_buf[idx++] = '1';
    }

    chk = bms_pylon_chksum(out_buf + 1, (uint16_t)(idx - 1U));
    out_buf[idx++] = HEX_DIGITS[(chk >> 12) & 0x0FU];
    out_buf[idx++] = HEX_DIGITS[(chk >> 8) & 0x0FU];
    out_buf[idx++] = HEX_DIGITS[(chk >> 4) & 0x0FU];
    out_buf[idx++] = HEX_DIGITS[chk & 0x0FU];
    out_buf[idx++] = '\r';

    return idx;
}

static int16_t div_s16_by_10(int16_t v)
{
    if (v < 0) {
        uint16_t mag = (uint16_t)(-(int32_t)v);
        return (int16_t)(-(int16_t)(mag / 10U));
    }
    return (int16_t)((uint16_t)v / 10U);
}

void bms_select_poll(uint16_t proto_id, uint16_t step,
                     uint16_t *out_adr, uint16_t *out_cid2,
                     uint16_t *out_with_info_01)
{
    uint16_t s = step;
    while (s >= 3U) {
        s = (uint16_t)(s - 3U);
    }

    if (proto_id == 8U) {
        /* Pylontech extended ADR=0x12 (V6.66 Proto 8) */
        *out_adr = 0x12U;
        *out_with_info_01 = 0U;
        if (s == 0U) {
            *out_cid2 = 0x61U;
        } else if (s == 1U) {
            *out_cid2 = 0x62U;
        } else {
            *out_cid2 = 0x63U;
        }
    } else if (proto_id == 3U || proto_id == 11U) {
        /* Pylontech extended ADR=0x02 (V6.66 Proto 3 / 11, jkbms-proxy) */
        *out_adr = 0x02U;
        *out_with_info_01 = 0U;
        if (s == 0U) {
            *out_cid2 = 0x61U;
        } else if (s == 1U) {
            *out_cid2 = 0x62U;
        } else {
            *out_cid2 = 0x63U;
        }
    } else {
        /* Proto 2 (and fallback): standard Pylontech 0x42 + 0x44 + 0x63 probe */
        if (s == 0U) {
            *out_adr = 0x01U;
            *out_cid2 = 0x42U;
            *out_with_info_01 = 1U;
        } else if (s == 1U) {
            *out_adr = 0x01U;
            *out_cid2 = 0x44U;
            *out_with_info_01 = 1U;
        } else {
            *out_adr = 0x02U;
            *out_cid2 = 0x63U;
            *out_with_info_01 = 0U;
        }
    }
}

/* Parse Pylontech 0x61 analog summary (V6.66:fn_3E11F3 exact field layout).
 * Strictly disjoint from 0x62 (4..8 B) and 0x63 (9 B): 0x61 is >= 10 B. */
static uint16_t parse_cmd_0x61(const uint16_t *info_ascii, uint16_t info_bytes,
                               bms_data_t *out)
{
    uint16_t ok = 1U;
    uint16_t raw_v;
    uint16_t raw_i_u;
    int16_t  raw_i;
    uint16_t soc;

    if (info_bytes < 10U) {
        return 0U;
    }

    raw_v = parse_hex_u16(info_ascii + 0U, &ok);   /* 0.01 V */
    raw_i_u = parse_hex_u16(info_ascii + 4U, &ok); /* 0.01 A signed */
    soc = parse_hex_u8(info_ascii + 8U, &ok);      /* 0..100 % */

    if (!ok || soc > 100U) {
        return 0U;
    }

    raw_i = (int16_t)raw_i_u;
    out->pack_v_0p1v = (uint16_t)(raw_v / 10U);
    out->pack_i_0p1a = div_s16_by_10(raw_i);
    out->soc = soc;
    out->has_soc = 1U;
    out->soc_updated = 1U;
    return 1U;
}

/* Parse Pylontech 0x62 alarm/protection status (4..8 B, disjoint from 0x63=9 B and 0x61>=10 B) */
static uint16_t parse_cmd_0x62(const uint16_t *info_ascii, uint16_t info_bytes,
                               bms_data_t *out)
{
    uint16_t ok = 1U;
    uint16_t prot_hi;
    uint16_t prot_lo;

    if (info_bytes < 4U || info_bytes > 8U) {
        return 0U;
    }

    prot_hi = parse_hex_u8(info_ascii + 0U, &ok);
    prot_lo = parse_hex_u8(info_ascii + 2U, &ok);
    if (!ok) {
        return 0U;
    }

    /* Map non-zero protection bits into V6.17 BMS alarm word (0xE6AB) */
    out->alarm_word = (uint16_t)((prot_hi << 8) | prot_lo);
    out->has_alarms = 1U;
    return 1U;
}

/* Parse Pylontech 0x63 charge/discharge management (exact 9 B = LENID 0x012) */
static uint16_t parse_cmd_0x63(const uint16_t *info_ascii, uint16_t info_bytes,
                               bms_data_t *out)
{
    uint16_t ok = 1U;
    uint16_t cvl_mv;
    uint16_t dvl_mv;
    uint16_t ccl_0p1a;
    uint16_t dcl_0p1a;
    uint16_t mgmt;

    if (info_bytes != 9U) {
        return 0U;
    }

    cvl_mv = parse_hex_u16(info_ascii + 0U, &ok);   /* mV (0.001 V) */
    dvl_mv = parse_hex_u16(info_ascii + 4U, &ok);   /* mV (0.001 V) */
    ccl_0p1a = parse_hex_u16(info_ascii + 8U, &ok); /* 0.1 A */
    dcl_0p1a = parse_hex_u16(info_ascii + 12U, &ok);/* 0.1 A */
    mgmt = parse_hex_u8(info_ascii + 16U, &ok);     /* bit7=CHG_EN, bit6=DSG_EN */

    if (!ok) {
        return 0U;
    }

    out->cvl_mv = cvl_mv;
    out->dvl_mv = dvl_mv;
    out->ccl_0p1a = ccl_0p1a;
    out->dcl_0p1a = dcl_0p1a;
    out->mgmt_flags = mgmt;
    out->has_limits = 1U;
    return 1U;
}

/* Parse Pylontech 0x42 analog telemetry (cell count M, temp count N, I, V, Ah) */
static uint16_t parse_cmd_0x42(const uint16_t *info_ascii, uint16_t info_bytes,
                               bms_data_t *out)
{
    uint16_t ok = 1U;
    uint16_t cells;
    uint16_t temps;
    uint16_t off;
    uint16_t raw_i_u;
    int16_t  raw_i;
    uint16_t raw_v_mv;
    uint16_t rem_cap;
    uint16_t tot_cap;
    uint32_t soc_calc;

    if (info_bytes < 16U) {
        return 0U;
    }

    cells = parse_hex_u8(info_ascii + 4U, &ok); /* info[2] = cell count */
    if (!ok || cells == 0U || cells > 16U) {
        return 0U;
    }

    off = (uint16_t)(3U + cells * 2U); /* byte index of temp count */
    if ((uint16_t)(off + 10U) > info_bytes) {
        return 0U;
    }

    temps = parse_hex_u8(info_ascii + (uint16_t)(off * 2U), &ok);
    if (!ok || temps > 10U) {
        return 0U;
    }

    off = (uint16_t)(off + 1U + temps * 2U); /* byte index of pack current */
    if ((uint16_t)(off + 9U) > info_bytes) {
        return 0U;
    }

    raw_i_u = parse_hex_u16(info_ascii + (uint16_t)(off * 2U), &ok);          /* 0.01 A */
    raw_v_mv = parse_hex_u16(info_ascii + (uint16_t)((off + 2U) * 2U), &ok);  /* mV */
    rem_cap = parse_hex_u16(info_ascii + (uint16_t)((off + 4U) * 2U), &ok);
    /* off + 6 is user-defined count byte (2 = 16-bit cap, 4 = extended 24-bit cap) */
    {
        uint16_t user_def = parse_hex_u8(info_ascii + (uint16_t)((off + 6U) * 2U), &ok);
        tot_cap = parse_hex_u16(info_ascii + (uint16_t)((off + 7U) * 2U), &ok);
        if (!ok) {
            return 0U;
        }

        raw_i = (int16_t)raw_i_u;
        out->pack_i_0p1a = div_s16_by_10(raw_i);
        out->pack_v_0p1v = (uint16_t)(raw_v_mv / 100U);

        if (user_def == 4U && (rem_cap == 0xFFFFU || tot_cap == 0xFFFFU)) {
            /* Extended 24-bit capacities follow 2-byte cycle count at off+11..off+16 */
            if ((uint16_t)(off + 17U) <= info_bytes) {
                uint32_t rem_ext = ((uint32_t)parse_hex_u8(info_ascii + (uint16_t)((off + 11U) * 2U), &ok) << 16)
                                 | (uint32_t)parse_hex_u16(info_ascii + (uint16_t)((off + 12U) * 2U), &ok);
                uint32_t tot_ext = ((uint32_t)parse_hex_u8(info_ascii + (uint16_t)((off + 14U) * 2U), &ok) << 16)
                                 | (uint32_t)parse_hex_u16(info_ascii + (uint16_t)((off + 15U) * 2U), &ok);
                if (!ok) {
                    return 0U;
                }
                if (tot_ext > 0UL) {
                    /* Scale down by 256 so rem_ext * 100 cannot overflow uint32_t */
                    uint32_t r_s = rem_ext >> 8;
                    uint32_t t_s = tot_ext >> 8;
                    if (t_s > 0UL) {
                        soc_calc = (r_s * 100UL + (t_s >> 1)) / t_s;
                        if (soc_calc > 100UL) {
                            soc_calc = 100UL;
                        }
                        out->soc = (uint16_t)soc_calc;
                        out->has_soc = 1U;
                        out->soc_updated = 1U;
                    }
                }
            }
        } else if (tot_cap > 0U && rem_cap != 0xFFFFU && tot_cap != 0xFFFFU) {
            soc_calc = ((uint32_t)rem_cap * 100UL + (uint32_t)(tot_cap >> 1))
                       / (uint32_t)tot_cap;
            if (soc_calc > 100UL) {
                soc_calc = 100UL;
            }
            out->soc = (uint16_t)soc_calc;
            out->has_soc = 1U;
            out->soc_updated = 1U;
        }
    }
    return 1U;
}

/* Parse Pylontech 0x44 alarm info */
static uint16_t parse_cmd_0x44(const uint16_t *info_ascii, uint16_t info_bytes,
                               bms_data_t *out)
{
    uint16_t ok = 1U;
    uint16_t cells;
    uint16_t temps;
    uint16_t off;
    uint16_t i;
    uint16_t alarm = 0U;

    if (info_bytes < 10U) {
        return 0U;
    }

    cells = parse_hex_u8(info_ascii + 4U, &ok);
    if (!ok || cells == 0U || cells > 16U) {
        return 0U;
    }

    off = (uint16_t)(3U + cells);
    if ((uint16_t)(off + 6U) > info_bytes) {
        return 0U;
    }

    temps = parse_hex_u8(info_ascii + (uint16_t)(off * 2U), &ok);
    if (!ok || temps > 10U) {
        return 0U;
    }

    off = (uint16_t)(off + 1U + temps);
    if ((uint16_t)(off + 5U) > info_bytes) {
        return 0U;
    }

    /* Inspect charge/discharge/voltage/temp alarm status bytes (non-zero = alarm) */
    for (i = 0U; i < 5U; i++) {
        uint16_t v = parse_hex_u8(info_ascii + (uint16_t)((off + i) * 2U), &ok);
        if (!ok) {
            return 0U;
        }
        if (v == 2U) {
            /* 0x02 = upper/lower protection limit in Pylontech 0x44 */
            alarm |= (uint16_t)(1U << i);
        }
    }

    out->alarm_word = alarm;
    out->has_alarms = 1U;
    return 1U;
}

uint16_t bms_parse_frame(const uint16_t *frame, uint16_t len,
                         uint16_t expected_adr, uint16_t expected_cid2,
                         bms_data_t *out_data)
{
    uint16_t ok = 1U;
    uint16_t adr;
    uint16_t cid1;
    uint16_t rtn;
    uint16_t length_field;
    uint16_t lchk_rx;
    uint16_t lenid;
    uint16_t chk_rx;
    uint16_t chk_calc;
    uint16_t info_bytes;

    out_data->soc_updated = 0U;

    /* Minimum frame: '~' + 12 header ASCII + 4 CHKSUM ASCII + '\r' = 18 */
    if (len < 18U || len > BMS_RX_BUF_SIZE) {
        return 0U;
    }
    if ((frame[0] & 0xFFU) != '~' || (frame[len - 1U] & 0xFFU) != '\r') {
        return 0U;
    }

    /* Validate header ADR, CID1 == 0x46, RTN == 0x00, LENGTH, and CHKSUM */
    adr = parse_hex_u8(frame + 3U, &ok);
    cid1 = parse_hex_u8(frame + 5U, &ok);
    rtn = parse_hex_u8(frame + 7U, &ok);
    length_field = parse_hex_u16(frame + 9U, &ok);
    chk_rx = parse_hex_u16(frame + (uint16_t)(len - 5U), &ok);
    if (!ok || adr != expected_adr || cid1 != 0x46U || rtn != 0x00U) {
        return 0U;
    }

    lchk_rx = (uint16_t)((length_field >> 12) & 0x0FU);
    lenid = (uint16_t)(length_field & 0x0FFFU);
    if (lchk_rx != bms_pylon_lchksum(lenid)) {
        return 0U;
    }

    /* Exact length check: 1 (SOI) + 12 (HDR) + lenid (INFO) + 4 (CHK) + 1 (EOI) */
    if ((uint16_t)(18U + lenid) != len || (lenid & 1U) != 0U) {
        return 0U;
    }

    chk_calc = bms_pylon_chksum(frame + 1U, (uint16_t)(len - 6U));
    if (chk_calc != chk_rx) {
        return 0U;
    }

    info_bytes = (uint16_t)(lenid >> 1);
    if (expected_cid2 == 0x61U) {
        return parse_cmd_0x61(frame + 13U, info_bytes, out_data);
    }
    if (expected_cid2 == 0x62U) {
        return parse_cmd_0x62(frame + 13U, info_bytes, out_data);
    }
    if (expected_cid2 == 0x63U) {
        return parse_cmd_0x63(frame + 13U, info_bytes, out_data);
    }
    if (expected_cid2 == 0x42U) {
        return parse_cmd_0x42(frame + 13U, info_bytes, out_data);
    }
    if (expected_cid2 == 0x44U) {
        return parse_cmd_0x44(frame + 13U, info_bytes, out_data);
    }
    return 0U;
}

static uint32_t read_be_u32(const uint16_t *p)
{
    return (((uint32_t)(p[0] & 0xFFU)) << 24)
         | (((uint32_t)(p[1] & 0xFFU)) << 16)
         | (((uint32_t)(p[2] & 0xFFU)) << 8)
         | ((uint32_t)(p[3] & 0xFFU));
}

static uint16_t clamp_u32_to_u16(uint32_t v)
{
    return (v > 0xFFFFUL) ? 0xFFFFU : (uint16_t)v;
}

static int16_t div_s32_by_100(int32_t v)
{
    uint32_t q;
    if (v < 0L) {
        uint32_t mag = (uint32_t)(-(v + 1L)) + 1UL;
        q = mag / 100UL;
        if (q > 32767UL) {
            return (int16_t)(-32767);
        }
        return (int16_t)(-(int32_t)q);
    }
    q = (uint32_t)v / 100UL;
    if (q > 32767UL) {
        return (int16_t)32767;
    }
    return (int16_t)q;
}

uint16_t bms_modbus_crc16(const uint16_t *buf, uint16_t len)
{
    uint16_t crc = 0xFFFFU;
    uint16_t i;
    uint16_t b;

    for (i = 0U; i < len; i++) {
        crc ^= (uint16_t)(buf[i] & 0x00FFU);
        for (b = 0U; b < 8U; b++) {
            if ((crc & 0x0001U) != 0U) {
                crc = (uint16_t)((crc >> 1) ^ 0xA001U);
            } else {
                crc = (uint16_t)(crc >> 1);
            }
        }
    }
    return crc;
}

void bms_select_jk_poll(uint16_t step, uint16_t *out_slave,
                        uint16_t *out_start_reg, uint16_t *out_qty,
                        uint16_t *out_poll_kind)
{
    *out_slave = BMS_JK_SLAVE_ADDR;
    if (step == 0U) {
        *out_start_reg = 0x1290U;
        *out_qty = 25U;
        *out_poll_kind = BMS_JK_POLL_TELEM;
    } else if (step == 1U) {
        *out_start_reg = 0x1004U;
        *out_qty = 28U;
        *out_poll_kind = BMS_JK_POLL_CFG;
    } else {
        *out_start_reg = 0x106CU;
        *out_qty = 6U;
        *out_poll_kind = BMS_JK_POLL_SWITCH;
    }
}

uint16_t bms_build_jk_request(uint16_t slave, uint16_t start_reg, uint16_t qty,
                              uint16_t *out_buf)
{
    uint16_t crc;

    out_buf[0] = (uint16_t)(slave & 0x00FFU);
    out_buf[1] = BMS_JK_FC_READ;
    out_buf[2] = (uint16_t)((start_reg >> 8) & 0x00FFU);
    out_buf[3] = (uint16_t)(start_reg & 0x00FFU);
    out_buf[4] = (uint16_t)((qty >> 8) & 0x00FFU);
    out_buf[5] = (uint16_t)(qty & 0x00FFU);
    crc = bms_modbus_crc16(out_buf, 6U);
    out_buf[6] = (uint16_t)(crc & 0x00FFU);        /* CRC Lo */
    out_buf[7] = (uint16_t)((crc >> 8) & 0x00FFU); /* CRC Hi */
    return 8U;
}

static void jk_recompute_limits(const bms_jk_cache_t *jk, uint16_t unit_12v,
                                bms_data_t *out)
{
    uint16_t cells = 0U;
    uint16_t cell_cvl_mv = 0U;
    uint16_t chg_allowed;
    uint16_t dsg_allowed;
    uint16_t mgmt = 0U;

    if (!jk->has_cfg) {
        return;
    }

    if (jk->has_switch && jk->cell_count >= 4U && jk->cell_count <= 24U) {
        cells = jk->cell_count;
    } else if (unit_12v >= 1U && unit_12v <= 4U) {
        cells = (uint16_t)(unit_12v * 4U);
    }
    if (cells == 0U) {
        return;
    }

    /* Priority: V1.1 VolCellRCV (0x1020) -> V1.0 VolSOC100% (0x1018) -> VolCellOV - 100 mV */
    if (jk->cell_rcv_mv >= 2500U && jk->cell_rcv_mv <= 4250U) {
        cell_cvl_mv = jk->cell_rcv_mv;
    } else if (jk->cell_soc100_mv >= 2500U && jk->cell_soc100_mv <= 4250U) {
        cell_cvl_mv = jk->cell_soc100_mv;
    } else if (jk->cell_ov_mv >= 2600U && jk->cell_ov_mv <= 4350U) {
        cell_cvl_mv = (uint16_t)(jk->cell_ov_mv - 100U);
    }

    /* Never command CVL within 50 mV of Cell OVP */
    if (cell_cvl_mv > 0U && jk->cell_ov_mv >= 2600U && jk->cell_ov_mv <= 4350U) {
        uint16_t ov_cap = (uint16_t)(jk->cell_ov_mv - 50U);
        if (cell_cvl_mv > ov_cap) {
            cell_cvl_mv = ov_cap;
        }
    }

    if (cell_cvl_mv == 0U) {
        return;
    }

    out->cvl_mv = clamp_u32_to_u16((uint32_t)cell_cvl_mv * (uint32_t)cells);
    if (jk->cell_uv_mv >= 2000U && jk->cell_uv_mv <= 3500U) {
        out->dvl_mv = clamp_u32_to_u16((uint32_t)(jk->cell_uv_mv + 100U) * (uint32_t)cells);
    } else {
        out->dvl_mv = 0U;
    }

    chg_allowed = (jk->chg_alarm_blk == 0U) ? 1U : 0U;
    if (jk->has_telem && jk->chg_mos == 0U) {
        chg_allowed = 0U;
    }
    if (jk->has_switch && jk->chg_en == 0U) {
        chg_allowed = 0U;
    }

    dsg_allowed = 1U;
    if (jk->has_telem && jk->dsg_mos == 0U) {
        dsg_allowed = 0U;
    }
    if (jk->has_switch && jk->dsg_en == 0U) {
        dsg_allowed = 0U;
    }

    if (chg_allowed) {
        mgmt |= BMS_MGMT_CHG_ENABLE;
        out->ccl_0p1a = jk->ccl_0p1a;
    } else {
        out->ccl_0p1a = 0U;
    }

    if (dsg_allowed) {
        mgmt |= BMS_MGMT_DSG_ENABLE;
        out->dcl_0p1a = jk->dcl_0p1a;
    } else {
        out->dcl_0p1a = 0U;
    }

    out->mgmt_flags = mgmt;
    out->has_limits = 1U;
}

uint16_t bms_parse_jk_frame(const uint16_t *frame, uint16_t len,
                            uint16_t expected_slave, uint16_t poll_kind,
                            uint16_t unit_12v, bms_jk_cache_t *jk,
                            bms_data_t *out_data)
{
    uint16_t exp_bytes;
    uint16_t crc_rx;
    uint16_t crc_calc;
    const uint16_t *p;

    out_data->soc_updated = 0U;

    if (poll_kind == BMS_JK_POLL_TELEM) {
        exp_bytes = 50U;
    } else if (poll_kind == BMS_JK_POLL_CFG) {
        exp_bytes = 56U;
    } else if (poll_kind == BMS_JK_POLL_SWITCH) {
        exp_bytes = 12U;
    } else {
        return 0U;
    }

    if (len != (uint16_t)(exp_bytes + 5U) || len > BMS_RX_BUF_SIZE) {
        return 0U;
    }
    if ((frame[0] & 0xFFU) != (expected_slave & 0xFFU) ||
        (frame[1] & 0xFFU) != BMS_JK_FC_READ ||
        (frame[2] & 0xFFU) != exp_bytes) {
        return 0U;
    }

    crc_rx = (uint16_t)((frame[len - 2U] & 0xFFU)
                      | ((frame[len - 1U] & 0xFFU) << 8));
    crc_calc = bms_modbus_crc16(frame, (uint16_t)(len - 2U));
    if (crc_rx != crc_calc) {
        return 0U;
    }

    p = frame + 3U;

    if (poll_kind == BMS_JK_POLL_TELEM) {
        uint32_t bat_v_mv = read_be_u32(p + 0U);
        int32_t  bat_i_ma = (int32_t)read_be_u32(p + 8U);
        uint32_t alarm32  = read_be_u32(p + 16U);
        uint16_t soc      = (uint16_t)(p[23] & 0xFFU);
        uint32_t real_alm;
        uint16_t alm16;

        if (soc > 100U) {
            return 0U;
        }

        out_data->pack_v_0p1v = clamp_u32_to_u16(bat_v_mv / 100UL);
        out_data->pack_i_0p1a = div_s32_by_100(bat_i_ma);
        out_data->soc = soc;
        out_data->has_soc = 1U;
        out_data->soc_updated = 1U;

        real_alm = alarm32 & BMS_JK_ALARM_REAL_MASK;
        alm16 = (uint16_t)(real_alm & 0xFFFFUL);
        if ((real_alm >> 16) != 0UL) {
            alm16 |= 0x8000U;
        }
        out_data->alarm_word = alm16;
        out_data->has_alarms = 1U;

        jk->chg_alarm_blk = ((alarm32 & BMS_JK_ALARM_CHG_BLOCK_MASK) != 0UL) ? 1U : 0U;
        jk->chg_mos = ((p[48] & 0xFFU) != 0U) ? 1U : 0U;
        jk->dsg_mos = ((p[49] & 0xFFU) != 0U) ? 1U : 0U;
        jk->has_telem = 1U;

        jk_recompute_limits(jk, unit_12v, out_data);
        return 1U;
    }

    if (poll_kind == BMS_JK_POLL_CFG) {
        jk->cell_uv_mv     = clamp_u32_to_u16(read_be_u32(p + 0U));
        jk->cell_ov_mv     = clamp_u32_to_u16(read_be_u32(p + 8U));
        jk->cell_soc100_mv = clamp_u32_to_u16(read_be_u32(p + 20U));
        jk->cell_rcv_mv    = clamp_u32_to_u16(read_be_u32(p + 28U));
        jk->ccl_0p1a       = clamp_u32_to_u16(read_be_u32(p + 40U) / 100UL);
        jk->dcl_0p1a       = clamp_u32_to_u16(read_be_u32(p + 52U) / 100UL);
        jk->has_cfg        = 1U;

        jk_recompute_limits(jk, unit_12v, out_data);
        return 1U;
    }

    /* BMS_JK_POLL_SWITCH: 0x106C CellCount, 0x1070 BatChargeEN, 0x1074 BatDisChargeEN */
    {
        uint32_t cnt = read_be_u32(p + 0U);
        if (cnt >= 4UL && cnt <= 24UL) {
            jk->cell_count = (uint16_t)cnt;
        }
        jk->chg_en = (read_be_u32(p + 4U) != 0UL) ? 1U : 0U;
        jk->dsg_en = (read_be_u32(p + 8U) != 0UL) ? 1U : 0U;
        jk->has_switch = 1U;

        jk_recompute_limits(jk, unit_12v, out_data);
        return 1U;
    }
}

void bms_restore_fallback(bms_state_t *st, bms_inverter_io_t *io)
{
    st->online = 0U;
    bms_clear_telemetry(st);

    io->e6b8_online = 0U;
    io->e6ab = 0U;
    io->e6a9_soc_bits = 0U;

    if (st->snapshot_valid) {
        if (io->max_chg_a != st->saved_max_chg_a) {
            io->max_chg_a = st->saved_max_chg_a;
            io->notify_reload = 1U;
        }
        if (io->eq_v_12v != st->saved_eq_v_12v ||
            io->boost_v_12v != st->saved_boost_v_12v ||
            io->float_v_12v != st->saved_float_v_12v) {
            io->eq_v_12v = st->saved_eq_v_12v;
            io->boost_v_12v = st->saved_boost_v_12v;
            io->float_v_12v = st->saved_float_v_12v;
            io->notify_reload = 1U;
        }
    }
}

void bms_apply_to_inverter(bms_state_t *st, bms_inverter_io_t *io,
                           uint16_t new_soc_frame)
{
    uint16_t soc;

    /* Snapshot user's pre-BMS battery settings once before first override */
    if (!st->snapshot_valid) {
        st->saved_eq_v_12v = io->eq_v_12v;
        st->saved_boost_v_12v = io->boost_v_12v;
        st->saved_float_v_12v = io->float_v_12v;
        st->saved_max_chg_a = io->max_chg_a;
        st->snapshot_valid = 1U;
    }

    st->online = 1U;
    io->e6b8_online = BMS_E6B8_ONLINE;

    /* 1. SOC + debounced low-SOC protection flags (exact V6.66 fn_3DD907 thresholds) */
    if (st->data.has_soc) {
        soc = st->data.soc;
        if (soc > 100U) {
            soc = 100U;
        }
        io->ram_soc = soc;
        io->reg_soc = soc;

        if (new_soc_frame) {
            /* Faults 30 (warn <=10%) and 31 (crit <=5%), release >=11% */
            if (soc <= BMS_SOC_CRIT_SET) {
                if (st->soc_crit_cnt < BMS_SOC_DEBOUNCE_FRAMES) {
                    st->soc_crit_cnt++;
                }
                if (st->soc_warn_cnt < BMS_SOC_DEBOUNCE_FRAMES) {
                    st->soc_warn_cnt++;
                }
                if (st->soc_warn_cnt >= BMS_SOC_DEBOUNCE_FRAMES) {
                    io->e6a9_soc_bits |= BMS_E6A9_SOC_WARN;
                }
                if (st->soc_crit_cnt >= BMS_SOC_DEBOUNCE_FRAMES) {
                    io->e6a9_soc_bits |= BMS_E6A9_SOC_CRIT;
                }
            } else if (soc <= BMS_SOC_WARN_SET) {
                st->soc_crit_cnt = 0U;
                if (st->soc_warn_cnt < BMS_SOC_DEBOUNCE_FRAMES) {
                    st->soc_warn_cnt++;
                }
                if (st->soc_warn_cnt >= BMS_SOC_DEBOUNCE_FRAMES) {
                    io->e6a9_soc_bits |= BMS_E6A9_SOC_WARN;
                }
            } else if (soc >= BMS_SOC_WARN_CLR) {
                st->soc_warn_cnt = 0U;
                st->soc_crit_cnt = 0U;
                io->e6a9_soc_bits &= (uint16_t)(~(BMS_E6A9_SOC_WARN | BMS_E6A9_SOC_CRIT));
            }

            /* Fault 32 (stop == 0%), release >= 3% */
            if (soc == BMS_SOC_STOP_SET) {
                if (st->soc_stop_cnt < BMS_SOC_DEBOUNCE_FRAMES) {
                    st->soc_stop_cnt++;
                }
                if (st->soc_stop_cnt >= BMS_SOC_DEBOUNCE_FRAMES) {
                    io->e6a9_soc_bits |= BMS_E6A9_SOC_STOP;
                }
            } else if (soc >= BMS_SOC_STOP_CLR) {
                st->soc_stop_cnt = 0U;
                io->e6a9_soc_bits &= (uint16_t)(~BMS_E6A9_SOC_STOP);
            } else {
                st->soc_stop_cnt = 0U;
            }
        }
    }

    /* 2. Alarms */
    if (st->data.has_alarms) {
        io->e6ab = st->data.alarm_word;
    }

    /* 3. Dynamic CCL (0xE20A) and CVL (0xE007..0xE009) from 0x63 */
    if (st->data.has_limits) {
        uint16_t target_ccl;
        uint16_t max_allowed_ccl = io->rated_max_ccl;

        if (max_allowed_ccl == 0U) {
            max_allowed_ccl = st->saved_max_chg_a;
        }

        if ((st->data.mgmt_flags & BMS_MGMT_CHG_ENABLE) == 0U ||
            st->data.ccl_0p1a == 0U) {
            /* BMS forbids charging or requests 0 A: never override with a floor */
            target_ccl = 0U;
        } else {
            /* Quantize down to 0.5 A step (never exceeds BMS CCL) */
            target_ccl = (uint16_t)((st->data.ccl_0p1a / BMS_CCL_STEP_0P1A)
                                    * BMS_CCL_STEP_0P1A);
            if (max_allowed_ccl > 0U && target_ccl > max_allowed_ccl) {
                target_ccl = max_allowed_ccl;
            }
        }

        if (io->max_chg_a != target_ccl) {
            io->max_chg_a = target_ccl;
            io->notify_reload = 1U;
        }

        /* CVL: mV -> 0.1 V -> per-12V unit (floor division never exceeds BMS CVL) */
        if (io->unit_12v >= 1U && io->unit_12v <= 4U && st->data.cvl_mv >= 10000U) {
            uint16_t cvl_0p1v = (uint16_t)(st->data.cvl_mv / 100U);
            uint16_t per_12v = (uint16_t)(cvl_0p1v / io->unit_12v);

            /* Strictly inside (UV_WARN .. OV_DISCONNECT) matching V6.66:fn_3E2206 */
            if (per_12v > io->uv_warn_12v && per_12v < io->ov_disc_12v) {
                if (io->eq_v_12v != per_12v ||
                    io->boost_v_12v != per_12v ||
                    io->float_v_12v != per_12v) {
                    io->eq_v_12v = per_12v;
                    io->boost_v_12v = per_12v;
                    io->float_v_12v = per_12v;
                    io->notify_reload = 1U;
                }
            }
        }
    }
}

uint16_t bms_task_step(bms_state_t *st, bms_inverter_io_t *io)
{
    uint16_t start_tx = 0U;

    io->notify_reload = 0U;
    io->abort_tx = 0U;

    /* Dormant unless Menu 32 (bits 8:7 of *da88) == 0x80 (RS485 BMS) */
    if ((io->da88 & 0x0180U) != 0x0080U) {
        if (st->active_mode) {
            bms_restore_fallback(st, io);
            st->active_mode = 0U;
            st->snapshot_valid = 0U;
            st->uart_state = (uint16_t)BMS_UART_IDLE;
            st->rx_ready = 0U;
            st->rx_len = 0U;
            st->tx_wait_timer = 0U;
            st->rx_wait_timer = 0U;
            st->offline_timer = 0U;
        }
        return 0U;
    }

    if (!st->active_mode) {
        /* Entering RS485 BMS mode cleanly: clear any stale telemetry */
        st->active_mode = 1U;
        st->last_proto_id = io->proto_id;
        bms_clear_telemetry(st);
        st->poll_step = 0U;
        st->poll_timer = BMS_POLL_INTERVAL_TICKS; /* poll immediately */
        st->tx_wait_timer = 0U;
        st->rx_wait_timer = 0U;
        st->offline_timer = 0U;
        st->uart_state = (uint16_t)BMS_UART_IDLE;
        st->rx_ready = 0U;
        st->rx_len = 0U;
        st->rx_idle_ms = 0U;
    } else if (st->last_proto_id != io->proto_id) {
        /* Live Menu 33 protocol change: reset state cleanly & abort any in-flight poll */
        bms_restore_fallback(st, io);
        st->last_proto_id = io->proto_id;
        st->poll_step = 0U;
        st->poll_timer = BMS_POLL_INTERVAL_TICKS;
        st->tx_wait_timer = 0U;
        st->rx_wait_timer = 0U;
        st->offline_timer = 0U;
        st->uart_state = (uint16_t)BMS_UART_IDLE;
        st->rx_ready = 0U;
        st->rx_len = 0U;
        st->rx_started = 0U;
        st->rx_idle_ms = 0U;
        io->abort_tx = 1U;
    }

    /* 1. Handle completed RX frame from 1 ms ISR (parse before clearing rx_ready) */
    if (st->rx_ready) {
        uint16_t len = st->rx_len;
        uint16_t parsed;
        st->uart_state = (uint16_t)BMS_UART_IDLE;
        st->tx_wait_timer = 0U;
        st->rx_wait_timer = 0U;

        if (st->rx_mode == BMS_RX_MODE_MODBUS) {
            parsed = bms_parse_jk_frame(st->rx_buf, len,
                                        st->last_cmd_adr, st->last_cmd_cid2,
                                        io->unit_12v, &st->jk, &st->data);
        } else {
            parsed = bms_parse_frame(st->rx_buf, len,
                                     st->last_cmd_adr, st->last_cmd_cid2,
                                     &st->data);
        }
        st->rx_ready = 0U;

        if (parsed) {
            uint16_t new_soc = st->data.soc_updated;
            st->rx_ok_count++;
            st->offline_timer = 0U;
            if (new_soc) {
                st->soc_age = 0U;
            }
            if ((st->rx_mode == BMS_RX_MODE_ASCII && st->last_cmd_cid2 == 0x63U) ||
                (st->rx_mode == BMS_RX_MODE_MODBUS &&
                 st->last_cmd_cid2 == BMS_JK_POLL_CFG && st->data.has_limits)) {
                st->limits_age = 0U;
            }
            bms_apply_to_inverter(st, io, new_soc);
        } else {
            st->rx_err_count++;
        }
    } else if (st->uart_state == (uint16_t)BMS_UART_TX_ACTIVE ||
               st->uart_state == (uint16_t)BMS_UART_TX_GUARD) {
        /* TX / turnaround watchdog (200 ms) */
        st->tx_wait_timer++;
        if (st->tx_wait_timer >= BMS_TX_TIMEOUT_TICKS) {
            st->tx_wait_timer = 0U;
            st->uart_state = (uint16_t)BMS_UART_IDLE;
            st->tx_idx = 0U;
            st->tx_len = 0U;
            st->tx_timeout_count++;
            io->abort_tx = 1U;
        }
    } else if (st->uart_state == (uint16_t)BMS_UART_RX_WAIT) {
        /* Per-frame RX timeout (400 ms) */
        st->tx_wait_timer = 0U;
        st->rx_wait_timer++;
        if (st->rx_wait_timer >= BMS_RX_TIMEOUT_TICKS) {
            st->rx_wait_timer = 0U;
            st->uart_state = (uint16_t)BMS_UART_IDLE;
            st->rx_len = 0U;
            st->rx_started = 0U;
            st->rx_idle_ms = 0U;
        }
    }

    /* 2. 10-second BMS link-loss, SOC-freshness, and limits-freshness failsafe */
    if (st->online) {
        uint16_t trip = 0U;
        st->offline_timer++;
        st->soc_age++;
        if (st->offline_timer >= BMS_OFFLINE_TICKS ||
            st->soc_age >= BMS_OFFLINE_TICKS) {
            trip = 1U;
        }
        if (st->data.has_limits) {
            st->limits_age++;
            if (st->limits_age >= BMS_OFFLINE_TICKS) {
                trip = 1U;
            }
        }
        if (trip) {
            st->offline_timer = 0U;
            st->timeout_count++;
            bms_restore_fallback(st, io);
        }
    }

    /* 3. Periodic poll scheduler (every 500 ms when UART is idle) */
    if (st->uart_state == (uint16_t)BMS_UART_IDLE) {
        if (st->poll_timer < BMS_POLL_INTERVAL_TICKS) {
            st->poll_timer++;
        }
        if (st->poll_timer >= BMS_POLL_INTERVAL_TICKS) {
            st->poll_timer = 0U;

            if (io->proto_id == BMS_MENU_PROTO_JKB) {
                uint16_t slave = BMS_JK_SLAVE_ADDR;
                uint16_t start_reg = 0x1290U;
                uint16_t qty = 25U;
                uint16_t poll_kind = BMS_JK_POLL_TELEM;

                bms_select_jk_poll(st->poll_step, &slave, &start_reg, &qty, &poll_kind);
                st->poll_step = (st->poll_step >= 2U) ? 0U : (uint16_t)(st->poll_step + 1U);

                st->last_cmd_adr = slave;
                st->last_cmd_cid2 = poll_kind;
                st->rx_mode = BMS_RX_MODE_MODBUS;
                st->rx_expected_len = (uint16_t)(5U + qty * 2U);
                st->tx_len = bms_build_jk_request(slave, start_reg, qty, st->tx_buf);
            } else {
                uint16_t adr = 0x02U;
                uint16_t cid2 = 0x61U;
                uint16_t with_info = 0U;

                bms_select_poll(io->proto_id, st->poll_step,
                                &adr, &cid2, &with_info);
                st->poll_step = (st->poll_step >= 2U) ? 0U : (uint16_t)(st->poll_step + 1U);

                st->last_cmd_adr = adr;
                st->last_cmd_cid2 = cid2;
                st->rx_mode = BMS_RX_MODE_ASCII;
                st->rx_expected_len = 0U;
                st->tx_len = bms_build_request(adr, cid2, with_info, st->tx_buf);
            }

            st->tx_idx = 0U;
            st->tx_wait_timer = 0U;
            st->rx_len = 0U;
            st->rx_started = 0U;
            st->rx_ready = 0U;
            st->rx_overflow = 0U;
            st->rx_idle_ms = 0U;
            st->rx_wait_timer = 0U;
            start_tx = 1U;
        }
    }

    return start_tx;
}

uint16_t bms_menu_proto_clamp(uint16_t val)
{
    if (val >= BMS_MENU_PROTO_COUNT) {
        return BMS_MENU_PROTO_PYL;
    }
    return val;
}

uint16_t bms_menu_save_eval(uint16_t menu_id, uint16_t val,
                            uint16_t *da88_flags, uint16_t *proto_reg,
                            uint16_t *out_eeprom_reg, uint16_t *out_eeprom_val)
{
    if (menu_id == BMS_MENU_RS485_MODE) {
        uint16_t next;
        if (val > 1U) {
            return 2U;
        }
        next = (uint16_t)((*da88_flags & 0xFE7FU) | (uint16_t)(val << 7));
        *da88_flags = next;
        *out_eeprom_reg = 0xE11DU;
        *out_eeprom_val = next;
        return 1U;
    }

    if (menu_id == BMS_MENU_BMS_PROTO) {
        if (val >= BMS_MENU_PROTO_COUNT) {
            return 2U;
        }
        *proto_reg = val;
        *out_eeprom_reg = 0xE21BU;
        *out_eeprom_val = val;
        return 1U;
    }

    return 0U;
}
