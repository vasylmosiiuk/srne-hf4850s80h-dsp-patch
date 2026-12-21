#ifndef SRNE_FAN_CORE_H
#define SRNE_FAN_CORE_H

#include <stdint.h>

/*
 * Portable integer-only cooling fan algorithm core for SRNE HF4850S80-H V6.17
 * (LCD Menu 43, Modbus register 0xE215).
 *
 * Strictly zero-FPU (safe on TMS320F28069 C28x COFF ABI).
 * Shared verbatim between C28x firmware patch and host unit tests.
 */

#define FAN_MENU_MODE           43U      /* LCD Menu 43 (bit 11 of 0x3E5AAC) */
#define FAN_REG_ADDR_MODE       0xE215U  /* Unused V6.17 EEPROM register */

/* Fan operating algorithms (0..4; sentinel 5 from stock 0x7FFF maps to 0=STD) */
#define FAN_MODE_STD            0U       /* Stock V6.17 fn_3E161A() verbatim */
#define FAN_MODE_BYP            1U       /* Smart Bypass: ignore load% in Bypass */
#define FAN_MODE_TMP            2U       /* Pure Thermal Quiet (heatsinks + xfmr) */
#define FAN_MODE_ECO            3U       /* Quiet Hybrid + full thermal floor */
#define FAN_MODE_MAX            4U       /* Forced 100% max cooling */
#define FAN_MODE_COUNT          5U

/* Stock EPWM7 period (20 kHz up-down PWM) & Fault 21 forced duty */
#define FAN_EPWM_TBPRD          2250U
#define FAN_FAULT_CMPA          900U     /* 40% duty when tach Fault 21 active */

/* Thermal thresholds in 0.1 C */
#define FAN_TEMP_OPEN_FAULT_01C (-300)   /* <= -30.0 C -> open NTC (-35.0 C stock sat), fall back to STD */
#define FAN_TEMP_ON_01C         450      /* 45.0 C semiconductor / 70.0 C xfmr */
#define FAN_TEMP_OFF_BYP_01C    420      /* 42.0 C (stock hysteresis) */
#define FAN_TEMP_OFF_QUIET_01C  400      /* 40.0 C (TMP/ECO quiet hysteresis) */
#define FAN_TEMP_FULL_01C       680      /* 68.0 C -> 100% (below 70/75 C derate) */
#define FAN_XFMR_OFFSET_01C     250      /* Map 70..93 C xfmr -> 45..68 C semi */

/* Stock debounce & tach fault counts (verbatim from fn_3E161A) */
#define FAN_ON_TICKS            10U
#define FAN_OFF_TICKS           50U
#define FAN_TACH_FAIL_TICKS     10U
#define FAN_TACH_REC_TICKS      25U

typedef struct {
    /* Inputs from V6.17 RAM */
    uint16_t mode;              /* 0xE215 (raw, may be >= FAN_MODE_COUNT) */
    uint16_t sys_state;         /* 0xE6B4 (0x14 -> no-op) */
    uint16_t is_bypass;         /* (0xE6B5 == 0) */
    uint16_t pv_active;         /* (0xE6B6 & (1 << 10)) != 0 */
    uint16_t pv_power_w;        /* da8a[0x49] */
    uint16_t pv_max_w;          /* 0xE6CE */
    uint16_t load_pct;          /* 0xE547 (0..100+) */
    uint16_t chg_cur_01a;       /* 0xE598 (AC+PV battery charge current, 0.1 A) */
    uint16_t chg_max_01a;       /* 0xE6D0 */
    int16_t  t_dcac_01c;        /* 0xE127 (0.1 C) */
    int16_t  t_dcdc_01c;        /* 0xE128 (0.1 C) */
    int16_t  t_xfmr_01c;        /* 0xE129 (0.1 C) */
    uint16_t tach_ok;           /* (0xE07B & 0x0010) != 0 */

    /* In/out stock RAM state (shared with fn_3E161A for seamless switching) */
    int32_t  lpf_q16;           /* 0xE55E:0xE55F (Q16.16 fan duty %) */
    uint16_t on_cnt;            /* 0xE560 */
    uint16_t off_cnt;           /* 0xE54F */
    uint16_t fan_on;            /* 0xE561 */
    uint16_t fan_fault;         /* (0xE6A9 & 0x0010) != 0 */
    uint16_t tach_fail_cnt;     /* 0xE550 */
    uint16_t tach_rec_cnt;      /* 0xE54E */

    /* Outputs for C28x EPWM7 + RTOS glue */
    uint16_t use_stock;         /* 1 -> caller invokes stock fn_3E161A() */
    uint16_t skipped;           /* 1 -> sys_state == 0x14 (no HW write) */
    uint16_t pwm_enable;        /* 1 -> EPWM7 active, 0 -> TZ force low */
    uint16_t cmpa;              /* 1..2250 (written to EPWM7 CMPA) */
    uint16_t post_fault_event;  /* 1 -> call V617_FN_POST_EVENT(1, 1) */
} fan_io_t;

uint16_t fan_mode_clamp(uint16_t mode);
void     fan_eval_step(fan_io_t *io);
uint16_t fan_menu_step(uint16_t cur_val, int16_t delta);

#endif /* SRNE_FAN_CORE_H */
