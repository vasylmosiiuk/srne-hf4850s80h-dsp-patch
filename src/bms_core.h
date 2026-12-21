#ifndef SRNE_V617_BMS_CORE_H
#define SRNE_V617_BMS_CORE_H

#include <stdint.h>

/*
 * Portable Pylontech RS485 BMS protocol & inverter-integration core for
 * SRNE HF4850S80-H DSP firmware V6.17 (TMS320F28069, 16-bit char/word).
 *
 * All byte buffers use uint16_t elements (low 8 bits valid) so the exact same
 * C99 source compiles cleanly for both C28x (CHAR_BIT == 16) and 64-bit host
 * test harnesses (CHAR_BIT == 8).
 */

#define BMS_INIT_MAGIC          0xB517U
#define BMS_INIT_MAGIC2         0x4AE8U
#define BMS_TX_BUF_SIZE         32U
#define BMS_RX_BUF_SIZE         160U

/* Timing constants for 5 ms task_comms ticks */
#define BMS_POLL_INTERVAL_TICKS 100U   /* 500 ms between polls */
#define BMS_TX_TIMEOUT_TICKS    40U    /* 200 ms TX/turnaround watchdog */
#define BMS_RX_TIMEOUT_TICKS    80U    /* 400 ms per-frame RX wait */
#define BMS_OFFLINE_TICKS       2000U  /* 10.0 s without valid frame or 0x63 -> failsafe */

/* Charge current quantization step (0.5 A, V6.66 parity; never exceeds BMS CCL) */
#define BMS_CCL_STEP_0P1A       5U     /* 0.5 A step */

/* Fixed low-SOC thresholds & debounce (matching V6.66 fn_3DD907) */
#define BMS_SOC_WARN_SET        10U    /* <= 10% -> fault 30 (bit 13 of 0xE6A9) */
#define BMS_SOC_WARN_CLR        11U    /* >= 11% -> clear faults 30 & 31 */
#define BMS_SOC_CRIT_SET        5U     /* <= 5%  -> fault 31 (bit 14 of 0xE6A9) */
#define BMS_SOC_STOP_SET        0U     /* == 0%  -> fault 32 (bit 15 of 0xE6A9) */
#define BMS_SOC_STOP_CLR        3U     /* >= 3%  -> clear fault 32 */
#define BMS_SOC_DEBOUNCE_FRAMES 5U     /* 5 consecutive SOC frames (~7.5 s) */

/* V6.17 BMS low-SOC flags in uRam0000e6a9 */
#define BMS_E6A9_SOC_WARN       0x2000U
#define BMS_E6A9_SOC_CRIT       0x4000U
#define BMS_E6A9_SOC_STOP       0x8000U
#define BMS_E6A9_SOC_MASK       0xE000U

/* V6.17 BMS online LCD flag in uRam0000e6b8 */
#define BMS_E6B8_ONLINE         0x0080U

/* V6.17 LCD Menu 32 (RS485-2 mode) & Menu 33 (BMS protocol 0..8 = PAC..PYL, 9 = JKB) */
#define BMS_MENU_RS485_MODE     32U
#define BMS_MENU_BMS_PROTO      33U
#define BMS_MENU_PROTO_COUNT    10U
#define BMS_MENU_PROTO_PYL      8U
#define BMS_MENU_PROTO_JKB      9U

/* RX framing modes shared between task_comms and 1 ms Timer 1 ISR */
#define BMS_RX_MODE_ASCII       0U     /* Pylontech '~' ... '\r' */
#define BMS_RX_MODE_MODBUS      1U     /* Binary Modbus RTU (length + silence) */
#define BMS_MODBUS_IDLE_MS      6U     /* >= 6 ms silence (> t3.5 = 3.65 ms @ 9600) */

