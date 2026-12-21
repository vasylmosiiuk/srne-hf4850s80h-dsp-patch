#include "bms_core.h"
#include "relay_core.h"
#include "fan_core.h"

/*
 * TMS320F28069 hardware & V6.17 hook glue for RS485-2 (SCIB) Pylontech/JK BMS,
 * custom dry-contact relay (Menus 39..42), and cooling fan modes (Menu 43).
 * Compiled with TI C2000 CGT (cl2000 -v28 -ml -mt --abi=coffabi, integer-only).
 */

/* --- TMS320F28069 Memory-Mapped Peripheral Registers --- */
#define REG16(addr)             (*(volatile uint16_t *)(uint32_t)(addr))
#define REG16S(addr)            (*(volatile int16_t *)(uint32_t)(addr))
#define REG32(addr)             (*(volatile uint32_t *)(uint32_t)(addr))
#define REG32S(addr)            (*(volatile int32_t *)(uint32_t)(addr))

#define SYS_LOSPCP              REG16(0x00701BU)

/* EPWM7 cooling fan peripheral registers (base 0x6980, DP=0x1A6) */
#define EPWM7_CMPA              REG16(0x006989U)
#define EPWM7_TZCTL             REG16(0x006994U)
#define EPWM7_TZCLR             REG16(0x006997U)
#define EPWM7_TZFRC             REG16(0x006998U)

/* SCIB peripheral registers (base 0x7750) */
#define SCIB_CCR                REG16(0x007750U)
#define SCIB_CTL1               REG16(0x007751U)
#define SCIB_HBAUD              REG16(0x007752U)
#define SCIB_LBAUD              REG16(0x007753U)
#define SCIB_CTL2               REG16(0x007754U)
#define SCIB_RXST               REG16(0x007755U)
#define SCIB_RXBUF              REG16(0x007757U)
#define SCIB_TXBUF              REG16(0x007759U)
#define SCIB_FFTX               REG16(0x00775AU)
#define SCIB_FFRX               REG16(0x00775BU)
#define SCIB_FFCT               REG16(0x00775CU)

/* GPIO27 = RS485-2 DE/RE (GPASET_H = 0x6FC3, GPACLEAR_H = 0x6FC5, bit 11 = 0x0800) */
#define GPIO_GPASET_H           REG16(0x006FC3U)
#define GPIO_GPACLEAR_H         REG16(0x006FC5U)
#define RS485_2_DE_BIT          0x0800U

/* --- Verified V6.17 RAM Symbols --- */
#define V617_PTR_DA88           (*(volatile uint32_t *)0x00DA88UL)
#define V617_PTR_DA8A           (*(volatile uint32_t *)0x00DA8AUL)

#define V617_FAN_TACH_REG       REG16(0x00E07BU)  /* bit 4 = fan tach OK */
#define V617_FAN_TACH_BIT       0x0010U
#define V617_RELAY_OUT_REG      REG16(0x00E07FU)  /* 74HC595 output shadow, bit 6 = dry-contact */
#define V617_RELAY_OUT_BIT      0x0040U
#define V617_TEMP_DCAC_01C      REG16S(0x00E127U) /* DC-AC / AC-DC heatsink temp (0.1 C) */
#define V617_TEMP_DCDC_01C      REG16S(0x00E128U) /* DC-DC heatsink temp (0.1 C) */
#define V617_TEMP_XFMR_01C      REG16S(0x00E129U) /* Transformer temp (0.1 C) */
#define V617_LOAD_PCT           REG16(0x00E547U)  /* AC load percentage (fn_3DB482) */
#define V617_FAN_TACH_REC_CNT   REG16(0x00E54EU)  /* Stock fan tach recovery counter */
#define V617_FAN_OFF_CNT        REG16(0x00E54FU)  /* Stock fan OFF debounce counter */
#define V617_FAN_TACH_FAIL_CNT  REG16(0x00E550U)  /* Stock fan tach fail counter */
#define V617_FAN_LPF_Q16        REG32S(0x00E55EU) /* Stock 32-bit Q16.16 fan duty LPF */
#define V617_FAN_ON_CNT         REG16(0x00E560U)  /* Stock fan ON debounce counter */
#define V617_FAN_ON_STATE       REG16(0x00E561U)  /* Stock fan ON flag (0/1) */
#define V617_RELAY_STOCK_CNT    REG16(0x00E597U)  /* Stock dry-contact 0..60 integrator */
#define V617_CHG_CUR_01A        REG16(0x00E598U)  /* AC+PV battery charge current (0.1 A) */
#define V617_VBAT_RAW           REG16(0x00E5CCU)  /* Stock Vbat compared vs Menu 04/05 */
#define V617_UNIT_12V           REG16(0x00E5CDU)  /* iRam0000e5cd (4 for 48V) */
#define V617_RAM_SOC            REG16(0x00E5F6U)  /* iRam0000e5f6 */
#define V617_FLAGS_E6A9         REG16(0x00E6A9U)  /* uRam0000e6a9 (b4=Fan Fault 21, b15:13=SOC) */
#define V617_FAN_FAULT_BIT      0x0010U
#define V617_BMS_ALARM_E6AB     REG16(0x00E6ABU)  /* uRam0000e6ab */
#define V617_SYS_STATE_E6B4     REG16(0x00E6B4U)  /* 0x14 -> fan no-op */
#define V617_INV_MODE_E6B5      REG16(0x00E6B5U)  /* 0=Bypass, !=0=Inverter */
#define V617_FLAGS_E6B6         REG16(0x00E6B6U)  /* bit 10 = PV active */
#define V617_FLAGS_E6B8         REG16(0x00E6B8U)  /* uRam0000e6b8 (bit 7 = BMS online) */
#define V617_PV_MAX_W           REG16(0x00E6CEU)  /* Max PV power rating (W) */
#define V617_CHG_MAX_01A        REG16(0x00E6D0U)  /* Max charge current rating (0.1 A) */
#define V617_RATED_MAX_CCL      REG16(0x00E6D2U)  /* uRam0000e6d2 (800 = 80.0A) */

