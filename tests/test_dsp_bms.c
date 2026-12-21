#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/bms_core.h"
#include "../src/relay_core.h"
#include "../src/fan_core.h"

static void str_to_u16(const char *s, uint16_t *out, uint16_t *out_len)
{
    uint16_t i = 0;
    while (s[i] != '\0') {
        out[i] = (uint16_t)(unsigned char)s[i];
        i++;
    }
    *out_len = i;
}

static void u16_to_str(const uint16_t *in, uint16_t len, char *out)
{
    uint16_t i;
    for (i = 0; i < len; i++) {
        out[i] = (char)(in[i] & 0xFFU);
    }
    out[len] = '\0';
}

/* Helper to build a valid Pylontech ASCII response frame with proper LCHKSUM + CHKSUM */
static uint16_t build_response_frame(uint16_t adr, uint16_t rtn,
                                     const char *info_hex, uint16_t *out)
{
    static const char HEX[] = "0123456789ABCDEF";
    uint16_t lenid = (uint16_t)strlen(info_hex);
    uint16_t lchk = bms_pylon_lchksum(lenid);
    uint16_t idx = 0;
    uint16_t i;
    uint16_t chk;

    out[idx++] = '~';
    out[idx++] = '2'; out[idx++] = '0';
    out[idx++] = (uint16_t)HEX[(adr >> 4) & 0xFU];
    out[idx++] = (uint16_t)HEX[adr & 0xFU];
    out[idx++] = '4'; out[idx++] = '6';
    out[idx++] = (uint16_t)HEX[(rtn >> 4) & 0xFU];
    out[idx++] = (uint16_t)HEX[rtn & 0xFU];
    out[idx++] = (uint16_t)HEX[lchk & 0xFU];
    out[idx++] = (uint16_t)HEX[(lenid >> 8) & 0xFU];
    out[idx++] = (uint16_t)HEX[(lenid >> 4) & 0xFU];
    out[idx++] = (uint16_t)HEX[lenid & 0xFU];

    for (i = 0; i < lenid; i++) {
        out[idx++] = (uint16_t)(unsigned char)info_hex[i];
    }

    chk = bms_pylon_chksum(out + 1, (uint16_t)(idx - 1U));
    out[idx++] = (uint16_t)HEX[(chk >> 12) & 0xFU];
    out[idx++] = (uint16_t)HEX[(chk >> 8) & 0xFU];
    out[idx++] = (uint16_t)HEX[(chk >> 4) & 0xFU];
    out[idx++] = (uint16_t)HEX[chk & 0xFU];
    out[idx++] = '\r';
    return idx;
}

static bms_inverter_io_t make_default_48v_io(void)
{
    bms_inverter_io_t io;
    memset(&io, 0, sizeof(io));
    io.da88          = 0x0080U; /* RS485 BMS enabled (Menu 32 = 485) */
    io.proto_id      = 3U;      /* PYL extended (0x61/0x62/0x63, ADR=0x02) */
    io.unit_12v      = 4U;      /* 48V system (4 x 12V units) */
    io.rated_max_ccl = 800U;    /* 80.0 A rated max (HF4850S80-H) */
    io.ov_disc_12v   = 150U;    /* 60.0 V overvoltage disconnect */
    io.uv_warn_12v   = 124U;    /* 49.6 V undervoltage warning */
    io.eq_v_12v      = 142U;    /* 56.8 V user default */
    io.boost_v_12v   = 142U;
    io.float_v_12v   = 142U;
    io.max_chg_a     = 600U;    /* 60.0 A user default */
    return io;
}

static void test_golden_request_vectors(void)
{
    uint16_t buf[BMS_TX_BUF_SIZE];
    char s[BMS_TX_BUF_SIZE + 1];
    uint16_t n;

    /* Exact V6.66 / Pylontech RS485 v3.5 TX frames */
    n = bms_build_request(0x02U, 0x61U, 0U, buf);
    assert(n == 18U);
    u16_to_str(buf, n, s);
    assert(strcmp(s, "~200246610000FDAB\r") == 0);

    n = bms_build_request(0x02U, 0x62U, 0U, buf);
    assert(n == 18U);
    u16_to_str(buf, n, s);
    assert(strcmp(s, "~200246620000FDAA\r") == 0);

    n = bms_build_request(0x02U, 0x63U, 0U, buf);
    assert(n == 18U);
    u16_to_str(buf, n, s);
    assert(strcmp(s, "~200246630000FDA9\r") == 0);

    /* Proto 8 (ADR=0x12) */
    n = bms_build_request(0x12U, 0x61U, 0U, buf);
    assert(n == 18U);
    u16_to_str(buf, n, s);
    assert(strcmp(s, "~201246610000FDAA\r") == 0);

    /* Proto 2 (ADR=0x01, INFO="01", LENGTH=E002) */
    n = bms_build_request(0x01U, 0x42U, 1U, buf);
    assert(n == 20U);
    u16_to_str(buf, n, s);
    assert(strcmp(s, "~20014642E00201FD35\r") == 0);

    n = bms_build_request(0x01U, 0x44U, 1U, buf);
    assert(n == 20U);
    u16_to_str(buf, n, s);
    assert(strcmp(s, "~20014644E00201FD33\r") == 0);

    /* Verify LCHKSUM helper edge cases */
    assert(bms_pylon_lchksum(0x000U) == 0x0U);
    assert(bms_pylon_lchksum(0x002U) == 0xEU);
    assert(bms_pylon_lchksum(0x012U) == 0xDU); /* 0+1+2=3 -> (~3+1)&0xF = 0xD */
    assert(bms_pylon_lchksum(0x072U) == 0x7U); /* 0+7+2=9 -> 7 */

    printf("  [PASS] test_golden_request_vectors\n");
}

static void test_protocol_selector(void)
{
    uint16_t adr, cid2, info;

    /* Proto 3 / 11 -> ADR=0x02, 0x61/0x62/0x63 */
    bms_select_poll(3U, 0U, &adr, &cid2, &info);
    assert(adr == 0x02U && cid2 == 0x61U && info == 0U);
    bms_select_poll(11U, 1U, &adr, &cid2, &info);
    assert(adr == 0x02U && cid2 == 0x62U && info == 0U);
    bms_select_poll(11U, 2U, &adr, &cid2, &info);
    assert(adr == 0x02U && cid2 == 0x63U && info == 0U);

    /* Proto 8 -> ADR=0x12, 0x61/0x62/0x63 */
    bms_select_poll(8U, 0U, &adr, &cid2, &info);
    assert(adr == 0x12U && cid2 == 0x61U && info == 0U);
    bms_select_poll(8U, 2U, &adr, &cid2, &info);
    assert(adr == 0x12U && cid2 == 0x63U && info == 0U);

    /* Proto 2 -> ADR=0x01 0x42/0x44 (INFO="01") + ADR=0x02 0x63 probe */
    bms_select_poll(2U, 0U, &adr, &cid2, &info);
    assert(adr == 0x01U && cid2 == 0x42U && info == 1U);
    bms_select_poll(2U, 1U, &adr, &cid2, &info);
    assert(adr == 0x01U && cid2 == 0x44U && info == 1U);
    bms_select_poll(2U, 2U, &adr, &cid2, &info);
    assert(adr == 0x02U && cid2 == 0x63U && info == 0U);

    printf("  [PASS] test_protocol_selector\n");
}

static void test_parse_0x61_0x62_0x63_and_jkbms_proxy(void)
{
    uint16_t frame[BMS_RX_BUF_SIZE];
    uint16_t len;
    bms_data_t d;
    memset(&d, 0, sizeof(d));

    /* 0x61: V = 53.20 V (0x14C8), I = -12.50 A (0xFB1E), SOC = 76% (0x4C), 10 bytes */
    len = build_response_frame(0x02U, 0x00U, "14C8FB1E4C0000000000", frame);
    assert(bms_parse_frame(frame, len, 0x02U, 0x61U, &d) == 1U);
    assert(d.has_soc == 1U);
    assert(d.pack_v_0p1v == 532U);
    assert(d.pack_i_0p1a == -125);
    assert(d.soc == 76U);

    /* 0x61: positive charging current +25.40 A (0x09EC), SOC = 100% (0x64), 10 bytes */
    len = build_response_frame(0x02U, 0x00U, "15E009EC640000000000", frame);
    assert(bms_parse_frame(frame, len, 0x02U, 0x61U, &d) == 1U);
    assert(d.pack_v_0p1v == 560U);
    assert(d.pack_i_0p1a == 254);
    assert(d.soc == 100U);

    /* 0x61: reject out-of-range SOC = 101% (0x65) */
    len = build_response_frame(0x02U, 0x00U, "15E00000650000000000", frame);
    assert(bms_parse_frame(frame, len, 0x02U, 0x61U, &d) == 0U);

    /* 0x62: alarms 0x0104 (4 bytes = disjoint from 0x63=9 B and 0x61>=10 B) */
    len = build_response_frame(0x02U, 0x00U, "01040000", frame);
    assert(bms_parse_frame(frame, len, 0x02U, 0x62U, &d) == 1U);
    assert(d.has_alarms == 1U);
    assert(d.alarm_word == 0x0104U);

    /* 0x63: CVL=56000mV (0xDAC0), DVL=48000mV (0xBB80), CCL=50.0A (0x01F4),
     *       DCL=100.0A (0x03E8), MGMT=0xC0 (CHG_EN | DSG_EN), exact 9 bytes */
    len = build_response_frame(0x02U, 0x00U, "DAC0BB8001F403E8C0", frame);
    assert(bms_parse_frame(frame, len, 0x02U, 0x63U, &d) == 1U);
    assert(d.has_limits == 1U);
    assert(d.cvl_mv == 56000U);
    assert(d.dvl_mv == 48000U);
    assert(d.ccl_0p1a == 500U);
    assert(d.dcl_0p1a == 1000U);
    assert(d.mgmt_flags == 0xC0U);

    printf("  [PASS] test_parse_0x61_0x62_0x63_and_jkbms_proxy\n");
}