/* JK BMS RS485 Modbus V1.0 / V1.1 (013 @ 9600 bps, Slave ID 0x01, FC 0x03) */
#define BMS_JK_SLAVE_ADDR       0x01U
#define BMS_JK_FC_READ          0x03U
#define BMS_JK_POLL_TELEM       0U     /* 0x1290, qty=25 (50 B -> 55 B frame) */
#define BMS_JK_POLL_CFG         1U     /* 0x1004, qty=28 (56 B -> 61 B frame) */
#define BMS_JK_POLL_SWITCH      2U     /* 0x106C, qty=6  (12 B -> 17 B frame) */

/* Real JK protection alarms (0x12A0): excludes BIT18 GPSDisconneted & BIT19 ModifyPWD */
#define BMS_JK_ALARM_REAL_MASK      0x0033FFFFUL
/* Charge-blocking JK alarms: CellOVP(4), BatOVP(5), ChOCP(6), ChSCP(7), ChOTP(8), ChUTP(9), ChMOS(16) */
#define BMS_JK_ALARM_CHG_BLOCK_MASK 0x000103F0UL

/* Pylontech 0x63 management bits */
#define BMS_MGMT_CHG_ENABLE     0x0080U
#define BMS_MGMT_DSG_ENABLE     0x0040U
#define BMS_MGMT_FORCE_CHG1     0x0020U
#define BMS_MGMT_FORCE_CHG2     0x0010U

/* SCIB half-duplex transaction state (shared with 1 ms Timer 1 ISR) */
typedef enum {
    BMS_UART_IDLE = 0,
    BMS_UART_TX_ACTIVE = 1,
    BMS_UART_TX_GUARD = 2,
    BMS_UART_RX_WAIT = 3
} bms_uart_state_t;

/* Parsed BMS telemetry snapshot */
typedef struct {
    uint16_t pack_v_0p1v;     /* Pack voltage in 0.1 V */
    int16_t  pack_i_0p1a;     /* Pack current in 0.1 A (signed) */
    uint16_t soc;             /* State of charge 0..100 % */
    uint16_t cvl_mv;          /* Charge voltage limit in mV (e.g. 56000) */
    uint16_t dvl_mv;          /* Discharge voltage limit in mV */
    uint16_t ccl_0p1a;        /* Charge current limit in 0.1 A */
    uint16_t dcl_0p1a;        /* Discharge current limit in 0.1 A */
    uint16_t mgmt_flags;      /* 0x63 byte 8 (bit7=CHG_EN, bit6=DSG_EN, ...) */
    uint16_t alarm_word;      /* Mapped into V6.17 uRam0000e6ab */
    uint16_t has_soc;
    uint16_t soc_updated;
    uint16_t has_limits;
    uint16_t has_alarms;
} bms_data_t;

/* Snapshot of V6.17 inverter registers manipulated by BMS */
typedef struct {
    uint16_t da88;            /* *puRam0000da88 (bits 8:7 == 0x80 -> RS485 BMS) */
    uint16_t proto_id;        /* *(da8a + 0x139), Modbus 0xE21B */
    uint16_t unit_12v;        /* iRam0000e5cd (4 for 48V, 2 for 24V, 1 for 12V) */
    uint16_t rated_max_ccl;   /* uRam0000e6d2 (e.g. 800 = 80.0 A) */

    uint16_t ov_disc_12v;     /* *(da8a + 0xCB), 0xE005 (e.g. 150 = 60.0 V) */
    uint16_t uv_warn_12v;     /* *(da8a + 0xD2), 0xE00C (e.g. 124 = 49.6 V) */
    uint16_t eq_v_12v;        /* *(da8a + 0xCD), 0xE007 */
    uint16_t boost_v_12v;     /* *(da8a + 0xCE), 0xE008 */
    uint16_t float_v_12v;     /* *(da8a + 0xCF), 0xE009 */
    uint16_t max_chg_a;       /* *(da8a + 0x128), 0xE20A */

    uint16_t reg_soc;         /* *(da8a + 0x40), Modbus 0x0100 */
    uint16_t ram_soc;         /* iRam0000e5f6 */
    uint16_t e6a9_soc_bits;   /* ONLY bits 15:13 of 0xE6A9 (atomic bit update!) */
    uint16_t e6ab;            /* uRam0000e6ab (BMS alarm word) */
    uint16_t e6b8_online;     /* ONLY bit 7 of 0xE6B8 (atomic bit update!) */

    uint16_t notify_reload;   /* Output: 1 if caller must invoke fn_3E38D4(4, 1) */
    uint16_t abort_tx;        /* Output: 1 if TX watchdog fired -> force DE=RX */
} bms_inverter_io_t;