/* Verified V6.17 LCD menu UI RAM & Flash string table */
#define V617_UI_BLINK_CNT       REG16(0x00E66CU)  /* DP=0x0399 + 0x2C (< 6 = blink ON) */
#define V617_UI_MODE            REG16(0x00E677U)  /* 1=main, 2=browse, 3=edit */
#define V617_UI_MENU_ID         REG16(0x00E6FBU)  /* current LCD menu index (0..43) */
#define V617_UI_MENU_VAL        REG16(0x00E6FCU)  /* current LCD edited value */
#define V617_PROTO_STR_TABLE    ((const uint16_t * const *)0x003E5A3CUL)

/* Offsets within *(uint16_t *)lRam0000da8a (Modbus parameter table, base 0xDCC0) */
#define DA8A_OFF_SOC            0x0040U  /* 0x0100 Battery SOC (0xDD00) */
#define DA8A_OFF_PV_POWER       0x0049U  /* 0x0109 PV power W (0xDD09) */
#define DA8A_OFF_VGRID          0x0063U  /* 0x0213 Grid voltage 0.1V (0xDD23) */
#define DA8A_OFF_LOAD_CUR       0x0069U  /* 0x0219 AC load current 0.1A (0xDD29) */
#define DA8A_OFF_LOAD_PWR       0x006BU  /* 0x021B AC load active power W (0xDD2B) */
#define DA8A_OFF_OV_DISC        0x00CBU  /* 0xE005 Overvoltage disconnect (per 12V) */
#define DA8A_OFF_EQ_V           0x00CDU  /* 0xE007 Equalize charge voltage */
#define DA8A_OFF_BOOST_V        0x00CEU  /* 0xE008 Boost charge voltage */
#define DA8A_OFF_FLOAT_V        0x00CFU  /* 0xE009 Float charge voltage */
#define DA8A_OFF_UV_WARN        0x00D2U  /* 0xE00C Undervoltage warning (per 12V) */
#define DA8A_OFF_STOCK_RLY_ON   0x00E1U  /* 0xE01B Menu 04 stock relay ON Vbat */
#define DA8A_OFF_STOCK_RLY_OFF  0x00E8U  /* 0xE022 Menu 05 stock relay OFF Vbat */
#define DA8A_OFF_MAX_CHG_A      0x0128U  /* 0xE20A Max total charge current (0.1A) */
#define DA8A_OFF_FAN_MODE       0x0133U  /* 0xE215 Cooling fan algorithm (Menu 43) */
#define DA8A_OFF_RELAY_DELAY    0x0134U  /* 0xE216 Relay T_on/T_off delays */
#define DA8A_OFF_RELAY_MODE     0x0135U  /* 0xE217 Relay mode (Menu 39) */
#define DA8A_OFF_RELAY_CTRL     0x0136U  /* 0xE218 Relay remote cmd + live status (RAM-only) */
#define DA8A_OFF_RELAY_TH_ON    0x0137U  /* 0xE219 Relay ON threshold / sub-mode (Menu 40) */
#define DA8A_OFF_RELAY_TH_OFF   0x0138U  /* 0xE21A Relay OFF threshold (Menu 41) */
#define DA8A_OFF_BMS_PROTO      0x0139U  /* 0xE21B BMS protocol selector (Menu 33) */

/* --- Verified V6.17 Function Entry Points (COFF ABI) --- */
typedef void (*v617_gpio_init_fn)(uint16_t port_id);
typedef void (*v617_timer_cb_fn)(void);
typedef void (*v617_comms_fn)(void *ch, void *buf);
typedef void (*v617_post_event_fn)(uint16_t task_id, uint16_t event_bit);
typedef uint16_t (*v617_menu_read_fn)(uint16_t menu_id);
typedef void (*v617_menu_step_fn)(int16_t delta);
typedef uint16_t (*v617_menu_save_fn)(uint16_t menu_id, uint16_t val);
typedef uint32_t (*v617_eeprom_write_fn)(uint16_t reg_addr, uint16_t val);
typedef void (*v617_lcd_puts_fn)(const uint16_t *str);
typedef void (*v617_lcd_put_num_fn)(uint16_t val, uint16_t dec);
typedef void (*v617_lcd_unit_fn)(uint16_t unit_id);

#define V617_FN_GPIO_INIT       ((v617_gpio_init_fn)0x003DA2B7UL)
#define V617_FN_TIMER1_ORIG     ((v617_timer_cb_fn)0x003DC093UL)
#define V617_FN_COMMS_ORIG      ((v617_comms_fn)0x003DAC6BUL)
#define V617_FN_POST_EVENT      ((v617_post_event_fn)0x003E38D4UL)
#define V617_FN_MENU_STEP_ORIG  ((v617_menu_step_fn)0x003DBC26UL)
#define V617_FN_MENU_READ_ORIG  ((v617_menu_read_fn)0x003DC116UL)
#define V617_FN_MENU_SAVE_ORIG  ((v617_menu_save_fn)0x003DC348UL)
#define V617_FN_MENU_DRAW_ORIG  ((v617_timer_cb_fn)0x003DD68EUL)
#define V617_FN_LCD_UNIT        ((v617_lcd_unit_fn)0x003DD4BEUL)
#define V617_FN_EEPROM_WRITE    ((v617_eeprom_write_fn)0x003DFA88UL)
#define V617_FN_LCD_PUT_NUM     ((v617_lcd_put_num_fn)0x003E0C80UL)
#define V617_FN_LCD_PUTS        ((v617_lcd_puts_fn)0x003E0CE4UL)
#define V617_FN_FAN_ORIG        ((v617_timer_cb_fn)0x003E161AUL)

/* Static patch state placed in free L6 SARAM (0x00E800..0x00E9FF) */
#pragma DATA_SECTION(g_bms, ".bms_bss")
bms_state_t g_bms;

#pragma DATA_SECTION(g_relay, ".bms_bss")
relay_state_t g_relay;

static inline void scib_set_tx(void)
{
    GPIO_GPASET_H = RS485_2_DE_BIT;
}