static void test_parse_0x42_and_0x44_16s_pack(void)
{
    uint16_t frame[BMS_RX_BUF_SIZE];
    uint16_t len;
    bms_data_t d;
    memset(&d, 0, sizeof(d));

    /*
     * 16S LiFePO4 0x42 payload:
     * info[0..1] = 00 01 (infoflag, cmd)
     * info[2]    = 10 (16 cells)
     * 16 cells x 3300mV (0CE4) = 32 bytes
     * temp count = 02 (2 temps)
     * 2 temps x 2981 (0BA5 = 25.0C) = 4 bytes
     * pack current = -15.30A (-1530 = 0xFA06)
     * pack voltage = 52800mV (0xCE40)
     * remain cap   = 15000 (0x3A98 = 150.00Ah)
     * user-def     = 02
     * total cap    = 20000 (0x4E20 = 200.00Ah) -> SOC = 75%
     * cycles       = 0010
     */
    const char *payload_42 =
        "0001"
        "10"
        "0CE40CE40CE40CE40CE40CE40CE40CE4"
        "0CE40CE40CE40CE40CE40CE40CE40CE4"
        "02"
        "0BA50BA5"
        "FA06"
        "CE40"
        "3A98"
        "02"
        "4E20"
        "0010";

    len = build_response_frame(0x01U, 0x00U, payload_42, frame);
    assert(len < BMS_RX_BUF_SIZE);
    assert(bms_parse_frame(frame, len, 0x01U, 0x42U, &d) == 1U);
    assert(d.has_soc == 1U);
    assert(d.soc == 75U);
    assert(d.pack_v_0p1v == 528U);
    assert(d.pack_i_0p1a == -153);

    /* 0x42 with user_def == 4 and 0xFFFF sentinel -> 24-bit extended capacity:
     * rem_ext = 140000 mAh (0x0222E0), tot_ext = 280000 mAh (0x0445C0) -> SOC = 50% */
    {
        const char *payload_42_ext =
            "0001"
            "04"
            "0CE40CE40CE40CE4"
            "01"
            "0BA5"
            "0000"
            "CE40"
            "FFFF"
            "04"
            "FFFF"
            "0005"
            "0222E0"
            "0445C0";
        memset(&d, 0, sizeof(d));
        len = build_response_frame(0x01U, 0x00U, payload_42_ext, frame);
        assert(bms_parse_frame(frame, len, 0x01U, 0x42U, &d) == 1U);
        assert(d.has_soc == 1U && d.soc == 50U);
    }

    /* 0x44: 16 cells (all 00), 2 temps (all 00), 5 status bytes (byte 1 = 02 -> bit 1) */
    const char *payload_44 =
        "0001"
        "10"
        "00000000000000000000000000000000"
        "02"
        "0000"
        "0002000000";
    len = build_response_frame(0x01U, 0x00U, payload_44, frame);
    assert(bms_parse_frame(frame, len, 0x01U, 0x44U, &d) == 1U);
    assert(d.has_alarms == 1U);
    assert(d.alarm_word == 0x0002U);

    printf("  [PASS] test_parse_0x42_and_0x44_16s_pack\n");
}

static void test_corrupt_frame_rejections(void)
{
    uint16_t frame[BMS_RX_BUF_SIZE];
    uint16_t len;
    bms_data_t d;
    memset(&d, 0, sizeof(d));

    /* Valid baseline */
    len = build_response_frame(0x02U, 0x00U, "DAC0BB8001F403E8C0", frame);
    assert(bms_parse_frame(frame, len, 0x02U, 0x63U, &d) == 1U);

    /* 1. Corrupt 1 bit in payload -> CHKSUM mismatch */
    frame[14] = (frame[14] == 'A') ? 'B' : 'A';
    assert(bms_parse_frame(frame, len, 0x02U, 0x63U, &d) == 0U);

    /* 2. Bad SOI */
    len = build_response_frame(0x02U, 0x00U, "DAC0BB8001F403E8C0", frame);
    frame[0] = '!';
    assert(bms_parse_frame(frame, len, 0x02U, 0x63U, &d) == 0U);

    /* 3. Bad EOI */
    len = build_response_frame(0x02U, 0x00U, "DAC0BB8001F403E8C0", frame);
    frame[len - 1U] = '\n';
    assert(bms_parse_frame(frame, len, 0x02U, 0x63U, &d) == 0U);

    /* 4. Non-zero RTN (0x02 = CHKSUM error from BMS) */
    len = build_response_frame(0x02U, 0x02U, "DAC0BB8001F403E8C0", frame);
    assert(bms_parse_frame(frame, len, 0x02U, 0x63U, &d) == 0U);

    /* 5. Truncated 0x63 INFO (only 4 bytes instead of exact 9) */
    len = build_response_frame(0x02U, 0x00U, "DAC0BB80", frame);
    assert(bms_parse_frame(frame, len, 0x02U, 0x63U, &d) == 0U);

    /* 6. Cross-command aliasing rejected: 10-byte 0x61 body MUST NOT parse as 0x63! */
    len = build_response_frame(0x02U, 0x00U, "14C8FB1E4C0000000000", frame);
    assert(bms_parse_frame(frame, len, 0x02U, 0x63U, &d) == 0U);
    assert(bms_parse_frame(frame, len, 0x02U, 0x62U, &d) == 0U);

    /* 7. Wrong ADR rejected (reply from ADR=0x12 when ADR=0x02 was polled) */
    len = build_response_frame(0x12U, 0x00U, "DAC0BB8001F403E8C0", frame);
    assert(bms_parse_frame(frame, len, 0x02U, 0x63U, &d) == 0U);

    /* 8. Wrong CID1 rejected (CID1 != 0x46 even with valid checksum) */
    len = build_response_frame(0x02U, 0x00U, "DAC0BB8001F403E8C0", frame);
    frame[5] = '4'; frame[6] = '7';
    {
        static const char HEX[] = "0123456789ABCDEF";
        uint16_t chk = bms_pylon_chksum(frame + 1, (uint16_t)(len - 6U));
        frame[len - 5U] = (uint16_t)HEX[(chk >> 12) & 0xFU];
        frame[len - 4U] = (uint16_t)HEX[(chk >> 8) & 0xFU];
        frame[len - 3U] = (uint16_t)HEX[(chk >> 4) & 0xFU];
        frame[len - 2U] = (uint16_t)HEX[chk & 0xFU];
    }
    assert(bms_parse_frame(frame, len, 0x02U, 0x63U, &d) == 0U);

    /* 9. Bad LCHKSUM (manually tamper nibble 9 and recompute outer CHKSUM) */
    len = build_response_frame(0x02U, 0x00U, "DAC0BB8001F403E8C0", frame);
    frame[9] = (frame[9] == '0') ? '1' : '0';
    {
        static const char HEX[] = "0123456789ABCDEF";
        uint16_t chk = bms_pylon_chksum(frame + 1, (uint16_t)(len - 6U));
        frame[len - 5U] = (uint16_t)HEX[(chk >> 12) & 0xFU];
        frame[len - 4U] = (uint16_t)HEX[(chk >> 8) & 0xFU];
        frame[len - 3U] = (uint16_t)HEX[(chk >> 4) & 0xFU];
        frame[len - 2U] = (uint16_t)HEX[chk & 0xFU];
    }
    assert(bms_parse_frame(frame, len, 0x02U, 0x63U, &d) == 0U);

    /* 10. Garbage non-hex */
    str_to_u16("~200246000000ZZZZ\r", frame, &len);
    assert(bms_parse_frame(frame, len, 0x02U, 0x61U, &d) == 0U);

    printf("  [PASS] test_corrupt_frame_rejections\n");
}

static void test_cvl_ccl_clamping_and_charge_disable(void)
{
    bms_state_t st;
    bms_inverter_io_t io = make_default_48v_io();

    bms_state_init(&st);
    st.data.has_soc = 1U;
    st.data.soc = 80U;
    st.data.has_limits = 1U;
    st.data.cvl_mv = 56000U;   /* 56.0 V -> 560 / 4 = 140 (per-12V unit) */
    st.data.ccl_0p1a = 423U;   /* 42.3 A -> quantized down to 420 (42.0 A) */
    st.data.mgmt_flags = BMS_MGMT_CHG_ENABLE | BMS_MGMT_DSG_ENABLE;

    bms_apply_to_inverter(&st, &io, 1U);
    assert(st.snapshot_valid == 1U);
    assert(st.saved_eq_v_12v == 142U);
    assert(st.saved_max_chg_a == 600U);
    assert(io.eq_v_12v == 140U && io.boost_v_12v == 140U && io.float_v_12v == 140U);
    assert(io.max_chg_a == 420U);
    assert(io.reg_soc == 80U && io.ram_soc == 80U);
    assert(io.e6b8_online == BMS_E6B8_ONLINE);
    assert(io.notify_reload == 1U);

    /* Calling again with identical values must NOT re-trigger notify_reload */
    io.notify_reload = 0U;
    bms_apply_to_inverter(&st, &io, 0U);
    assert(io.notify_reload == 0U);

    /* Over-rated CCL (120.0 A) must clamp to rated_max_ccl (80.0 A) */
    st.data.ccl_0p1a = 1200U;
    bms_apply_to_inverter(&st, &io, 0U);
    assert(io.max_chg_a == 800U);
    assert(io.notify_reload == 1U);

    /* Low CCL (2.3 A) quantizes down to 2.0 A (never exceeds BMS CCL) */
    io.notify_reload = 0U;
    st.data.ccl_0p1a = 23U;
    bms_apply_to_inverter(&st, &io, 0U);
    assert(io.max_chg_a == 20U);

    /* CCL == 0 with CHG_EN == 1 at SOC == 50% MUST stay 0 A (no 5 A override!) */
    st.data.soc = 50U;
    st.data.ccl_0p1a = 0U;
    bms_apply_to_inverter(&st, &io, 1U);
    assert(io.max_chg_a == 0U);

    /* Charge Enable == 0 MUST force 0 A even at SOC == 50% and CCL == 50 A */
    st.data.ccl_0p1a = 500U;
    st.data.mgmt_flags = BMS_MGMT_DSG_ENABLE; /* CHG_EN cleared */
    bms_apply_to_inverter(&st, &io, 0U);
    assert(io.max_chg_a == 0U);

    /* Out-of-bounds CVL (65.0 V >= ov_disc 60.0 V, or 45.0 V <= uv_warn 49.6 V) MUST be ignored */
    st.data.mgmt_flags = BMS_MGMT_CHG_ENABLE;
    st.data.cvl_mv = 65000U; /* 162 >= 150 -> reject */
    bms_apply_to_inverter(&st, &io, 0U);
    assert(io.boost_v_12v == 140U);

    st.data.cvl_mv = 45000U; /* 112 <= 124 -> reject */
    bms_apply_to_inverter(&st, &io, 0U);
    assert(io.boost_v_12v == 140U);

    /* Floor division check: 55.9 V -> 559 / 4 = 139 (55.6 V, never exceeds 55.9 V) */
    st.data.cvl_mv = 55900U;
    bms_apply_to_inverter(&st, &io, 0U);
    assert(io.boost_v_12v == 139U);

    printf("  [PASS] test_cvl_ccl_clamping_and_charge_disable\n");
}