/* Cached JK BMS RS485 Modbus V1.0 / V1.1 settings & live switch/MOS state */
typedef struct {
    uint16_t cell_uv_mv;      /* 0x1004 VolCellUV (mV) */
    uint16_t cell_ov_mv;      /* 0x100C VolCellOV (mV) */
    uint16_t cell_soc100_mv;  /* 0x1018 VolSOC100% (mV, V1.0 fallback) */
    uint16_t cell_rcv_mv;     /* 0x1020 VolCellRCV (mV, V1.1 primary) */
    uint16_t ccl_0p1a;        /* 0x102C CurBatCOC / 100 (0.1 A) */
    uint16_t dcl_0p1a;        /* 0x1038 CurBatDcOC / 100 (0.1 A) */
    uint16_t cell_count;      /* 0x106C CellCount (4..24) */
    uint16_t chg_en;          /* 0x1070 BatChargeEN (0/1) */
    uint16_t dsg_en;          /* 0x1074 BatDisChargeEN (0/1) */
    uint16_t chg_mos;         /* 0x12C0 high byte Charge MOS (0/1) */
    uint16_t dsg_mos;         /* 0x12C0 low byte Discharge MOS (0/1) */
    uint16_t chg_alarm_blk;   /* 1 if any charge-blocking JK alarm bit set */
    uint16_t has_cfg;         /* 1 after valid 0x1004..0x103B poll */
    uint16_t has_switch;      /* 1 after valid 0x106C..0x1077 poll */
    uint16_t has_telem;       /* 1 after valid 0x1290..0x12C1 poll */
} bms_jk_cache_t;

/* Complete static patch state (lives in 0x00E800..0x00E9FF on C28x) */
typedef struct {
    uint16_t init_magic;
    uint16_t init_magic2;

    /* UART half-duplex buffers & ISR state */
    volatile uint16_t uart_state;
    volatile uint16_t tx_len;
    volatile uint16_t tx_idx;
    volatile uint16_t rx_len;
    volatile uint16_t rx_ready;
    volatile uint16_t rx_started;
    volatile uint16_t rx_overflow;
    volatile uint16_t rx_mode;
    volatile uint16_t rx_expected_len;
    volatile uint16_t rx_idle_ms;
    uint16_t tx_buf[BMS_TX_BUF_SIZE];
    uint16_t rx_buf[BMS_RX_BUF_SIZE];

    /* Poll & failsafe state (5 ms task_comms domain) */
    uint16_t active_mode;
    uint16_t online;
    uint16_t last_proto_id;
    uint16_t poll_step;
    uint16_t poll_timer;
    uint16_t tx_wait_timer;
    uint16_t rx_wait_timer;
    uint16_t offline_timer;
    uint16_t limits_age;
    uint16_t soc_age;
    uint16_t last_cmd_adr;
    uint16_t last_cmd_cid2;

    /* Consecutive-frame debounce counters for low-SOC faults (V6.66 parity) */
    uint16_t soc_warn_cnt;
    uint16_t soc_crit_cnt;
    uint16_t soc_stop_cnt;

    /* RAM-only snapshot of user's pre-BMS battery settings */
    uint16_t snapshot_valid;
    uint16_t saved_eq_v_12v;
    uint16_t saved_boost_v_12v;
    uint16_t saved_float_v_12v;
    uint16_t saved_max_chg_a;

    /* Diagnostics counters */
    uint16_t rx_ok_count;
    uint16_t rx_err_count;
    uint16_t timeout_count;
    uint16_t tx_timeout_count;

    bms_jk_cache_t jk;
    bms_data_t data;
} bms_state_t;

/* Initialize state explicitly (do not rely on _c_int00 clearing patch RAM) */
void bms_state_init(bms_state_t *st);