static inline void scib_set_rx(void)
{
    GPIO_GPACLEAR_H = RS485_2_DE_BIT;
}

static void scib_flush_rx(void)
{
    uint16_t guard = 0U;
    while (((SCIB_FFRX >> 8) & 0x1FU) != 0U && guard < 16U) {
        (void)SCIB_RXBUF;
        guard++;
    }
}

static inline uint16_t bms_is_inited(void)
{
    return (g_bms.init_magic == BMS_INIT_MAGIC &&
            g_bms.init_magic2 == BMS_INIT_MAGIC2) ? 1U : 0U;
}

/*
 * Atomically update ONLY the owned bitmask of an ISR-shared V6.17 status word
 * (0xE6A9 bits 15:13, 0xE6B8 bit 7). Preserves all other bits written by
 * ADCINT1 ISR (fn_3E0E6A -> fn_3E352D / ramfunc 0xA0BB / fn_3E1CF9) and emits
 * zero writes on steady-state ticks when owned bits are unchanged.
 */
static void c28x_update_bits(volatile uint16_t *reg, uint16_t mask, uint16_t desired)
{
    uint16_t want = (uint16_t)(desired & mask);
    if ((*reg & mask) != want) {
        unsigned int prev_intm = __disable_interrupts();
        *reg = (uint16_t)((*reg & (uint16_t)(~mask)) | want);
        __restore_interrupts(prev_intm);
    }
}

/*
 * Hook 1 (0x3E7000): Replaces fn_3DA2F0 pointer for channel 1 (0xDBC0 / SCIB)
 * in fn_3DA3AE (called at start of task_comms, after Timer 1 ISR is active).
 *
 * Matches V6.17 fn_3DA3E9 -> fn_3DA2F0 COFF ABI:
 *   baud    -> ACC (uint32_t, 1st arg)
 *   port_id -> AR4 (uint16_t, 2nd arg)
 */
void bms_scib_init(uint32_t baud, uint16_t port_id)
{
    volatile uint16_t d;
    uint16_t lospcp;
    uint32_t lspclk;
    uint32_t brr;

    /* Zero-initialize patch RAM explicitly on every cold/warm/WDT boot */
    bms_state_init(&g_bms);
    relay_state_init(&g_relay);

    /* Configure GPIO18 (SCITXDB), GPIO19 (SCIRXDB), GPIO27 (DE/RE output) */
    V617_FN_GPIO_INIT(port_id);
    scib_set_rx();

    for (d = 0U; d < 64U; d++) {
        /* brief settle matching V6.17 fn_3DA2F0 */
    }

    /* Compute 9600-baud divisor dynamically from LOSPCP (90 MHz SYSCLKOUT) */
    if (baud == 0UL) {
        baud = 9600UL;
    }
    lospcp = (uint16_t)(SYS_LOSPCP & 0x0007U);
    lspclk = (lospcp == 0U) ? 90000000UL : (90000000UL / (uint32_t)(lospcp * 2U));
    brr = (lspclk / (baud * 8UL));
    if (brr > 0UL) {
        brr -= 1UL;
    }

    /* Configure SCIB: 8N1, polled FIFO (ALL interrupts disabled -> zero PIE risk) */
    SCIB_CCR   = 0x0007U;                      /* 8-bit, 1 stop, no parity */
    SCIB_CTL1  = 0x0003U;                      /* TXENA | RXENA, hold SWRESET=0 */
    SCIB_CTL2  &= (uint16_t)(~0x0003U);        /* TXINTENA=0, RXBKINTENA=0 */
    SCIB_HBAUD = (uint16_t)((brr >> 8) & 0xFFU);
    SCIB_LBAUD = (uint16_t)(brr & 0xFFU);
    SCIB_CCR   &= (uint16_t)(~0x0010U);        /* Disable loopback */

    SCIB_FFTX  = 0xC040U;                      /* SCIRST=1, SCIFFENA=1, TXFFINTCLR=1, TXFFIENA=0 */
    SCIB_FFRX  = 0x004FU;                      /* RXFFINTCLR=1, RXFFIENA=0, RXFFIL=15 */
    SCIB_FFCT  = 0x0000U;
    SCIB_CTL1  = 0x0023U;                      /* Release SWRESET=1 | TXENA | RXENA */
    SCIB_FFTX  |= 0x2000U;                     /* TXFIFOXRESET=1 */
    SCIB_FFRX  |= 0x2000U;                     /* RXFIFORESET=1 */

    scib_flush_rx();
}

/*
 * 1 ms polled SCIB engine invoked from Hook 2 (Timer 1 ISR).
 * Strictly O(1), non-blocking, max 4 FIFO bytes per 1 ms tick.
 */