static void test_soc_hysteresis_and_fault_flags(void)
{
    bms_state_t st;
    bms_inverter_io_t io = make_default_48v_io();
    uint16_t i;

    bms_state_init(&st);
    st.data.has_soc = 1U;

    /* Single startup glitch SOC == 0% MUST NOT trip stop/crit/warn! */
    st.data.soc = 0U;
    bms_apply_to_inverter(&st, &io, 1U);
    assert(io.e6a9_soc_bits == 0U);

    /* Non-SOC frames (0x62/0x63) MUST NOT advance SOC debounce counters! */
    for (i = 0; i < 10U; i++) {
        bms_apply_to_inverter(&st, &io, 0U);
    }
    assert(io.e6a9_soc_bits == 0U);

    /* Recovery to 60% resets debounce cleanly */
    st.data.soc = 60U;
    bms_apply_to_inverter(&st, &io, 1U);
    assert(io.e6a9_soc_bits == 0U);

    /* 10% for 4 consecutive SOC frames -> still not tripped; 5th trips WARN (bit 13) */
    st.data.soc = 10U;
    for (i = 0; i < BMS_SOC_DEBOUNCE_FRAMES - 1U; i++) {
        bms_apply_to_inverter(&st, &io, 1U);
        assert(io.e6a9_soc_bits == 0U);
    }
    bms_apply_to_inverter(&st, &io, 1U);
    assert(io.e6a9_soc_bits == BMS_E6A9_SOC_WARN);

    /* 5% for 5 consecutive SOC frames -> WARN + CRIT */
    st.data.soc = 5U;
    for (i = 0; i < BMS_SOC_DEBOUNCE_FRAMES - 1U; i++) {
        bms_apply_to_inverter(&st, &io, 1U);
        assert(io.e6a9_soc_bits == BMS_E6A9_SOC_WARN);
    }
    bms_apply_to_inverter(&st, &io, 1U);
    assert(io.e6a9_soc_bits == (BMS_E6A9_SOC_WARN | BMS_E6A9_SOC_CRIT));

    /* 0% for 5 consecutive SOC frames -> WARN + CRIT + STOP */
    st.data.soc = 0U;
    for (i = 0; i < BMS_SOC_DEBOUNCE_FRAMES - 1U; i++) {
        bms_apply_to_inverter(&st, &io, 1U);
        assert(io.e6a9_soc_bits == (BMS_E6A9_SOC_WARN | BMS_E6A9_SOC_CRIT));
    }
    bms_apply_to_inverter(&st, &io, 1U);
    assert(io.e6a9_soc_bits == BMS_E6A9_SOC_MASK);

    /* Rise to 2% -> STOP remains latched (release requires >= 3%) */
    st.data.soc = 2U;
    bms_apply_to_inverter(&st, &io, 1U);
    assert(io.e6a9_soc_bits == BMS_E6A9_SOC_MASK);

    /* Rise to 3% -> STOP clears, CRIT + WARN remain (release requires >= 11%) */
    st.data.soc = 3U;
    bms_apply_to_inverter(&st, &io, 1U);
    assert(io.e6a9_soc_bits == (BMS_E6A9_SOC_WARN | BMS_E6A9_SOC_CRIT));

    /* Rise to 10% -> CRIT + WARN still latched */
    st.data.soc = 10U;
    bms_apply_to_inverter(&st, &io, 1U);
    assert(io.e6a9_soc_bits == (BMS_E6A9_SOC_WARN | BMS_E6A9_SOC_CRIT));

    /* Rise to 11% -> WARN + CRIT clear */
    st.data.soc = 11U;
    bms_apply_to_inverter(&st, &io, 1U);
    assert(io.e6a9_soc_bits == 0U);

    /* N4: 3 frames at 8% then 2 frames at 4% must raise WARN on frame 5 immediately */
    st.data.soc = 8U;
    for (i = 0; i < 3U; i++) {
        bms_apply_to_inverter(&st, &io, 1U);
        assert(io.e6a9_soc_bits == 0U);
    }
    st.data.soc = 4U;
    bms_apply_to_inverter(&st, &io, 1U);
    assert(io.e6a9_soc_bits == 0U);
    bms_apply_to_inverter(&st, &io, 1U);
    assert(io.e6a9_soc_bits == BMS_E6A9_SOC_WARN);

    /* N1: Genuine 49-byte Pylontech v3.5 0x61 reply (116-char frame) must parse */
    {
        char info49[99];
        uint16_t frame[BMS_RX_BUF_SIZE];
        bms_data_t d;
        memset(info49, '0', 98);
        info49[98] = '\0';
        /* V=53.10V (0x14BE), I=+10.00A (0x03E8), SOC=76% (0x4C) */
        memcpy(info49, "14BE03E84C", 10);
        memset(&d, 0, sizeof(d));
        uint16_t flen = build_response_frame(0x12U, 0x00U, info49, frame);
        assert(flen == 116U);
        assert(bms_parse_frame(frame, flen, 0x12U, 0x61U, &d) == 1U);
        assert(d.has_soc == 1U && d.soc_updated == 1U && d.soc == 76U);
        assert(d.pack_v_0p1v == 531U && d.pack_i_0p1a == 100);
    }

    printf("  [PASS] test_soc_hysteresis_and_fault_flags\n");
}