/* Pylontech checksum helpers (exact V6.66 parity) */
uint16_t bms_pylon_lchksum(uint16_t lenid);
uint16_t bms_pylon_chksum(const uint16_t *ascii_buf, uint16_t len);

/* Build Pylontech ASCII request frame into out_buf; returns frame length (18 or 20) */
uint16_t bms_build_request(uint16_t adr, uint16_t cid2, uint16_t with_info_01,
                           uint16_t *out_buf);

/* Parse and validate a complete Pylontech ASCII response frame (~...<CR>).
 * Verifies ADR == expected_adr, CID1 == 0x46, RTN == 0x00, LCHKSUM, CHKSUM,
 * and command-specific INFO length. Returns 1 on valid frame, 0 on error. */
uint16_t bms_parse_frame(const uint16_t *frame, uint16_t len,
                         uint16_t expected_adr, uint16_t expected_cid2,
                         bms_data_t *out_data);

/* Select next poll command (adr, cid2, with_info_01) for proto_id and step */
void bms_select_poll(uint16_t proto_id, uint16_t step,
                     uint16_t *out_adr, uint16_t *out_cid2,
                     uint16_t *out_with_info_01);

/* Standard Modbus RTU CRC-16 (poly 0xA001, init 0xFFFF; wire order Lo then Hi) */
uint16_t bms_modbus_crc16(const uint16_t *buf, uint16_t len);

/* Select next JK BMS Modbus RTU poll (step 0..2) */
void bms_select_jk_poll(uint16_t step, uint16_t *out_slave,
                        uint16_t *out_start_reg, uint16_t *out_qty,
                        uint16_t *out_poll_kind);

/* Build 8-byte Modbus RTU FC 0x03 request into out_buf; returns 8 */
uint16_t bms_build_jk_request(uint16_t slave, uint16_t start_reg, uint16_t qty,
                              uint16_t *out_buf);

/* Parse and validate a binary JK BMS Modbus RTU FC 0x03 response frame.
 * Updates *jk cache and *out_data (SOC/V/I/alarms/CVL/DVL/CCL/DCL/mgmt).
 * Returns 1 on valid frame, 0 on error. */
uint16_t bms_parse_jk_frame(const uint16_t *frame, uint16_t len,
                            uint16_t expected_slave, uint16_t poll_kind,
                            uint16_t unit_12v, bms_jk_cache_t *jk,
                            bms_data_t *out_data);

/* Apply parsed BMS telemetry to inverter registers.
 * new_soc_frame == 1 only when called on a fresh 0x61/0x42 SOC sample so
 * consecutive-frame debounce counters advance once per SOC poll. */
void bms_apply_to_inverter(bms_state_t *st, bms_inverter_io_t *io,
                           uint16_t new_soc_frame);

/* Restore user RAM snapshot and clear BMS flags (on timeout or BMS disable) */
void bms_restore_fallback(bms_state_t *st, bms_inverter_io_t *io);

/* Evaluate LCD Menu 32 / 33 save request.
 * Returns: 0 = pass through to stock fn_3DC348, 1 = handled & accepted (write
 * *out_eeprom_reg = *out_eeprom_val), 2 = handled & rejected (return 0 to UI). */
uint16_t bms_menu_save_eval(uint16_t menu_id, uint16_t val,
                            uint16_t *da88_flags, uint16_t *proto_reg,
                            uint16_t *out_eeprom_reg, uint16_t *out_eeprom_val);

/* Clamp LCD Menu 33 protocol index into valid range 0..9 (0..8 V6.17, 9 JKB) */
uint16_t bms_menu_proto_clamp(uint16_t val);

/* 5 ms task_comms state machine step.
 * Returns 1 if a new TX frame was prepared in st->tx_buf[0..tx_len-1] and
 * caller should assert DE=TX and set uart_state=BMS_UART_TX_ACTIVE. */
uint16_t bms_task_step(bms_state_t *st, bms_inverter_io_t *io);

#endif /* SRNE_V617_BMS_CORE_H */