static void bms_scib_1ms_tick(void)
{
    uint16_t st;
    uint16_t fifo_cnt;

    if (!bms_is_inited()) {
        return;
    }

    st = g_bms.uart_state;

    /* Recover from SCI RX framing/overrun/break errors ONLY outside TX states */
    if ((st == (uint16_t)BMS_UART_IDLE || st == (uint16_t)BMS_UART_RX_WAIT) &&
        (SCIB_RXST & 0x0080U) != 0U) {
        SCIB_CTL1 = 0x0003U;
        SCIB_CTL1 = 0x0023U;
        scib_flush_rx();
    }

    if (st == (uint16_t)BMS_UART_TX_ACTIVE) {
        uint16_t tx_len = g_bms.tx_len;
        if (tx_len > BMS_TX_BUF_SIZE) {
            tx_len = BMS_TX_BUF_SIZE;
        }
        /* Pump up to 4 bytes into 4-level TX FIFO */
        while (g_bms.tx_idx < tx_len) {
            fifo_cnt = (uint16_t)((SCIB_FFTX >> 8) & 0x1FU);
            if (fifo_cnt >= 4U) {
                break;
            }
            SCIB_TXBUF = (uint16_t)(g_bms.tx_buf[g_bms.tx_idx] & 0x00FFU);
            g_bms.tx_idx++;
        }
        /* All bytes pushed and shift register empty? Wait 1 ms turnaround guard. */
        if (g_bms.tx_idx >= tx_len) {
            fifo_cnt = (uint16_t)((SCIB_FFTX >> 8) & 0x1FU);
            if (fifo_cnt == 0U && (SCIB_CTL2 & 0x0040U) != 0U) {
                g_bms.uart_state = (uint16_t)BMS_UART_TX_GUARD;
            }
        }
    } else if (st == (uint16_t)BMS_UART_TX_GUARD) {
        /* Last stop bit safely gone: switch DE/RE to RX and listen */
        scib_flush_rx();
        scib_set_rx();
        g_bms.uart_state = (uint16_t)BMS_UART_RX_WAIT;
    } else if (st == (uint16_t)BMS_UART_RX_WAIT) {
        uint16_t reads = 0U;
        if (g_bms.rx_mode == BMS_RX_MODE_MODBUS) {
            uint16_t exp_len = g_bms.rx_expected_len;
            while ((((SCIB_FFRX >> 8) & 0x1FU) != 0U) && reads < 4U) {
                uint16_t b = (uint16_t)(SCIB_RXBUF & 0x00FFU);
                reads++;

                if (g_bms.rx_ready) {
                    continue;
                }
                if (!g_bms.rx_started) {
                    /* Ignore DE/RE turnaround noise until expected slave address */
                    if (b == (g_bms.last_cmd_adr & 0x00FFU)) {
                        g_bms.rx_buf[0] = b;
                        g_bms.rx_len = 1U;
                        g_bms.rx_started = 1U;
                        g_bms.rx_overflow = 0U;
                        g_bms.rx_idle_ms = 0U;
                    }
                } else {
                    if (g_bms.rx_len < BMS_RX_BUF_SIZE) {
                        g_bms.rx_buf[g_bms.rx_len] = b;
                        g_bms.rx_len++;
                        g_bms.rx_idle_ms = 0U;
                        if (exp_len > 0U && g_bms.rx_len >= exp_len) {
                            g_bms.rx_started = 0U;
                            g_bms.uart_state = (uint16_t)BMS_UART_IDLE;
                            g_bms.rx_ready = 1U;
                            break;
                        }
                    } else {
                        g_bms.rx_overflow = 1U;
                        g_bms.rx_started = 0U;
                        g_bms.rx_len = 0U;
                    }
                }
            }
            if (reads == 0U && g_bms.rx_started && !g_bms.rx_ready) {
                g_bms.rx_idle_ms++;
                if (g_bms.rx_idle_ms >= BMS_MODBUS_IDLE_MS) {
                    g_bms.rx_started = 0U;
                    g_bms.uart_state = (uint16_t)BMS_UART_IDLE;
                    g_bms.rx_ready = 1U;
                }
            }
        } else {
            while ((((SCIB_FFRX >> 8) & 0x1FU) != 0U) && reads < 4U) {
                uint16_t b = (uint16_t)(SCIB_RXBUF & 0x00FFU);
                reads++;

                if (g_bms.rx_ready) {
                    continue;
                }
                if (b == '~') {
                    g_bms.rx_buf[0] = b;
                    g_bms.rx_len = 1U;
                    g_bms.rx_started = 1U;
                    g_bms.rx_overflow = 0U;
                } else if (g_bms.rx_started) {
                    if (g_bms.rx_len < BMS_RX_BUF_SIZE) {
                        g_bms.rx_buf[g_bms.rx_len] = b;
                        g_bms.rx_len++;
                        if (b == '\r') {
                            g_bms.rx_started = 0U;
                            g_bms.uart_state = (uint16_t)BMS_UART_IDLE;
                            g_bms.rx_ready = 1U;
                            break;
                        }
                    } else {
                        g_bms.rx_overflow = 1U;
                        g_bms.rx_started = 0U;
                        g_bms.rx_len = 0U;
                    }
                }
            }
        }
    }
}

/*
 * Hook 2 (0x3E7002): Replaces LCR 0x003DC093 inside fn_3E0FE5 (1 ms Timer 1 ISR).
 * Calls original fn_3DC093() first, then pumps SCIB FIFO and relay 1 Hz clock.
 */
void bms_timer1_hook(void)
{
    V617_FN_TIMER1_ORIG();
    bms_scib_1ms_tick();
    relay_1ms_tick(&g_relay);
}

/*
 * Out-of-line BMS body so SLA mode (Menu 32 == 0) never allocates bms_inverter_io_t
 * on the 256-word task_comms stack before forwarding to stock fn_3DAC6B().
 */