static void test_end_to_end_task_and_failsafe_timeout(void)
{
    bms_state_t st;
    bms_inverter_io_t io = make_default_48v_io();
    uint16_t tick;
    uint16_t start_tx;

    bms_state_init(&st);

    /* 1. Dormant mode when Menu 32 == SLA (0): no TX, no register changes */
    io.da88 = 0x0000U;
    for (tick = 0; tick < 200U; tick++) {
        assert(bms_task_step(&st, &io) == 0U);
    }
    assert(st.active_mode == 0U);
    assert(io.eq_v_12v == 142U && io.max_chg_a == 600U);

    /* 2. Enable RS485 BMS (Menu 32 = 485) -> first tick triggers immediate 0x61 poll */
    io.da88 = 0x0080U;
    start_tx = bms_task_step(&st, &io);
    assert(start_tx == 1U);
    assert(st.last_cmd_adr == 0x02U && st.last_cmd_cid2 == 0x61U);

    /* Simulate TX watchdog recovery: stuck in TX_ACTIVE for 200 ms -> abort_tx */
    st.uart_state = (uint16_t)BMS_UART_TX_ACTIVE;
    for (tick = 0; tick < BMS_TX_TIMEOUT_TICKS; tick++) {
        bms_task_step(&st, &io);
    }
    assert(st.uart_state == (uint16_t)BMS_UART_IDLE);
    assert(st.tx_timeout_count == 1U);
    assert(io.abort_tx == 1U);

    /* Simulate ISR delivering 0x61 response (SOC=88%, 10 bytes) */
    st.last_cmd_adr = 0x02U;
    st.last_cmd_cid2 = 0x61U;
    st.rx_len = build_response_frame(0x02U, 0x00U, "14D003E8580000000000", st.rx_buf);
    st.rx_ready = 1U;
    assert(bms_task_step(&st, &io) == 0U);
    assert(st.online == 1U);
    assert(io.reg_soc == 88U && io.ram_soc == 88U);
    assert(io.e6b8_online == BMS_E6B8_ONLINE);

    /* Advance 500 ms -> poll 0x62 */
    start_tx = 0U;
    for (tick = 0; tick < BMS_POLL_INTERVAL_TICKS + 2U; tick++) {
        if (bms_task_step(&st, &io)) {
            start_tx = 1U;
            break;
        }
    }
    assert(start_tx == 1U && st.last_cmd_cid2 == 0x62U);
    /* Simulate RX timeout (no response for 400 ms) -> UART returns to IDLE safely */
    st.uart_state = (uint16_t)BMS_UART_RX_WAIT;
    for (tick = 0; tick < BMS_RX_TIMEOUT_TICKS; tick++) {
        assert(bms_task_step(&st, &io) == 0U);
    }
    assert(st.uart_state == (uint16_t)BMS_UART_IDLE);

    /* Next poll must advance to 0x63 */
    start_tx = 0U;
    for (tick = 0; tick < BMS_POLL_INTERVAL_TICKS + 2U; tick++) {
        if (bms_task_step(&st, &io)) {
            start_tx = 1U;
            break;
        }
    }
    assert(start_tx == 1U && st.last_cmd_cid2 == 0x63U);

    /* Deliver 0x63: CVL=55.2V (138 per 12V), CCL=35.0A (350), CHG_EN=1 */
    st.rx_len = build_response_frame(0x02U, 0x00U, "D7A0BB80015E03E8C0", st.rx_buf);
    st.rx_ready = 1U;
    assert(bms_task_step(&st, &io) == 0U);
    assert(io.boost_v_12v == 138U);
    assert(io.max_chg_a == 350U);
    assert(io.notify_reload == 1U);

    /* 3. H3: If 0x61 keeps arriving while 0x63 dies for 10 s, stale limits MUST expire! */
    for (tick = 0; tick < BMS_OFFLINE_TICKS; tick++) {
        if (tick > 0U && (tick % 300U) == 0U) {
            st.last_cmd_adr = 0x02U;
            st.last_cmd_cid2 = 0x61U;
            st.rx_len = build_response_frame(0x02U, 0x00U, "14D003E8580000000000", st.rx_buf);
            st.rx_ready = 1U;
        }
        bms_task_step(&st, &io);
    }
    assert(st.online == 0U);
    assert(io.max_chg_a == 600U && io.boost_v_12v == 142U);

    /* 3b. N2: If 0x63 keeps arriving while 0x61 dies for 10 s, SOC freshness MUST expire! */
    st.last_cmd_adr = 0x02U;
    st.last_cmd_cid2 = 0x61U;
    st.rx_len = build_response_frame(0x02U, 0x00U, "14D003E8580000000000", st.rx_buf);
    st.rx_ready = 1U;
    bms_task_step(&st, &io);
    assert(st.online == 1U && io.reg_soc == 88U);

    for (tick = 0; tick < BMS_OFFLINE_TICKS; tick++) {
        if (tick > 0U && (tick % 300U) == 0U) {
            st.last_cmd_adr = 0x02U;
            st.last_cmd_cid2 = 0x63U;
            st.rx_len = build_response_frame(0x02U, 0x00U, "D7A0BB80015E03E8C0", st.rx_buf);
            st.rx_ready = 1U;
        }
        bms_task_step(&st, &io);
    }
    assert(st.online == 0U);
    assert(st.data.has_soc == 0U);
    assert(io.e6b8_online == 0U);
    assert(io.max_chg_a == 600U && io.boost_v_12v == 142U);
    assert(st.data.has_limits == 0U);
    assert(io.e6b8_online == 0U);
    assert(io.eq_v_12v == 142U && io.boost_v_12v == 142U && io.float_v_12v == 142U);
    assert(io.max_chg_a == 600U);

    /* Next 0x61 after fallback MUST NOT re-apply pre-outage 0x63 limits! */
    st.last_cmd_adr = 0x02U;
    st.last_cmd_cid2 = 0x61U;
    st.rx_len = build_response_frame(0x02U, 0x00U, "14D003E8580000000000", st.rx_buf);
    st.rx_ready = 1U;
    bms_task_step(&st, &io);
    assert(io.max_chg_a == 600U && io.boost_v_12v == 142U);

    /* 4. Reconnect 0x63 and then simulate full 10 s cable unplug */
    st.last_cmd_adr = 0x02U;
    st.last_cmd_cid2 = 0x63U;
    st.rx_len = build_response_frame(0x02U, 0x00U, "D7A0BB80015E03E8C0", st.rx_buf);
    st.rx_ready = 1U;
    bms_task_step(&st, &io);
    assert(st.online == 1U && io.max_chg_a == 350U);

    for (tick = 0; tick < BMS_OFFLINE_TICKS; tick++) {
        if (bms_task_step(&st, &io)) {
            st.uart_state = (uint16_t)BMS_UART_RX_WAIT;
        }
    }
    assert(st.online == 0U);
    assert(io.e6b8_online == 0U);
    assert(io.eq_v_12v == 142U && io.max_chg_a == 600U);

    /* 5. Reconnect and disable Menu 32 -> immediate clean restore */
    st.last_cmd_adr = 0x02U;
    st.last_cmd_cid2 = 0x63U;
    st.rx_len = build_response_frame(0x02U, 0x00U, "D7A0BB80015E03E8C0", st.rx_buf);
    st.rx_ready = 1U;
    bms_task_step(&st, &io);
    assert(st.online == 1U && io.max_chg_a == 350U);

    io.da88 = 0x0000U; /* User sets Menu 32 back to SLA */
    bms_task_step(&st, &io);
    assert(st.active_mode == 0U);
    assert(st.online == 0U);
    assert(st.data.has_limits == 0U);
    assert(io.e6b8_online == 0U);
    assert(io.eq_v_12v == 142U && io.max_chg_a == 600U);
    assert(io.notify_reload == 1U);

    printf("  [PASS] test_end_to_end_task_and_failsafe_timeout\n");
}

static void test_lcd_menu_32_33_save_and_clamp(void)
{
    uint16_t da88 = 0x0025U;  /* unrelated bits set: must be preserved */
    uint16_t proto = 7U;      /* WOW (live stock EEPROM value) */
    uint16_t eeprom_reg = 0U;
    uint16_t eeprom_val = 0U;

    /* Unrelated menu -> pass through to stock fn_3DC348 (rc == 0) */
    assert(bms_menu_save_eval(1U, 2U, &da88, &proto, &eeprom_reg, &eeprom_val) == 0U);
    assert(da88 == 0x0025U && proto == 7U);

    /* Menu 32 = 1 (BMS) -> sets bits 8:7 to 0x80, preserves other bits, writes 0xE11D */
    assert(bms_menu_save_eval(32U, 1U, &da88, &proto, &eeprom_reg, &eeprom_val) == 1U);
    assert(da88 == 0x00A5U);
    assert(eeprom_reg == 0xE11DU && eeprom_val == 0x00A5U);

    /* Menu 32 = 0 (SLA) -> clears bits 8:7, preserves other bits */
    assert(bms_menu_save_eval(32U, 0U, &da88, &proto, &eeprom_reg, &eeprom_val) == 1U);
    assert(da88 == 0x0025U);
    assert(eeprom_reg == 0xE11DU && eeprom_val == 0x0025U);

    /* Menu 32 = 2 (invalid on V6.17) -> rejected (rc == 2), state unchanged */
    assert(bms_menu_save_eval(32U, 2U, &da88, &proto, &eeprom_reg, &eeprom_val) == 2U);
    assert(da88 == 0x0025U);

    /* Menu 33 = 8 (PYL) -> writes proto=8 and EEPROM 0xE21B */
    assert(bms_menu_save_eval(33U, 8U, &da88, &proto, &eeprom_reg, &eeprom_val) == 1U);
    assert(proto == 8U);
    assert(eeprom_reg == 0xE21BU && eeprom_val == 8U);

    /* Menu 33 = 9 (JKB - JK BMS RS485 Modbus) -> accepted & writes EEPROM 0xE21B = 9 */
    assert(bms_menu_save_eval(33U, 9U, &da88, &proto, &eeprom_reg, &eeprom_val) == 1U);
    assert(proto == 9U);
    assert(eeprom_reg == 0xE21BU && eeprom_val == 9U);

    /* Menu 33 = 10 (out of range for 10-entry PAC..PYL + JKB table) -> rejected */
    assert(bms_menu_save_eval(33U, 10U, &da88, &proto, &eeprom_reg, &eeprom_val) == 2U);
    assert(proto == 9U);

    /* Clamp helper protects LCD string table lookup against stale EEPROM values */
    assert(bms_menu_proto_clamp(0U) == 0U);
    assert(bms_menu_proto_clamp(8U) == 8U);
    assert(bms_menu_proto_clamp(9U) == 9U);
    assert(bms_menu_proto_clamp(10U) == 8U);
    assert(bms_menu_proto_clamp(0xFFFFU) == 8U);

    printf("  [PASS] test_lcd_menu_32_33_save_and_clamp\n");
}

static void put_be_u32(uint16_t *p, uint32_t v)
{
    p[0] = (uint16_t)((v >> 24) & 0xFFU);
    p[1] = (uint16_t)((v >> 16) & 0xFFU);
    p[2] = (uint16_t)((v >> 8) & 0xFFU);
    p[3] = (uint16_t)(v & 0xFFU);
}

static uint16_t build_jk_fc03_reply(uint16_t slave, const uint16_t *payload,
                                    uint16_t byte_cnt, uint16_t *out)
{
    uint16_t i;
    uint16_t crc;

    out[0] = slave & 0xFFU;
    out[1] = 0x03U;
    out[2] = byte_cnt & 0xFFU;
    for (i = 0U; i < byte_cnt; i++) {
        out[3U + i] = payload[i] & 0xFFU;
    }
    crc = bms_modbus_crc16(out, (uint16_t)(3U + byte_cnt));
    out[3U + byte_cnt] = (uint16_t)(crc & 0xFFU);
    out[4U + byte_cnt] = (uint16_t)((crc >> 8) & 0xFFU);
    return (uint16_t)(5U + byte_cnt);
}

