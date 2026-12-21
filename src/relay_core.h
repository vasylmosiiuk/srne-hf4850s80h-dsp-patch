#ifndef SRNE_RELAY_CORE_H
#define SRNE_RELAY_CORE_H

#include <stdint.h>

/*
 * Portable pure-C core for SRNE HF4850S80-H V6.17 custom dry-contact relay
 * control (LCD Menus 39..42, Modbus registers 0xE216..0xE21A).
 *
 * Strictly integer-only (zero FPU instructions on TMS320F28069).
 * Shared verbatim between C28x firmware patch and host unit tests.
 */

#define RELAY_INIT_MAGIC        0x524CU  /* 'RL' */
#define RELAY_INIT_MAGIC2       0x5931U  /* 'Y1' */

/* Custom LCD menu IDs (enabled via bits 7..10 of 0x3E5AAC) */
#define RELAY_MENU_MODE         39U      /* 0xE217: STD/CUR/PWR/SOC/PV/GRD/MAN/TMP */
#define RELAY_MENU_TH_ON        40U      /* 0xE219: ON threshold or GRD/MAN sub-mode */
#define RELAY_MENU_TH_OFF       41U      /* 0xE21A: OFF threshold (hysteresis) */
#define RELAY_MENU_DELAY        42U      /* 0xE216: Delay OFF seconds (hi=T_on, lo=T_off) */

/* Modbus register addresses (contiguous unused V6.17 EEPROM block) */
#define RELAY_REG_ADDR_DELAY    0xE216U  /* (t_on_s << 8) | t_off_s, each 0..60 */
#define RELAY_REG_ADDR_MODE     0xE217U  /* 0..7 (8 = sentinel -> STD; stock EEPROM = 0) */
#define RELAY_REG_ADDR_CTRL     0xE218U  /* bit0=REM cmd, bit8=live ON, bit9=pending (RAM-only) */
#define RELAY_REG_ADDR_TH_ON    0xE219U  /* ON threshold or GRD/MAN sub-mode */
#define RELAY_REG_ADDR_TH_OFF   0xE21AU  /* OFF threshold */

/* Relay operating modes (stored in 0xE217, Menu 39) */
#define RELAY_MODE_STD          0U       /* Stock V6.17 Vbat (Menus 04/05) */
#define RELAY_MODE_CUR          1U       /* AC load current (0.1 A, 0x0219) */
#define RELAY_MODE_PWR          2U       /* AC load active power (1 W, 0x021B) */
#define RELAY_MODE_SOC          3U       /* Battery SOC (1 %, 0x0100) */
#define RELAY_MODE_PV           4U       /* PV power (1 W, 0x0109) */
#define RELAY_MODE_GRD          5U       /* Grid presence / loss (0x0213) */
#define RELAY_MODE_MAN          6U       /* Manual / Remote (OFF / ON / REM) */
#define RELAY_MODE_TMP          7U       /* Max heatsink temp (0.1 C, max(0xE127, 0xE128)) */
#define RELAY_MODE_COUNT        8U

/* GRD sub-modes (stored in 0xE219, Menu 40) */
#define RELAY_GRD_LOSS          0U       /* Relay ON when AC grid lost (< 100.0 V) */
#define RELAY_GRD_OK            1U       /* Relay ON when AC grid present (>= 100.0 V) */

/* MAN sub-modes (stored in 0xE219, Menu 40) */
#define RELAY_MAN_OFF           0U       /* Forced OFF (persistent) */
#define RELAY_MAN_ON            1U       /* Forced ON (persistent) */
#define RELAY_MAN_REM           2U       /* Controlled via 0xE218 bit 0 (boots OFF) */

/* 0xE218 bit definitions */
#define RELAY_CTRL_REM_CMD      0x0001U  /* Remote command bit written by Modbus */
#define RELAY_CTRL_LIVE_ON      0x0100U  /* Live physical dry-contact state (0xE07F b6) */
#define RELAY_CTRL_PENDING      0x0200U  /* Debounce countdown active */

/* Delay limits & defaults */
#define RELAY_DELAY_MAX_S       60U
#define RELAY_DEFAULT_T_ON_S    3U
#define RELAY_DEFAULT_T_OFF_S   15U
#define RELAY_DEFAULT_DELAY_REG ((uint16_t)((RELAY_DEFAULT_T_ON_S << 8) | RELAY_DEFAULT_T_OFF_S))

/* Grid presence voltage threshold in 0.1 V units (100.0 V) */
#define RELAY_GRID_PRESENT_01V  1000U

/* LCD display formatting descriptor returned to C28x draw hook */
#define RELAY_DISP_STR          0U       /* Draw 3-char ASCII string (str_idx) */
#define RELAY_DISP_NUM          1U       /* Draw 0..999 number with dec_places + unit */