#pragma FUNC_CANNOT_INLINE(bms_comms_run_bms)
static void bms_comms_run_bms(volatile uint16_t *p_da88, volatile uint16_t *p_da8a)
{
    bms_inverter_io_t io;
    uint16_t was_active;
    uint16_t start_tx;

    io.da88          = *p_da88;
    io.proto_id      = p_da8a[DA8A_OFF_BMS_PROTO];
    io.unit_12v      = V617_UNIT_12V;
    io.rated_max_ccl = V617_RATED_MAX_CCL;
    io.ov_disc_12v   = p_da8a[DA8A_OFF_OV_DISC];
    io.uv_warn_12v   = p_da8a[DA8A_OFF_UV_WARN];
    io.eq_v_12v      = p_da8a[DA8A_OFF_EQ_V];
    io.boost_v_12v   = p_da8a[DA8A_OFF_BOOST_V];
    io.float_v_12v   = p_da8a[DA8A_OFF_FLOAT_V];
    io.max_chg_a     = p_da8a[DA8A_OFF_MAX_CHG_A];
    io.reg_soc       = p_da8a[DA8A_OFF_SOC];
    io.ram_soc       = V617_RAM_SOC;
    io.e6a9_soc_bits = (uint16_t)(V617_FLAGS_E6A9 & BMS_E6A9_SOC_MASK);
    io.e6ab          = V617_BMS_ALARM_E6AB;
    io.e6b8_online   = (uint16_t)(V617_FLAGS_E6B8 & BMS_E6B8_ONLINE);
    io.notify_reload = 0U;
    io.abort_tx      = 0U;

    was_active = g_bms.active_mode;
    start_tx = bms_task_step(&g_bms, &io);

    /* Write back modified V6.17 inverter registers (atomic bit-updates on ISR words) */
    if ((io.da88 & 0x0180U) == 0x0080U) {
        p_da8a[DA8A_OFF_SOC]       = io.reg_soc;
        V617_RAM_SOC               = io.ram_soc;
        c28x_update_bits(&V617_FLAGS_E6A9, BMS_E6A9_SOC_MASK, io.e6a9_soc_bits);
        V617_BMS_ALARM_E6AB        = io.e6ab;
        c28x_update_bits(&V617_FLAGS_E6B8, BMS_E6B8_ONLINE, io.e6b8_online);
        p_da8a[DA8A_OFF_EQ_V]      = io.eq_v_12v;
        p_da8a[DA8A_OFF_BOOST_V]   = io.boost_v_12v;
        p_da8a[DA8A_OFF_FLOAT_V]   = io.float_v_12v;
        p_da8a[DA8A_OFF_MAX_CHG_A] = io.max_chg_a;
    } else if (was_active) {
        /* Clean transition out of BMS mode -> restore user snapshot & clear owned bits */
        c28x_update_bits(&V617_FLAGS_E6A9, BMS_E6A9_SOC_MASK, io.e6a9_soc_bits);
        V617_BMS_ALARM_E6AB        = io.e6ab;
        c28x_update_bits(&V617_FLAGS_E6B8, BMS_E6B8_ONLINE, io.e6b8_online);
        p_da8a[DA8A_OFF_EQ_V]      = io.eq_v_12v;
        p_da8a[DA8A_OFF_BOOST_V]   = io.boost_v_12v;
        p_da8a[DA8A_OFF_FLOAT_V]   = io.float_v_12v;
        p_da8a[DA8A_OFF_MAX_CHG_A] = io.max_chg_a;
        scib_set_rx();
    }

    if (io.abort_tx) {
        scib_set_rx();
        scib_flush_rx();
    }

    if (io.notify_reload) {
        V617_FN_POST_EVENT(4U, 1U);
    }

    if (start_tx) {
        scib_flush_rx();
        scib_set_tx();
        g_bms.uart_state = (uint16_t)BMS_UART_TX_ACTIVE;
    }
}

/*
 * Hook 3 (0x3E7004): Replaces LCR 0x003DAC6B inside fn_3DADD6 (5 ms task_comms)
 * for channel 1 (0xDBC0 / RS485-2).
 *
 * When Menu 32 RS485 BMS is disabled ((*da88 & 0x180) != 0x80) and BMS was not
 * active, forwards straight to V6.17's original fn_3DAC6B() with minimal stack.
 */
void bms_comms_hook(void *ch, void *buf)
{
    volatile uint16_t *p_da88;
    volatile uint16_t *p_da8a;
    uint16_t bms_enabled;

    if (!bms_is_inited()) {
        V617_FN_COMMS_ORIG(ch, buf);
        return;
    }

    p_da88 = (volatile uint16_t *)V617_PTR_DA88;
    p_da8a = (volatile uint16_t *)V617_PTR_DA8A;
    if (p_da88 == (volatile uint16_t *)0 || p_da8a == (volatile uint16_t *)0) {
        V617_FN_COMMS_ORIG(ch, buf);
        return;
    }

    /*
     * Normalize sentinel/boot registers unconditionally on first comms tick
     * (even while 0xE69D == 0 during startup): clears 0xE218 fail-safe and
     * maps stock EEPROM 0x7FFF-clamped sentinels on 0xE215/0xE217 to 0 (STD).
     */
    if (!g_relay.boot_ctrl_cleared) {
        p_da8a[DA8A_OFF_RELAY_CTRL] = 0U;
        if (p_da8a[DA8A_OFF_FAN_MODE] >= FAN_MODE_COUNT) {
            p_da8a[DA8A_OFF_FAN_MODE] = FAN_MODE_STD;
        }
        if (p_da8a[DA8A_OFF_RELAY_MODE] >= RELAY_MODE_COUNT) {
            p_da8a[DA8A_OFF_RELAY_MODE] = RELAY_MODE_STD;
        }
        g_relay.boot_ctrl_cleared = 1U;
    }

    bms_enabled = ((*p_da88 & 0x0180U) == 0x0080U) ? 1U : 0U;
    if (bms_enabled || g_bms.active_mode) {
        bms_comms_run_bms(p_da88, p_da8a);
    }

    if (!bms_enabled) {
        V617_FN_COMMS_ORIG(ch, buf);
    }
}

/*
 * Hook 4 (0x3E7006): Replaces LCR 0x003DC348 inside FUN_003dbd4e (LCD Menu save).
 * Handles Menu 32 (SLA/BMS -> 0xE11D), Menu 33 (PAC..PYL/JKB -> 0xE21B), and
 * Menus 39..42 (custom dry-contact relay -> 0xE216/0xE217/0xE219/0xE21A) with
 * EEPROM persistence via stock fn_3DFA88; forwards all other menus untouched.
 */