static void test_jk_modbus_requests_and_parsing(void)
{
    uint16_t tx[BMS_TX_BUF_SIZE];
    uint16_t rx[BMS_RX_BUF_SIZE];
    uint16_t pay[64];
    uint16_t n;
    uint16_t slave, reg, qty, kind;
    bms_jk_cache_t jk;
    bms_data_t d;

    /* 1. Verify Modbus CRC-16 against exact example from JK V1.0 PDF p.2:
     *    01 03 00 05 00 02 -> CRC Lo=D4, Hi=0A */
    n = bms_build_jk_request(0x01U, 0x0005U, 2U, tx);
    assert(n == 8U);
    assert(tx[0] == 0x01U && tx[1] == 0x03U && tx[2] == 0x00U && tx[3] == 0x05U);
    assert(tx[4] == 0x00U && tx[5] == 0x02U && tx[6] == 0xD4U && tx[7] == 0x0AU);

    /* 2. Verify 3-step JK poll schedule */
    bms_select_jk_poll(0U, &slave, &reg, &qty, &kind);
    assert(slave == 0x01U && reg == 0x1290U && qty == 25U && kind == BMS_JK_POLL_TELEM);
    n = bms_build_jk_request(slave, reg, qty, tx);
    assert(n == 8U && bms_modbus_crc16(tx, 8U) == 0U);

    bms_select_jk_poll(1U, &slave, &reg, &qty, &kind);
    assert(slave == 0x01U && reg == 0x1004U && qty == 28U && kind == BMS_JK_POLL_CFG);
    n = bms_build_jk_request(slave, reg, qty, tx);
    assert(n == 8U && bms_modbus_crc16(tx, 8U) == 0U);

    bms_select_jk_poll(2U, &slave, &reg, &qty, &kind);
    assert(slave == 0x01U && reg == 0x106CU && qty == 6U && kind == BMS_JK_POLL_SWITCH);
    n = bms_build_jk_request(slave, reg, qty, tx);
    assert(n == 8U && bms_modbus_crc16(tx, 8U) == 0U);

    /* 3. Parse V1.1 telemetry (0x1290, 50 B) with informational GPS/PWD bits ignored */
    memset(&jk, 0, sizeof(jk));
    jk.chg_en = 1U;
    jk.dsg_en = 1U;
    memset(&d, 0, sizeof(d));
    memset(pay, 0, sizeof(pay));
    put_be_u32(pay + 0U, 53250UL);               /* BatVol = 53.250 V -> 532 (0.1 V) */
    put_be_u32(pay + 8U, (uint32_t)(-12500L));   /* BatCurrent = -12.500 A -> -125 */
    put_be_u32(pay + 16U, 0x000C0000UL);         /* BIT18 GPS + BIT19 ModifyPWD only */
    pay[22] = 0x01U;                             /* BalanSta = 1 */
    pay[23] = 77U;                               /* SOC = 77% */
    pay[48] = 1U;                                /* Charge MOS = ON */
    pay[49] = 1U;                                /* Discharge MOS = ON */
    n = build_jk_fc03_reply(0x01U, pay, 50U, rx);
    assert(n == 55U);
    assert(bms_parse_jk_frame(rx, n, 0x01U, BMS_JK_POLL_TELEM, 4U, &jk, &d) == 1U);
    assert(d.has_soc == 1U && d.soc_updated == 1U && d.soc == 77U);
    assert(d.pack_v_0p1v == 532U && d.pack_i_0p1a == -125);
    assert(d.has_alarms == 1U && d.alarm_word == 0U);
    assert(jk.chg_mos == 1U && jk.dsg_mos == 1U && jk.chg_alarm_blk == 0U);

    /* 4. Parse V1.1 settings (0x1004, 56 B): VolCellRCV=3500mV, COC=100A, DcOC=150A */
    memset(pay, 0, sizeof(pay));
    put_be_u32(pay + 0U,  2800UL);   /* 0x1004 VolCellUV */
    put_be_u32(pay + 8U,  3650UL);   /* 0x100C VolCellOV */
    put_be_u32(pay + 20U, 3450UL);   /* 0x1018 VolSOC100% */
    put_be_u32(pay + 28U, 3500UL);   /* 0x1020 VolCellRCV (V1.1) */
    put_be_u32(pay + 40U, 100000UL); /* 0x102C CurBatCOC = 100 A -> 1000 (0.1 A) */
    put_be_u32(pay + 52U, 150000UL); /* 0x1038 CurBatDcOC = 150 A -> 1500 (0.1 A) */
    n = build_jk_fc03_reply(0x01U, pay, 56U, rx);
    assert(n == 61U);
    assert(bms_parse_jk_frame(rx, n, 0x01U, BMS_JK_POLL_CFG, 4U, &jk, &d) == 1U);
    assert(d.has_limits == 1U && d.soc_updated == 0U);
    assert(d.cvl_mv == 56000U);                  /* 16 * 3500 mV (unit_12v=4 fallback) */
    assert(d.dvl_mv == 46400U);                  /* 16 * (2800 + 100) mV */
    assert(d.ccl_0p1a == 1000U && d.dcl_0p1a == 1500U);
    assert((d.mgmt_flags & (BMS_MGMT_CHG_ENABLE | BMS_MGMT_DSG_ENABLE))
           == (BMS_MGMT_CHG_ENABLE | BMS_MGMT_DSG_ENABLE));

    /* 5. V1.0 fallback when VolCellRCV == 0: uses VolSOC100% (3450 mV * 16 = 55200 mV) */
    put_be_u32(pay + 28U, 0UL);
    n = build_jk_fc03_reply(0x01U, pay, 56U, rx);
    assert(bms_parse_jk_frame(rx, n, 0x01U, BMS_JK_POLL_CFG, 4U, &jk, &d) == 1U);
    assert(d.cvl_mv == 55200U);

    /* 6. Fallback when both RCV & SOC100 == 0: uses VolCellOV - 100 mV (3550 * 16 = 56800) */
    put_be_u32(pay + 20U, 0UL);
    n = build_jk_fc03_reply(0x01U, pay, 56U, rx);
    assert(bms_parse_jk_frame(rx, n, 0x01U, BMS_JK_POLL_CFG, 4U, &jk, &d) == 1U);
    assert(d.cvl_mv == 56800U);

    /* 7. Switch block (0x106C, 12 B): 15S pack with BatChargeEN = 0 forces CCL = 0 */
    memset(pay, 0, sizeof(pay));
    put_be_u32(pay + 0U, 15UL); /* CellCount = 15 */
    put_be_u32(pay + 4U, 0UL);  /* BatChargeEN = OFF */
    put_be_u32(pay + 8U, 1UL);  /* BatDisChargeEN = ON */
    n = build_jk_fc03_reply(0x01U, pay, 12U, rx);
    assert(n == 17U);
    assert(bms_parse_jk_frame(rx, n, 0x01U, BMS_JK_POLL_SWITCH, 4U, &jk, &d) == 1U);
    assert(d.cvl_mv == 53250U);                  /* 15 * 3550 mV */
    assert(d.ccl_0p1a == 0U);
    assert((d.mgmt_flags & BMS_MGMT_CHG_ENABLE) == 0U);
    assert((d.mgmt_flags & BMS_MGMT_DSG_ENABLE) != 0U);

    /* Re-enable BatChargeEN, then trip CellOVP (BIT4) -> alarm_word non-zero & CCL=0 */
    put_be_u32(pay + 0U, 16UL);
    put_be_u32(pay + 4U, 1UL);
    n = build_jk_fc03_reply(0x01U, pay, 12U, rx);
    assert(bms_parse_jk_frame(rx, n, 0x01U, BMS_JK_POLL_SWITCH, 4U, &jk, &d) == 1U);
    assert(d.ccl_0p1a == 1000U);

    memset(pay, 0, sizeof(pay));
    put_be_u32(pay + 0U, 56000UL);
    put_be_u32(pay + 16U, 0x00000010UL); /* BIT4 AlarmCellOVP */
    pay[23] = 99U;
    pay[48] = 1U;
    pay[49] = 1U;
    n = build_jk_fc03_reply(0x01U, pay, 50U, rx);
    assert(bms_parse_jk_frame(rx, n, 0x01U, BMS_JK_POLL_TELEM, 4U, &jk, &d) == 1U);
    assert(d.alarm_word == 0x0010U);
    assert(d.ccl_0p1a == 0U && (d.mgmt_flags & BMS_MGMT_CHG_ENABLE) == 0U);

    /* High-word real alarm (BIT16 AlarmChargeMOS) sets bit15 in 16-bit alarm_word & blocks chg */
    put_be_u32(pay + 16U, 0x00010000UL);
    n = build_jk_fc03_reply(0x01U, pay, 50U, rx);
    assert(bms_parse_jk_frame(rx, n, 0x01U, BMS_JK_POLL_TELEM, 4U, &jk, &d) == 1U);
    assert((d.alarm_word & 0x8000U) != 0U);
    assert(d.ccl_0p1a == 0U);

    /* 8. Reject corrupt CRC, wrong slave, Modbus exception, invalid SOC > 100 */
    rx[54] ^= 0x01U;
    assert(bms_parse_jk_frame(rx, n, 0x01U, BMS_JK_POLL_TELEM, 4U, &jk, &d) == 0U);

    pay[23] = 101U;
    n = build_jk_fc03_reply(0x01U, pay, 50U, rx);
    assert(bms_parse_jk_frame(rx, n, 0x01U, BMS_JK_POLL_TELEM, 4U, &jk, &d) == 0U);

    pay[23] = 80U;
    n = build_jk_fc03_reply(0x02U, pay, 50U, rx);
    assert(bms_parse_jk_frame(rx, n, 0x01U, BMS_JK_POLL_TELEM, 4U, &jk, &d) == 0U);

    /* Modbus exception frame (5 B: 01 83 02 C0 F1) */
    rx[0] = 0x01U; rx[1] = 0x83U; rx[2] = 0x02U; rx[3] = 0xC0U; rx[4] = 0xF1U;
    assert(bms_parse_jk_frame(rx, 5U, 0x01U, BMS_JK_POLL_CFG, 4U, &jk, &d) == 0U);

    printf("  [PASS] test_jk_modbus_requests_and_parsing\n");
}