#define RELAY_UNIT_NONE         0U
#define RELAY_UNIT_V            1U
#define RELAY_UNIT_A            2U
#define RELAY_UNIT_KW           3U

/* Fixed string IDs for RELAY_DISP_STR */
#define RELAY_STR_STD           0U
#define RELAY_STR_CUR           1U
#define RELAY_STR_PWR           2U
#define RELAY_STR_SOC           3U
#define RELAY_STR_PV            4U
#define RELAY_STR_GRD           5U
#define RELAY_STR_MAN           6U
#define RELAY_STR_TMP           7U
#define RELAY_STR_OFF           8U
#define RELAY_STR_ON            9U
#define RELAY_STR_REM           10U
#define RELAY_STR_LOS           11U
#define RELAY_STR_OK            12U
#define RELAY_STR_DASH          13U
#define RELAY_STR_COUNT         14U

typedef struct {
    uint16_t init_magic;
    uint16_t init_magic2;
    volatile uint16_t ms_accum;      /* 0..999 ms counter (written by 1 ms ISR) */
    volatile uint16_t sec_ticks;     /* Free-running 1 Hz counter (written by 1 ms ISR) */
    uint16_t last_sec;               /* Last sec_ticks observed in eval task */
    uint16_t debounce_sec;           /* Elapsed seconds with desired != relay_on */
    uint16_t last_mode;              /* Last evaluated mode (resets debounce on switch) */
    uint16_t relay_on;               /* Current output state (0/1) */
    uint16_t pending;                /* 1 while debounce timer is counting */
    uint16_t boot_ctrl_cleared;      /* 1 once 0xE218 has been initialized fail-safe */
} relay_state_t;

typedef struct {
    /* Inputs from inverter RAM */
    uint16_t mode;                   /* 0xE217 */
    uint16_t th_on;                  /* 0xE219 */
    uint16_t th_off;                 /* 0xE21A */
    uint16_t delay_reg;              /* 0xE216: (t_on_s << 8) | t_off_s */
    uint16_t ctrl_reg;               /* 0xE218 (in/out) */

    uint16_t vbat_raw;               /* 0xE5CC (stock STD) */
    uint16_t stock_th_on;            /* *(da8a + 0xE1) Menu 04 */
    uint16_t stock_th_off;           /* *(da8a + 0xE8) Menu 05 */
    uint16_t stock_cnt;              /* 0xE597 (in/out, stock 0..60 integrator) */

    uint16_t soc_pct;                /* 0x0100 (0xDD00) */
    uint16_t pv_power_w;             /* 0x0109 (0xDD09) */
    uint16_t vgrid_01v;              /* 0x0213 (0xDD23) */
    uint16_t load_cur_01a;           /* 0x0219 (0xDD29) */
    uint16_t load_power_w;           /* 0x021B (0xDD2B) */
    int16_t  temp_max_01c;           /* max(0xE127 DC-AC, 0xE128 DC-DC) in 0.1 C */

    /* Output physical relay bit (0/1) */
    uint16_t relay_out;              /* 0xE07F bit 6 (in/out) */
} relay_io_t;

typedef struct {
    uint16_t kind;                   /* RELAY_DISP_STR or RELAY_DISP_NUM */
    uint16_t val;                    /* String ID or numeric 0..999 value */
    uint16_t dec_places;             /* 0, 1, or 2 (for RELAY_DISP_NUM) */
    uint16_t unit_icon;              /* RELAY_UNIT_* */
} relay_disp_t;

void     relay_state_init(relay_state_t *st);
void     relay_1ms_tick(relay_state_t *st);
void     relay_eval_step(relay_state_t *st, relay_io_t *io);

uint16_t relay_mode_clamp(uint16_t mode);
uint16_t relay_thresholds_valid(uint16_t mode, uint16_t th_on, uint16_t th_off);
void     relay_mode_defaults(uint16_t mode, uint16_t *th_on, uint16_t *th_off);
void     relay_delay_unpack(uint16_t delay_reg, uint16_t *t_on_s, uint16_t *t_off_s);
uint16_t relay_delay_pack(uint16_t t_on_s, uint16_t t_off_s);

/* LCD Menu 39..42 portable logic */
uint16_t relay_menu_read(uint16_t menu_id, uint16_t mode, uint16_t th_on,
                         uint16_t th_off, uint16_t delay_reg);
uint16_t relay_menu_step(uint16_t menu_id, uint16_t mode, uint16_t cur_val,
                         int16_t delta);
uint16_t relay_menu_save(uint16_t menu_id, uint16_t val,
                         uint16_t *mode, uint16_t *th_on,
                         uint16_t *th_off, uint16_t *delay_reg,
                         uint16_t *out_regs, uint16_t *out_vals);
void     relay_menu_format_disp(uint16_t menu_id, uint16_t mode, uint16_t val,
                                relay_disp_t *disp);

#endif /* SRNE_RELAY_CORE_H */