uint16_t bms_menu_save_hook(uint16_t menu_id, uint16_t val)
{
    volatile uint16_t *p_da88;
    volatile uint16_t *p_da8a;
    uint16_t da88_tmp;
    uint16_t proto_tmp;
    uint16_t eeprom_reg = 0U;
    uint16_t eeprom_val = 0U;
    uint16_t rc;

    if (menu_id == FAN_MENU_MODE) {
        uint16_t fm = fan_mode_clamp(val);
        p_da8a = (volatile uint16_t *)V617_PTR_DA8A;
        if (p_da8a == (volatile uint16_t *)0) {
            return 0U;
        }
        p_da8a[DA8A_OFF_FAN_MODE] = fm;
        (void)V617_FN_EEPROM_WRITE(FAN_REG_ADDR_MODE, fm);
        return 1U;
    }

    if (menu_id >= RELAY_MENU_MODE && menu_id <= RELAY_MENU_DELAY) {
        uint16_t mode;
        uint16_t th_on;
        uint16_t th_off;
        uint16_t delay_reg;
        uint16_t regs[3];
        uint16_t vals[3];
        uint16_t n;
        uint16_t i;

        p_da8a = (volatile uint16_t *)V617_PTR_DA8A;
        if (p_da8a == (volatile uint16_t *)0) {
            return 0U;
        }

        mode      = p_da8a[DA8A_OFF_RELAY_MODE];
        th_on     = p_da8a[DA8A_OFF_RELAY_TH_ON];
        th_off    = p_da8a[DA8A_OFF_RELAY_TH_OFF];
        delay_reg = p_da8a[DA8A_OFF_RELAY_DELAY];

        n = relay_menu_save(menu_id, val, &mode, &th_on, &th_off, &delay_reg,
                            regs, vals);

        p_da8a[DA8A_OFF_RELAY_MODE]   = mode;
        p_da8a[DA8A_OFF_RELAY_TH_ON]  = th_on;
        p_da8a[DA8A_OFF_RELAY_TH_OFF] = th_off;
        p_da8a[DA8A_OFF_RELAY_DELAY]  = delay_reg;

        for (i = 0U; i < n; i++) {
            (void)V617_FN_EEPROM_WRITE(regs[i], vals[i]);
        }
        return 1U;
    }

    if (menu_id != BMS_MENU_RS485_MODE && menu_id != BMS_MENU_BMS_PROTO) {
        return V617_FN_MENU_SAVE_ORIG(menu_id, val);
    }

    p_da88 = (volatile uint16_t *)V617_PTR_DA88;
    p_da8a = (volatile uint16_t *)V617_PTR_DA8A;
    if (p_da88 == (volatile uint16_t *)0 || p_da8a == (volatile uint16_t *)0) {
        return 0U;
    }

    da88_tmp = *p_da88;
    proto_tmp = p_da8a[DA8A_OFF_BMS_PROTO];
    rc = bms_menu_save_eval(menu_id, val, &da88_tmp, &proto_tmp,
                            &eeprom_reg, &eeprom_val);
    if (rc == 1U) {
        if (menu_id == BMS_MENU_RS485_MODE) {
            *p_da88 = da88_tmp;
        } else {
            p_da8a[DA8A_OFF_BMS_PROTO] = proto_tmp;
        }
        (void)V617_FN_EEPROM_WRITE(eeprom_reg, eeprom_val);
        return 1U;
    }

    return 0U;
}

/* Placed in .econst (Flash) on C28x; 3-char LCD labels for Menu 33 JKB, Menus 39..42, Menu 43 */
static const uint16_t BMS_PROTO_STR_JKB[4] = { 'J', 'K', 'B', 0U };

static const uint16_t RELAY_LCD_STRS[RELAY_STR_COUNT][4] = {
    { 'S', 'T', 'D', 0U },  /* RELAY_STR_STD  */
    { 'C', 'U', 'R', 0U },  /* RELAY_STR_CUR  */
    { 'P', 'W', 'R', 0U },  /* RELAY_STR_PWR  */
    { 'S', 'O', 'C', 0U },  /* RELAY_STR_SOC  */
    { 'P', 'V', ' ', 0U },  /* RELAY_STR_PV   */
    { 'G', 'R', 'D', 0U },  /* RELAY_STR_GRD  */
    { 'M', 'A', 'N', 0U },  /* RELAY_STR_MAN  */
    { 'T', 'M', 'P', 0U },  /* RELAY_STR_TMP  */
    { 'O', 'F', 'F', 0U },  /* RELAY_STR_OFF  */
    { 'O', 'N', ' ', 0U },  /* RELAY_STR_ON   */
    { 'R', 'E', 'M', 0U },  /* RELAY_STR_REM  */
    { 'L', 'O', 'S', 0U },  /* RELAY_STR_LOS  */
    { 'A', 'C', ' ', 0U },  /* RELAY_STR_OK   (Grid present: "AC ") */
    { '_', '_', '_', 0U },  /* RELAY_STR_DASH (0x5F maps to 0x02 middle bar '-' in 0x3E5986) */
};

static const uint16_t FAN_LCD_STRS[FAN_MODE_COUNT][4] = {
    { 'S', 'T', 'D', 0U },  /* FAN_MODE_STD */
    { 'B', 'Y', 'P', 0U },  /* FAN_MODE_BYP */
    { 'T', 'M', 'P', 0U },  /* FAN_MODE_TMP */
    { 'E', 'C', 'O', 0U },  /* FAN_MODE_ECO */
    { 'F', 'U', 'L', 0U },  /* FAN_MODE_MAX ("FUL" renders cleanly on 7-seg) */
};

/*
 * Hook 5 (0x3E7008): Replaces LCR 0x003DD68E inside fn_3DD39B (LCD Menu draw).
 * Runs stock fn_3DD68E() first (draws menu number 00..99 and handles Menus 0..38),
 * then renders Menu 33 (PAC..PYL/JKB), Menus 39..42 (relay), and Menu 43 (fan).
 */