static void test_jk_modbus_end_to_end_and_live_switch(void)
{
    bms_state_t st;
    bms_inverter_io_t io = make_default_48v_io();
    uint16_t pay[64];
    uint16_t tick;
    uint16_t start_tx;

    bms_state_init(&st);
    io.proto_id = BMS_MENU_PROTO_JKB; /* Menu 33 = 9 (JKB) */

    /* 1. First tick issues JK Poll 0 (0x1290, qty=25, binary Modbus mode, expected 55 B) */
    start_tx = bms_task_step(&st, &io);
    assert(start_tx == 1U);
    assert(st.rx_mode == BMS_RX_MODE_MODBUS);
    assert(st.rx_expected_len == 55U);
    assert(st.tx_len == 8U && st.tx_buf[0] == 0x01U && st.tx_buf[1] == 0x03U);
    assert(st.tx_buf[2] == 0x12U && st.tx_buf[3] == 0x90U);

    /* Deliver telemetry reply (SOC=82%, Charge MOS=1, Discharge MOS=1) */
    memset(pay, 0, sizeof(pay));
    put_be_u32(pay + 0U, 53400UL);
    put_be_u32(pay + 8U, 15000UL);
    pay[23] = 82U;
    pay[48] = 1U;
    pay[49] = 1U;
    st.rx_len = build_jk_fc03_reply(0x01U, pay, 50U, st.rx_buf);
    st.rx_ready = 1U;
    assert(bms_task_step(&st, &io) == 0U);
    assert(st.online == 1U && io.e6b8_online == BMS_E6B8_ONLINE);
    assert(io.reg_soc == 82U && io.ram_soc == 82U);

    /* 2. Advance 500 ms -> JK Poll 1 (0x1004, qty=28, expected 61 B) */
    start_tx = 0U;
    for (tick = 0U; tick < BMS_POLL_INTERVAL_TICKS + 2U; tick++) {
        if (bms_task_step(&st, &io)) {
            start_tx = 1U;
            break;
        }
    }
    assert(start_tx == 1U && st.last_cmd_cid2 == BMS_JK_POLL_CFG && st.rx_expected_len == 61U);

    memset(pay, 0, sizeof(pay));
    put_be_u32(pay + 0U,  2800UL);
    put_be_u32(pay + 8U,  3650UL);
    put_be_u32(pay + 28U, 3500UL);  /* RCV = 3.50V -> 56.0V (140 per 12V) */
    put_be_u32(pay + 40U, 50000UL); /* COC = 50.0A -> 500 (0.1A) */
    put_be_u32(pay + 52U, 100000UL);
    st.rx_len = build_jk_fc03_reply(0x01U, pay, 56U, st.rx_buf);
    st.rx_ready = 1U;
    assert(bms_task_step(&st, &io) == 0U);
    assert(io.boost_v_12v == 140U && io.eq_v_12v == 140U && io.float_v_12v == 140U);
    assert(io.max_chg_a == 500U);
    assert(io.notify_reload == 1U);

    /* 3. Advance 500 ms -> JK Poll 2 (0x106C, qty=6, expected 17 B) */
    start_tx = 0U;
    for (tick = 0U; tick < BMS_POLL_INTERVAL_TICKS + 2U; tick++) {
        if (bms_task_step(&st, &io)) {
            start_tx = 1U;
            break;
        }
    }
    assert(start_tx == 1U && st.last_cmd_cid2 == BMS_JK_POLL_SWITCH && st.rx_expected_len == 17U);

    memset(pay, 0, sizeof(pay));
    put_be_u32(pay + 0U, 16UL);
    put_be_u32(pay + 4U, 1UL);
    put_be_u32(pay + 8U, 1UL);
    st.rx_len = build_jk_fc03_reply(0x01U, pay, 12U, st.rx_buf);
    st.rx_ready = 1U;
    assert(bms_task_step(&st, &io) == 0U);
    assert(io.max_chg_a == 500U);

    /* 4. Live Charge MOS OFF on Poll 0 immediately forces max_chg_a = 0 */
    memset(pay, 0, sizeof(pay));
    put_be_u32(pay + 0U, 55800UL);
    pay[23] = 100U;
    pay[48] = 0U; /* Charge MOS OFF */
    pay[49] = 1U;
    st.last_cmd_adr = 0x01U;
    st.last_cmd_cid2 = BMS_JK_POLL_TELEM;
    st.rx_len = build_jk_fc03_reply(0x01U, pay, 50U, st.rx_buf);
    st.rx_ready = 1U;
    assert(bms_task_step(&st, &io) == 0U);
    assert(io.max_chg_a == 0U && io.notify_reload == 1U);

    /* 5. Live Menu 33 switch JKB (9) -> OLT (3) cleanly restores user defaults & starts ASCII */
    io.proto_id = 3U;
    start_tx = bms_task_step(&st, &io);
    assert(start_tx == 1U);
    assert(st.online == 0U && io.e6b8_online == 0U);
    assert(io.boost_v_12v == 142U && io.max_chg_a == 600U);
    assert(io.abort_tx == 1U);
    assert(st.rx_mode == BMS_RX_MODE_ASCII);
    assert(st.last_cmd_adr == 0x02U && st.last_cmd_cid2 == 0x61U);

    printf("  [PASS] test_jk_modbus_end_to_end_and_live_switch\n");
}

static void advance_relay_sec(relay_state_t *st, uint16_t secs)
{
    uint32_t i;
    for (i = 0UL; i < (uint32_t)secs * 1000UL; i++) {
        relay_1ms_tick(st);
    }
}

static void test_relay_std_mode_and_boot_failsafe(void)
{
    relay_state_t st;
    relay_io_t io;
    uint16_t i;

    relay_state_init(&st);
    memset(&io, 0, sizeof(io));
    io.mode         = RELAY_MODE_STD;
    io.ctrl_reg     = 0x7FFFU; /* Stock EEPROM value before first boot */
    io.stock_th_on  = 460U;    /* 46.0 V */
    io.stock_th_off = 520U;    /* 52.0 V */
    io.vbat_raw     = 500U;    /* Between thresholds */

    /* First step clears stale 0xE218 fail-safe and leaves relay OFF */
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);
    assert(io.ctrl_reg == 0U);

    /* Vbat <= Menu 04 (46.0V) integrates 60 ticks then energizes */
    io.vbat_raw = 455U;
    for (i = 0U; i < 59U; i++) {
        relay_eval_step(&st, &io);
        assert(io.relay_out == 0U);
    }
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);
    assert((io.ctrl_reg & RELAY_CTRL_LIVE_ON) != 0U);
    assert(io.stock_cnt == 60U);

    /* Vbat >= Menu 05 (52.0V) decrements 60 -> 0 then turns OFF on next tick */
    io.vbat_raw = 525U;
    for (i = 0U; i < 60U; i++) {
        relay_eval_step(&st, &io);
        assert(io.relay_out == 1U);
    }
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);
    assert((io.ctrl_reg & RELAY_CTRL_LIVE_ON) == 0U);

    printf("  [PASS] test_relay_std_mode_and_boot_failsafe\n");
}

static void test_relay_hysteresis_and_delays(void)
{
    relay_state_t st;
    relay_io_t io;

    relay_state_init(&st);
    memset(&io, 0, sizeof(io));

    /* 1. High-trigger CUR mode: ON >= 15.0 A (3s), OFF <= 11.0 A (10s) */
    io.mode         = RELAY_MODE_CUR;
    io.th_on        = 150U;
    io.th_off       = 110U;
    io.delay_reg    = relay_delay_pack(3U, 10U);
    io.load_cur_01a = 149U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U && (io.ctrl_reg & RELAY_CTRL_PENDING) == 0U);

    /* Exceed threshold -> first eval starts pending (0s elapsed), 2s still OFF, glitch resets */
    io.load_cur_01a = 160U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U && (io.ctrl_reg & RELAY_CTRL_PENDING) != 0U);
    advance_relay_sec(&st, 2U);
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U && (io.ctrl_reg & RELAY_CTRL_PENDING) != 0U);

    io.load_cur_01a = 120U; /* Still below ON threshold while OFF */
    advance_relay_sec(&st, 1U);
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U && (io.ctrl_reg & RELAY_CTRL_PENDING) == 0U);

    /* Even if 5s elapsed BEFORE threshold crossing, countdown starts from 0 (A-L3 fix) */
    advance_relay_sec(&st, 5U);
    io.load_cur_01a = 150U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U && (io.ctrl_reg & RELAY_CTRL_PENDING) != 0U);
    advance_relay_sec(&st, 2U);
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);
    advance_relay_sec(&st, 1U);
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U && (io.ctrl_reg & RELAY_CTRL_LIVE_ON) != 0U);
    assert((io.ctrl_reg & RELAY_CTRL_PENDING) == 0U);

    /* Hysteresis band (11.1..14.9 A): stays ON, not pending */
    io.load_cur_01a = 115U;
    advance_relay_sec(&st, 20U);
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U && (io.ctrl_reg & RELAY_CTRL_PENDING) == 0U);

    /* Drop <= 11.0 A -> waits full 10s T_off before releasing */
    io.load_cur_01a = 110U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U && (io.ctrl_reg & RELAY_CTRL_PENDING) != 0U);
    advance_relay_sec(&st, 9U);
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U && (io.ctrl_reg & RELAY_CTRL_PENDING) != 0U);
    advance_relay_sec(&st, 1U);
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U && (io.ctrl_reg & RELAY_CTRL_PENDING) == 0U);

    /* 2. Low-trigger SOC mode (th_on < th_off): ON <= 20%, OFF >= 80%, instant (0s) */
    io.mode      = RELAY_MODE_SOC;
    io.th_on     = 20U;
    io.th_off    = 80U;
    io.delay_reg = relay_delay_pack(0U, 0U);
    io.soc_pct   = 50U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);

    io.soc_pct = 20U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);

    io.soc_pct = 79U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);

    io.soc_pct = 80U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);

    /* 3. PWR and PV modes */
    io.mode         = RELAY_MODE_PWR;
    io.th_on        = 3000U;
    io.th_off       = 2200U;
    io.load_power_w = 3100U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);
    io.load_power_w = 2100U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);

    io.mode       = RELAY_MODE_PV;
    io.th_on      = 1000U;
    io.th_off     = 500U;
    io.pv_power_w = 1200U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);
    io.pv_power_w = 400U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);

    printf("  [PASS] test_relay_hysteresis_and_delays\n");
}