void bms_menu_draw_hook(void)
{
    uint16_t menu_id;

    V617_FN_MENU_DRAW_ORIG();

    menu_id = V617_UI_MENU_ID;

    if (menu_id == BMS_MENU_BMS_PROTO) {
        if (V617_UI_MODE == 2U || V617_UI_BLINK_CNT < 6U) {
            uint16_t idx = bms_menu_proto_clamp(V617_UI_MENU_VAL);
            if (idx == BMS_MENU_PROTO_JKB) {
                V617_FN_LCD_PUTS(BMS_PROTO_STR_JKB);
            } else {
                V617_FN_LCD_PUTS(V617_PROTO_STR_TABLE[idx]);
            }
        }
        return;
    }

    if (menu_id == FAN_MENU_MODE) {
        if (V617_UI_MODE == 2U || V617_UI_BLINK_CNT < 6U) {
            uint16_t fm = fan_mode_clamp(V617_UI_MENU_VAL);
            V617_FN_LCD_PUTS(FAN_LCD_STRS[fm]);
        }
        return;
    }

    if (menu_id >= RELAY_MENU_MODE && menu_id <= RELAY_MENU_DELAY) {
        volatile uint16_t *p_da8a = (volatile uint16_t *)V617_PTR_DA8A;
        uint16_t mode = (p_da8a != (volatile uint16_t *)0) ? p_da8a[DA8A_OFF_RELAY_MODE] : 0U;
        relay_disp_t disp;

        relay_menu_format_disp(menu_id, mode, V617_UI_MENU_VAL, &disp);

        if (disp.unit_icon != RELAY_UNIT_NONE) {
            V617_FN_LCD_UNIT(disp.unit_icon);
        }

        if (V617_UI_MODE == 2U || V617_UI_BLINK_CNT < 6U) {
            if (disp.kind == RELAY_DISP_NUM) {
                V617_FN_LCD_PUT_NUM(disp.val, disp.dec_places);
            } else {
                uint16_t sidx = (disp.val < RELAY_STR_COUNT) ? disp.val : RELAY_STR_DASH;
                V617_FN_LCD_PUTS(RELAY_LCD_STRS[sidx]);
            }
        }
    }
}

/*
 * Hook 6 (0x3E700A): Replaces stock dry-contact block at 0x3DCCCD (end of
 * battery_charger_fsm). Evaluates STD/CUR/PWR/SOC/PV/GRD/MAN/TMP relay mode,
 * updates 0xE07F bit 6 atomically, and mirrors live state to 0xE218.
 */
void relay_eval_hook(void)
{
    volatile uint16_t *p_da8a = (volatile uint16_t *)V617_PTR_DA8A;
    relay_io_t io;
    int16_t t_dcac;
    int16_t t_dcdc;

    if (p_da8a == (volatile uint16_t *)0) {
        return;
    }

    if (p_da8a[DA8A_OFF_RELAY_MODE] >= RELAY_MODE_COUNT) {
        p_da8a[DA8A_OFF_RELAY_MODE] = RELAY_MODE_STD;
    }

    /* Normalize out-of-range delay bytes in RAM (A-L2) so foreign Modbus writes
     * like 0x00FF cannot cause EW11 patch-presence check to lock out writes. */
    {
        uint16_t raw_delay = p_da8a[DA8A_OFF_RELAY_DELAY];
        uint16_t t_on_s;
        uint16_t t_off_s;
        uint16_t clamped_delay;
        relay_delay_unpack(raw_delay, &t_on_s, &t_off_s);
        clamped_delay = relay_delay_pack(t_on_s, t_off_s);
        if (clamped_delay != raw_delay) {
            p_da8a[DA8A_OFF_RELAY_DELAY] = clamped_delay;
        }
        io.delay_reg = clamped_delay;
    }

    io.mode         = p_da8a[DA8A_OFF_RELAY_MODE];
    io.th_on        = p_da8a[DA8A_OFF_RELAY_TH_ON];
    io.th_off       = p_da8a[DA8A_OFF_RELAY_TH_OFF];
    io.ctrl_reg     = p_da8a[DA8A_OFF_RELAY_CTRL];

    io.vbat_raw     = V617_VBAT_RAW;
    io.stock_th_on  = p_da8a[DA8A_OFF_STOCK_RLY_ON];
    io.stock_th_off = p_da8a[DA8A_OFF_STOCK_RLY_OFF];
    io.stock_cnt    = V617_RELAY_STOCK_CNT;

    io.soc_pct      = p_da8a[DA8A_OFF_SOC];
    io.pv_power_w   = p_da8a[DA8A_OFF_PV_POWER];
    io.vgrid_01v    = p_da8a[DA8A_OFF_VGRID];
    io.load_cur_01a = p_da8a[DA8A_OFF_LOAD_CUR];
    io.load_power_w = p_da8a[DA8A_OFF_LOAD_PWR];

    t_dcac = V617_TEMP_DCAC_01C;
    t_dcdc = V617_TEMP_DCDC_01C;
    io.temp_max_01c = (t_dcdc > t_dcac) ? t_dcdc : t_dcac;

    io.relay_out    = (V617_RELAY_OUT_REG & V617_RELAY_OUT_BIT) ? 1U : 0U;

    relay_eval_step(&g_relay, &io);

    V617_RELAY_STOCK_CNT = io.stock_cnt;
    p_da8a[DA8A_OFF_RELAY_CTRL] = io.ctrl_reg;
    c28x_update_bits(&V617_RELAY_OUT_REG, V617_RELAY_OUT_BIT,
                     io.relay_out ? V617_RELAY_OUT_BIT : 0U);
}

/*
 * Hook 7 (0x3E700C): Replaces all 3 callers of fn_3DC116 (menu value read).
 * Returns current value for Menus 39..43; forwards Menus 0..38 to stock fn_3DC116.
 */
uint16_t relay_menu_read_hook(uint16_t menu_id)
{
    volatile uint16_t *p_da8a;

    if (menu_id == FAN_MENU_MODE) {
        p_da8a = (volatile uint16_t *)V617_PTR_DA8A;
        return (p_da8a != (volatile uint16_t *)0)
                   ? fan_mode_clamp(p_da8a[DA8A_OFF_FAN_MODE])
                   : FAN_MODE_STD;
    }

    if (menu_id < RELAY_MENU_MODE || menu_id > RELAY_MENU_DELAY) {
        return V617_FN_MENU_READ_ORIG(menu_id);
    }

    p_da8a = (volatile uint16_t *)V617_PTR_DA8A;
    if (p_da8a == (volatile uint16_t *)0) {
        return 0U;
    }

    return relay_menu_read(menu_id,
                           p_da8a[DA8A_OFF_RELAY_MODE],
                           p_da8a[DA8A_OFF_RELAY_TH_ON],
                           p_da8a[DA8A_OFF_RELAY_TH_OFF],
                           p_da8a[DA8A_OFF_RELAY_DELAY]);
}

/*
 * Hook 8 (0x3E700E): Replaces both callers of fn_3DBC26 (menu value UP/DOWN step).
 * Applies dynamic per-mode bounds/steps for Menus 39..43; forwards Menus 0..38.
 */
void relay_menu_step_hook(int16_t delta)
{
    uint16_t menu_id = V617_UI_MENU_ID;
    volatile uint16_t *p_da8a;

    if (menu_id == FAN_MENU_MODE) {
        V617_UI_MENU_VAL = fan_menu_step(V617_UI_MENU_VAL, delta);
        return;
    }

    if (menu_id < RELAY_MENU_MODE || menu_id > RELAY_MENU_DELAY) {
        V617_FN_MENU_STEP_ORIG(delta);
        return;
    }

    p_da8a = (volatile uint16_t *)V617_PTR_DA8A;
    if (p_da8a == (volatile uint16_t *)0) {
        return;
    }

    V617_UI_MENU_VAL = relay_menu_step(menu_id,
                                       p_da8a[DA8A_OFF_RELAY_MODE],
                                       V617_UI_MENU_VAL,
                                       delta);
}

/*
 * Hook 9 (0x3E7010): Replaces LCR 0x003DFADB inside fn_3DA171 (Modbus EEPROM persist).
 * Matches fn_3DFADB COFF ABI: ram_ptr -> XAR4, reg_addr -> AL, count -> AH.
 * Skips 24Cxx EEPROM writes for volatile remote-control register 0xE218 (zero wear).
 */
uint16_t modbus_persist_hook(const uint16_t *ram_ptr, uint16_t reg_addr, uint16_t count)
{
    uint16_t i;
    uint16_t wrote = 0U;

    for (i = 0U; i < count; i++) {
        uint16_t reg = (uint16_t)(reg_addr + i);
        if (reg == RELAY_REG_ADDR_CTRL) {
            continue;
        }
        if ((uint16_t)V617_FN_EEPROM_WRITE(reg, ram_ptr[i]) == 1U) {
            wrote = 1U;
        }
    }
    return wrote;
}

/*
 * Hook 10 (0x3E7012): Replaces LCR 0x003E161A at 0x3E1964 (cooling fan controller).
 * Mode 0 (STD) invokes stock fn_3E161A() verbatim. Modes 1..4 (BYP/TMP/ECO/MAX)
 * run integer-only fan_eval_step() with unconditional thermal floor & Fault 21.
 */
void fan_eval_hook(void)
{
    volatile uint16_t *p_da8a = (volatile uint16_t *)V617_PTR_DA8A;
    uint16_t mode;
    fan_io_t io;

    if (p_da8a == (volatile uint16_t *)0) {
        V617_FN_FAN_ORIG();
        return;
    }

    mode = p_da8a[DA8A_OFF_FAN_MODE];
    if (mode >= FAN_MODE_COUNT) {
        mode = FAN_MODE_STD;
        p_da8a[DA8A_OFF_FAN_MODE] = FAN_MODE_STD;
    }

    if (mode == FAN_MODE_STD) {
        V617_FN_FAN_ORIG();
        return;
    }

    io.mode          = mode;
    io.sys_state     = V617_SYS_STATE_E6B4;
    io.is_bypass     = (V617_INV_MODE_E6B5 == 0U) ? 1U : 0U;
    io.pv_active     = (V617_FLAGS_E6B6 & 0x0400U) ? 1U : 0U;
    io.pv_power_w    = p_da8a[DA8A_OFF_PV_POWER];
    io.pv_max_w      = V617_PV_MAX_W;
    io.load_pct      = V617_LOAD_PCT;
    io.chg_cur_01a   = V617_CHG_CUR_01A;
    io.chg_max_01a   = V617_CHG_MAX_01A;
    io.t_dcac_01c    = V617_TEMP_DCAC_01C;
    io.t_dcdc_01c    = V617_TEMP_DCDC_01C;
    io.t_xfmr_01c    = V617_TEMP_XFMR_01C;
    io.tach_ok       = (V617_FAN_TACH_REG & V617_FAN_TACH_BIT) ? 1U : 0U;

    io.lpf_q16       = V617_FAN_LPF_Q16;
    io.on_cnt        = V617_FAN_ON_CNT;
    io.off_cnt       = V617_FAN_OFF_CNT;
    io.fan_on        = V617_FAN_ON_STATE;
    io.fan_fault     = (V617_FLAGS_E6A9 & V617_FAN_FAULT_BIT) ? 1U : 0U;
    io.tach_fail_cnt = V617_FAN_TACH_FAIL_CNT;
    io.tach_rec_cnt  = V617_FAN_TACH_REC_CNT;

    fan_eval_step(&io);
    if (io.use_stock) {
        V617_FN_FAN_ORIG();
        return;
    }
    if (io.skipped) {
        return;
    }

    V617_FAN_LPF_Q16       = io.lpf_q16;
    V617_FAN_ON_CNT        = io.on_cnt;
    V617_FAN_OFF_CNT       = io.off_cnt;
    V617_FAN_ON_STATE      = io.fan_on;
    V617_FAN_TACH_FAIL_CNT = io.tach_fail_cnt;
    V617_FAN_TACH_REC_CNT  = io.tach_rec_cnt;

    if (io.pwm_enable) {
        EPWM7_CMPA = io.cmpa;
        asm(" EALLOW");
        EPWM7_TZCLR |= 0x0004U;
        EPWM7_TZCTL |= 0x0003U;
        asm(" EDIS");
    } else {
        asm(" EALLOW");
        EPWM7_TZFRC |= 0x0004U;
        EPWM7_TZCTL = (uint16_t)((EPWM7_TZCTL & 0xFFFCU) | 0x0002U);
        asm(" EDIS");
        EPWM7_CMPA = 1U;
    }

    c28x_update_bits(&V617_FLAGS_E6A9, V617_FAN_FAULT_BIT,
                     io.fan_fault ? V617_FAN_FAULT_BIT : 0U);

    if (io.post_fault_event) {
        V617_FN_POST_EVENT(1U, 1U);
    }
}