static void test_relay_grd_and_man_modes(void)
{
    relay_state_t st;
    relay_io_t io;

    relay_state_init(&st);
    memset(&io, 0, sizeof(io));

    /* GRD LOS: ON when grid < 100.0V (1000) with 2s delay */
    io.mode      = RELAY_MODE_GRD;
    io.th_on     = RELAY_GRD_LOSS;
    io.delay_reg = relay_delay_pack(2U, 2U);
    io.vgrid_01v = 2300U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);

    io.vgrid_01v = 0U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U && (io.ctrl_reg & RELAY_CTRL_PENDING) != 0U);
    advance_relay_sec(&st, 2U);
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);

    /* GRD OK: ON when grid >= 100.0V */
    io.th_on     = RELAY_GRD_OK;
    io.delay_reg = 0U;
    io.vgrid_01v = 0U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);
    io.vgrid_01v = 2250U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);

    /* MAN OFF / ON / REM */
    io.mode  = RELAY_MODE_MAN;
    io.th_on = RELAY_MAN_OFF;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);

    io.th_on = RELAY_MAN_ON;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);

    io.th_on    = RELAY_MAN_REM;
    io.ctrl_reg = 0U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U && io.ctrl_reg == 0U);

    io.ctrl_reg = RELAY_CTRL_REM_CMD;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);
    assert(io.ctrl_reg == (RELAY_CTRL_REM_CMD | RELAY_CTRL_LIVE_ON));

    printf("  [PASS] test_relay_grd_and_man_modes\n");
}

static void test_relay_lcd_menus_39_to_42(void)
{
    uint16_t mode = RELAY_MODE_STD;
    uint16_t th_on = 0U;
    uint16_t th_off = 0U;
    uint16_t delay = RELAY_DEFAULT_DELAY_REG;
    uint16_t regs[3];
    uint16_t vals[3];
    relay_disp_t d;

    /* Switching Menu 39 STD -> CUR populates 15.0A / 11.0A and emits 3 EEPROM writes */
    assert(relay_menu_save(RELAY_MENU_MODE, RELAY_MODE_CUR,
                           &mode, &th_on, &th_off, &delay, regs, vals) == 3U);
    assert(mode == RELAY_MODE_CUR && th_on == 150U && th_off == 110U);
    assert(regs[0] == RELAY_REG_ADDR_MODE && vals[0] == RELAY_MODE_CUR);
    assert(regs[1] == RELAY_REG_ADDR_TH_ON && vals[1] == 150U);
    assert(regs[2] == RELAY_REG_ADDR_TH_OFF && vals[2] == 110U);

    /* Menu 40 step in CUR mode (+0.5A / -0.5A, clamped 1.0..30.0A) */
    assert(relay_menu_read(RELAY_MENU_TH_ON, mode, th_on, th_off, delay) == 150U);
    assert(relay_menu_step(RELAY_MENU_TH_ON, mode, 150U, 1) == 155U);
    assert(relay_menu_step(RELAY_MENU_TH_ON, mode, 300U, 1) == 300U);
    assert(relay_menu_step(RELAY_MENU_TH_ON, mode, 10U, -1) == 10U);

    /* Display formatting: CUR -> 15.0 A, PWR -> 3.00 kW, MAN -> REM, STD -> --- */
    relay_menu_format_disp(RELAY_MENU_TH_ON, RELAY_MODE_CUR, 150U, &d);
    assert(d.kind == RELAY_DISP_NUM && d.val == 150U && d.dec_places == 1U && d.unit_icon == RELAY_UNIT_A);

    relay_menu_format_disp(RELAY_MENU_TH_ON, RELAY_MODE_PWR, 3000U, &d);
    assert(d.kind == RELAY_DISP_NUM && d.val == 300U && d.dec_places == 2U && d.unit_icon == RELAY_UNIT_KW);

    relay_menu_format_disp(RELAY_MENU_TH_ON, RELAY_MODE_MAN, RELAY_MAN_REM, &d);
    assert(d.kind == RELAY_DISP_STR && d.val == RELAY_STR_REM);

    relay_menu_format_disp(RELAY_MENU_TH_OFF, RELAY_MODE_MAN, 0U, &d);
    assert(d.kind == RELAY_DISP_STR && d.val == RELAY_STR_DASH);

    /* Menu 39 enum wraparound: TMP (7) +1 -> STD (0), STD (0) -1 -> TMP (7) */
    assert(relay_menu_step(RELAY_MENU_MODE, mode, RELAY_MODE_TMP, 1) == RELAY_MODE_STD);
    assert(relay_menu_step(RELAY_MENU_MODE, mode, RELAY_MODE_STD, -1) == RELAY_MODE_TMP);

    /* Menu 42 delay save preserves existing T_on (A-L1 fix) */
    delay = relay_delay_pack(7U, 15U);
    assert(relay_menu_save(RELAY_MENU_DELAY, 20U,
                           &mode, &th_on, &th_off, &delay, regs, vals) == 1U);
    assert(delay == relay_delay_pack(7U, 20U));
    assert(relay_menu_read(RELAY_MENU_DELAY, mode, th_on, th_off, delay) == 20U);

    /* TMP display formatting: 500 -> 50.0 (dec=1, no unit icon) */
    relay_menu_format_disp(RELAY_MENU_TH_ON, RELAY_MODE_TMP, 500U, &d);
    assert(d.kind == RELAY_DISP_NUM && d.val == 500U && d.dec_places == 1U && d.unit_icon == RELAY_UNIT_NONE);

    /* PWR overflow safety for val=65535 (A-L7 fix) */
    relay_menu_format_disp(RELAY_MENU_TH_ON, RELAY_MODE_PWR, 65535U, &d);
    assert(d.kind == RELAY_DISP_NUM && d.val == 999U);

    printf("  [PASS] test_relay_lcd_menus_39_to_42\n");
}

static void test_relay_tmp_mode_and_failsafe_bounds(void)
{
    relay_state_t st;
    relay_io_t io;

    relay_state_init(&st);
    memset(&io, 0, sizeof(io));

    /* 1. High-trigger TMP mode (cooling fan/alarm): ON >= 50.0 C, OFF <= 42.0 C */
    io.mode         = RELAY_MODE_TMP;
    io.th_on        = 500U;
    io.th_off       = 420U;
    io.delay_reg    = 0U;
    io.temp_max_01c = 499;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);

    io.temp_max_01c = 500;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);

    io.temp_max_01c = 421;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);

    io.temp_max_01c = 420;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);

    /* 2. Low-trigger TMP mode (heater): ON <= 5.0 C, OFF >= 10.0 C, negative temps -> 0 */
    io.th_on        = 50U;
    io.th_off       = 100U;
    io.temp_max_01c = -30; /* -3.0 C clamped to 0.0 C <= 5.0 C -> ON */
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);

    io.temp_max_01c = 100;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);

    /* 3. Out-of-bounds thresholds (both upper & lower) force fail-safe OFF (A-M1/A-M4) */
    io.mode         = RELAY_MODE_CUR;
    io.th_on        = 500U; /* > 300 max for CUR */
    io.th_off       = 100U;
    io.load_cur_01a = 200U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);

    /* Leftover GRD/MAN sub-mode values (0, 1, 2) must fail-safe OFF in every numeric mode */
    assert(!relay_thresholds_valid(RELAY_MODE_CUR, 1U, 0U));
    assert(!relay_thresholds_valid(RELAY_MODE_PWR, 1U, 0U));
    assert(!relay_thresholds_valid(RELAY_MODE_SOC, 2U, 0U));
    assert(!relay_thresholds_valid(RELAY_MODE_PV,  1U, 0U));
    assert(!relay_thresholds_valid(RELAY_MODE_TMP, 1U, 0U));
    io.mode         = RELAY_MODE_PWR;
    io.th_on        = 1U;
    io.th_off       = 0U;
    io.load_power_w = 500U;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);

    io.mode  = RELAY_MODE_MAN;
    io.th_on = 5U; /* > 2 max for MAN */
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U);

    /* 4. Warm reset re-initialization clears 0xE218 fail-safe again (A-H1) */
    io.mode     = RELAY_MODE_MAN;
    io.th_on    = RELAY_MAN_REM;
    io.ctrl_reg = RELAY_CTRL_REM_CMD;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 1U);

    relay_state_init(&st); /* Simulates bms_scib_init() on warm/WDT reset */
    io.ctrl_reg = RELAY_CTRL_REM_CMD | RELAY_CTRL_LIVE_ON;
    relay_eval_step(&st, &io);
    assert(io.relay_out == 0U && io.ctrl_reg == 0U);

    printf("  [PASS] test_relay_tmp_mode_and_failsafe_bounds\n");
}

/* Exact host model of stock V6.17 fn_3DFC97 descriptor validator */
static uint16_t v617_fn_3dfc97_validate(uint16_t val, const uint16_t desc[4])
{
    if (val == 0xFFFFU) {
        return desc[3];
    }
    if (desc[0] == 1U) {
        if (val < desc[1]) { return desc[1]; }
        if (val > desc[2]) { return desc[2]; }
        return val;
    } else {
        int16_t sv  = (int16_t)val;
        int16_t smn = (int16_t)desc[1];
        int16_t smx = (int16_t)desc[2];
        if (sv < smn) { return desc[1]; }
        if (sv > smx) { return desc[2]; }
        return val;
    }
}

static void test_v617_descriptor_validator_model(void)
{
    const uint16_t d_e215[4] = { 1U, 0U, 5U,      0U      };
    const uint16_t d_e216[4] = { 1U, 0U, 0x3C3CU, 0x030FU };
    const uint16_t d_e217[4] = { 1U, 0U, 8U,      0U      };
    const uint16_t d_e218[4] = { 1U, 0U, 1U,      0U      };
    const uint16_t d_e219[4] = { 1U, 0U, 9999U,   150U    };
    const uint16_t d_e21a[4] = { 1U, 0U, 9999U,   110U    };

    /* A-C1 regression guard: Modbus writes 0 and 1 to 0xE218 stay 0 and 1 */
    assert(v617_fn_3dfc97_validate(0U, d_e218) == 0U);
    assert(v617_fn_3dfc97_validate(1U, d_e218) == 1U);
    assert(v617_fn_3dfc97_validate(0xFFFFU, d_e218) == 0U);

    /* Stock live EEPROM values on first patched boot */
    assert(v617_fn_3dfc97_validate(0x7FFFU, d_e215) == 5U);          /* sentinel -> boot normalizes to 0=STD */
    assert(fan_mode_clamp(5U) == FAN_MODE_STD);
    assert(v617_fn_3dfc97_validate(0x0014U, d_e216) == 0x0014U);     /* 0s ON / 20s OFF */
    assert(v617_fn_3dfc97_validate(0x0000U, d_e217) == 0U);          /* STD */
    assert(v617_fn_3dfc97_validate(0x1234U, d_e217) == 8U);          /* corrupt -> sentinel -> 0=STD */
    assert(relay_mode_clamp(8U) == RELAY_MODE_STD);
    assert(v617_fn_3dfc97_validate(0xFFFFU, d_e219) == 150U);
    assert(v617_fn_3dfc97_validate(0xFFFFU, d_e21a) == 110U);

    /* User-configured values survive boot unchanged */
    assert(v617_fn_3dfc97_validate(4U, d_e215) == 4U);
    assert(v617_fn_3dfc97_validate(7U, d_e217) == 7U);

    printf("  [PASS] test_v617_descriptor_validator_model\n");
}

static void test_fan_modes_and_thermal_safety(void)
{
    fan_io_t io;
    uint16_t i;

    /* 1. Mode 0 (STD) and out-of-range sentinel delegate to stock fn_3E161A */
    memset(&io, 0, sizeof(io));
    io.mode = FAN_MODE_STD;
    fan_eval_step(&io);
    assert(io.use_stock == 1U);

    io.mode = 5U; /* sentinel from stock 0x7FFF */
    fan_eval_step(&io);
    assert(io.use_stock == 1U);

    /* 2. sys_state == 0x14 is a no-op */
    memset(&io, 0, sizeof(io));
    io.mode = FAN_MODE_MAX;
    io.sys_state = 0x14U;
    fan_eval_step(&io);
    assert(io.skipped == 1U && io.pwm_enable == 0U);

    /* 3. BYP mode: Bypass + 80% load + 0A charge + cool 35 C stays silent */
    memset(&io, 0, sizeof(io));
    io.mode        = FAN_MODE_BYP;
    io.is_bypass   = 1U;
    io.load_pct    = 80U;
    io.chg_cur_01a = 0U;
    io.chg_max_01a = 600U;
    io.pv_max_w    = 5500U;
    io.t_dcac_01c  = 350;
    io.t_dcdc_01c  = 340;
    io.t_xfmr_01c  = 400;
    io.tach_ok     = 1U;
    for (i = 0U; i < 20U; i++) {
        fan_eval_step(&io);
    }
    assert(io.fan_on == 0U && io.pwm_enable == 0U);

    /* BYP mode: AC charging 25A in Bypass DOES turn fan ON after 10 ticks */
    io.chg_cur_01a = 250U;
    for (i = 0U; i < FAN_ON_TICKS; i++) {
        fan_eval_step(&io);
    }
    assert(io.fan_on == 1U && io.pwm_enable == 1U);

    /* 4. TMP mode: ignores 90% load in Inverter mode while cool (38 C) */
    memset(&io, 0, sizeof(io));
    io.mode       = FAN_MODE_TMP;
    io.is_bypass  = 0U;
    io.load_pct   = 90U;
    io.t_dcac_01c = 380;
    io.t_dcdc_01c = 370;
    io.t_xfmr_01c = 500;
    io.tach_ok    = 1U;
    for (i = 0U; i < 20U; i++) {
        fan_eval_step(&io);
    }
    assert(io.fan_on == 0U);

    /* TMP mode: transformer 70.0 C (700 - 250 = 450) triggers thermal safety ON */
    io.t_xfmr_01c = 700;
    for (i = 0U; i < FAN_ON_TICKS; i++) {
        fan_eval_step(&io);
    }
    assert(io.fan_on == 1U && io.pwm_enable == 1U);

    /* Hot heatsink 68.0 C ramps LPF to 100% (CMPA = 2250) */
    io.t_dcac_01c = 680;
    for (i = 0U; i < 250U; i++) {
        fan_eval_step(&io);
    }
    assert(io.cmpa >= 2200U);

    /* Cool down <= 40.0 C stops fan after 50 ticks */
    io.t_dcac_01c = 390;
    io.t_dcdc_01c = 380;
    io.t_xfmr_01c = 500;
    for (i = 0U; i < FAN_OFF_TICKS; i++) {
        fan_eval_step(&io);
    }
    assert(io.fan_on == 0U && io.pwm_enable == 0U);

    /* 5. ECO mode: ignores 20% inverter load while cool, turns ON at 30% */
    memset(&io, 0, sizeof(io));
    io.mode       = FAN_MODE_ECO;
    io.is_bypass  = 0U;
    io.load_pct   = 20U;
    io.t_dcac_01c = 350;
    io.t_dcdc_01c = 350;
    io.t_xfmr_01c = 400;
    io.tach_ok    = 1U;
    for (i = 0U; i < 20U; i++) {
        fan_eval_step(&io);
    }
    assert(io.fan_on == 0U);
    io.load_pct = 35U;
    for (i = 0U; i < FAN_ON_TICKS; i++) {
        fan_eval_step(&io);
    }
    assert(io.fan_on == 1U);

    /* 6. MAX mode + Tach Fault 21 trigger & recovery */
    memset(&io, 0, sizeof(io));
    io.mode    = FAN_MODE_MAX;
    io.tach_ok = 0U;
    for (i = 0U; i < FAN_TACH_FAIL_TICKS - 1U; i++) {
        fan_eval_step(&io);
        assert(io.fan_fault == 0U && io.post_fault_event == 0U);
    }
    fan_eval_step(&io);
    assert(io.fan_fault == 1U && io.post_fault_event == 1U);

    /* Next tick with fault active forces CMPA = 900 (~40%) */
    fan_eval_step(&io);
    assert(io.cmpa == FAN_FAULT_CMPA && io.pwm_enable == 1U);

    /* 26 good tach ticks clear Fault 21 */
    io.tach_ok = 1U;
    for (i = 0U; i < FAN_TACH_REC_TICKS + 1U; i++) {
        fan_eval_step(&io);
    }
    assert(io.fan_fault == 0U);

    /* 6b. Open-NTC fail-safe (A-M2): <= -30.0 C falls back to stock STD in BYP/TMP/ECO,
     * while MAX remains at 100% full speed. */
    memset(&io, 0, sizeof(io));
    io.mode       = FAN_MODE_TMP;
    io.t_dcac_01c = -350; /* stock fn_3E15D4 open-NTC saturation */
    io.t_dcdc_01c = 350;
    io.t_xfmr_01c = 400;
    fan_eval_step(&io);
    assert(io.use_stock == 1U);

    io.mode       = FAN_MODE_ECO;
    io.t_dcac_01c = 350;
    io.t_dcdc_01c = -350;
    fan_eval_step(&io);
    assert(io.use_stock == 1U);

    io.mode       = FAN_MODE_BYP;
    io.t_dcdc_01c = 350;
    io.t_xfmr_01c = -300;
    fan_eval_step(&io);
    assert(io.use_stock == 1U);

    io.mode       = FAN_MODE_MAX;
    io.tach_ok    = 1U;
    fan_eval_step(&io);
    assert(io.use_stock == 0U && io.pwm_enable == 1U && io.fan_on == 1U);

    /* 7. Menu 43 wraparound */
    assert(fan_menu_step(FAN_MODE_MAX, 1) == FAN_MODE_STD);
    assert(fan_menu_step(FAN_MODE_STD, -1) == FAN_MODE_MAX);
    assert(fan_menu_step(FAN_MODE_BYP, 1) == FAN_MODE_TMP);

    printf("  [PASS] test_fan_modes_and_thermal_safety\n");
}

int main(void)
{
    printf("Running V6.17 RS485-2 BMS, Relay & Fan host unit tests...\n");
    test_golden_request_vectors();
    test_protocol_selector();
    test_parse_0x61_0x62_0x63_and_jkbms_proxy();
    test_parse_0x42_and_0x44_16s_pack();
    test_corrupt_frame_rejections();
    test_cvl_ccl_clamping_and_charge_disable();
    test_soc_hysteresis_and_fault_flags();
    test_end_to_end_task_and_failsafe_timeout();
    test_lcd_menu_32_33_save_and_clamp();
    test_jk_modbus_requests_and_parsing();
    test_jk_modbus_end_to_end_and_live_switch();
    test_relay_std_mode_and_boot_failsafe();
    test_relay_hysteresis_and_delays();
    test_relay_grd_and_man_modes();
    test_relay_lcd_menus_39_to_42();
    test_relay_tmp_mode_and_failsafe_bounds();
    test_v617_descriptor_validator_model();
    test_fan_modes_and_thermal_safety();
    printf("All 18 V6.17 BMS, Relay & Fan test suites PASSED!\n");
    return 0;
}
