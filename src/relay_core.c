#include "relay_core.h"

void relay_state_init(relay_state_t *st)
{
    st->ms_accum          = 0U;
    st->sec_ticks         = 0U;
    st->last_sec          = 0U;
    st->debounce_sec      = 0U;
    st->last_mode         = RELAY_MODE_STD;
    st->relay_on          = 0U;
    st->pending           = 0U;
    st->boot_ctrl_cleared = 0U;
    st->init_magic        = RELAY_INIT_MAGIC;
    st->init_magic2       = RELAY_INIT_MAGIC2;
}

void relay_1ms_tick(relay_state_t *st)
{
    uint16_t ms;

    if (st->init_magic != RELAY_INIT_MAGIC || st->init_magic2 != RELAY_INIT_MAGIC2) {
        return;
    }

    ms = (uint16_t)(st->ms_accum + 1U);
    if (ms >= 1000U) {
        st->ms_accum = 0U;
        st->sec_ticks = (uint16_t)(st->sec_ticks + 1U);
    } else {
        st->ms_accum = ms;
    }
}

uint16_t relay_mode_clamp(uint16_t mode)
{
    if (mode >= RELAY_MODE_COUNT) {
        return RELAY_MODE_STD;
    }
    return mode;
}

void relay_mode_defaults(uint16_t mode, uint16_t *th_on, uint16_t *th_off)
{
    switch (relay_mode_clamp(mode)) {
    case RELAY_MODE_CUR:
        *th_on  = 150U;   /* 15.0 A */
        *th_off = 110U;   /* 11.0 A */
        break;
    case RELAY_MODE_PWR:
        *th_on  = 3000U;  /* 3.00 kW */
        *th_off = 2200U;  /* 2.20 kW */
        break;
    case RELAY_MODE_SOC:
        *th_on  = 80U;    /* 80 % */
        *th_off = 60U;    /* 60 % */
        break;
    case RELAY_MODE_PV:
        *th_on  = 1000U;  /* 1.00 kW */
        *th_off = 500U;   /* 0.50 kW */
        break;
    case RELAY_MODE_GRD:
        *th_on  = RELAY_GRD_LOSS;
        *th_off = 0U;
        break;
    case RELAY_MODE_MAN:
        *th_on  = RELAY_MAN_OFF;
        *th_off = 0U;
        break;
    case RELAY_MODE_TMP:
        *th_on  = 500U;   /* 50.0 C */
        *th_off = 420U;   /* 42.0 C */
        break;
    case RELAY_MODE_STD:
    default:
        *th_on  = 0U;
        *th_off = 0U;
        break;
    }
}

uint16_t relay_thresholds_valid(uint16_t mode, uint16_t th_on, uint16_t th_off)
{
    /* Per-mode lower & upper bounds (A-M1): strictly rejects leftover GRD/MAN
     * sub-mode values (0..2) after a remote Modbus/MQTT mode switch. */
    switch (relay_mode_clamp(mode)) {
    case RELAY_MODE_STD:
        return 1U;
    case RELAY_MODE_CUR:
        return (th_on >= 10U && th_on <= 300U &&
                th_off >= 10U && th_off <= 300U) ? 1U : 0U;
    case RELAY_MODE_PWR:
        return (th_on >= 100U && th_on <= 5500U &&
                th_off >= 100U && th_off <= 5500U) ? 1U : 0U;
    case RELAY_MODE_SOC:
        return (th_on >= 5U && th_on <= 100U &&
                th_off >= 5U && th_off <= 100U) ? 1U : 0U;
    case RELAY_MODE_PV:
        return (th_on >= 100U && th_on <= 6000U &&
                th_off >= 100U && th_off <= 6000U) ? 1U : 0U;
    case RELAY_MODE_GRD:
        return (th_on <= 1U) ? 1U : 0U;
    case RELAY_MODE_MAN:
        return (th_on <= 2U) ? 1U : 0U;
    case RELAY_MODE_TMP:
        return (th_on >= 10U && th_on <= 900U &&
                th_off >= 10U && th_off <= 900U) ? 1U : 0U;
    default:
        return 0U;
    }
}

void relay_delay_unpack(uint16_t delay_reg, uint16_t *t_on_s, uint16_t *t_off_s)
{
    uint16_t on_s  = (uint16_t)((delay_reg >> 8) & 0x00FFU);
    uint16_t off_s = (uint16_t)(delay_reg & 0x00FFU);

    if (on_s > RELAY_DELAY_MAX_S) {
        on_s = RELAY_DELAY_MAX_S;
    }
    if (off_s > RELAY_DELAY_MAX_S) {
        off_s = RELAY_DELAY_MAX_S;
    }
    *t_on_s  = on_s;
    *t_off_s = off_s;
}

uint16_t relay_delay_pack(uint16_t t_on_s, uint16_t t_off_s)
{
    if (t_on_s > RELAY_DELAY_MAX_S) {
        t_on_s = RELAY_DELAY_MAX_S;
    }
    if (t_off_s > RELAY_DELAY_MAX_S) {
        t_off_s = RELAY_DELAY_MAX_S;
    }
    return (uint16_t)((t_on_s << 8) | t_off_s);
}

/*
 * Dual-direction hysteresis comparator:
 *  - High-trigger (th_on >= th_off): turn ON when val >= th_on,
 *                                    turn OFF when val <= th_off (or < when equal).
 *  - Low-trigger  (th_on <  th_off): turn ON when val <= th_on,
 *                                    turn OFF when val >= th_off.
 */
static uint16_t relay_hysteresis(uint16_t val, uint16_t th_on, uint16_t th_off,
                                 uint16_t cur_on)
{
    if (th_on >= th_off) {
        if (!cur_on) {
            return (val >= th_on) ? 1U : 0U;
        }
        if (th_on == th_off) {
            return (val < th_off) ? 0U : 1U;
        }
        return (val <= th_off) ? 0U : 1U;
    }

    /* Low-trigger (th_on < th_off) */
    if (!cur_on) {
        return (val <= th_on) ? 1U : 0U;
    }
    return (val >= th_off) ? 0U : 1U;
}

static uint16_t relay_eval_stock_std(relay_io_t *io)
{
    uint16_t out = io->relay_out ? 1U : 0U;

    /* Exact match to stock V6.17 0x3DCCCD..0x3DCCFB */
    if (!out) {
        if (io->stock_th_on >= io->vbat_raw) {
            io->stock_cnt = (uint16_t)(io->stock_cnt + 1U);
            if (io->stock_cnt >= 60U) {
                io->stock_cnt = 60U;
                out = 1U;
            }
        }
    } else {
        if (io->stock_th_off <= io->vbat_raw) {
            if (io->stock_cnt == 0U) {
                out = 0U;
            } else {
                io->stock_cnt = (uint16_t)(io->stock_cnt - 1U);
            }
        }
    }
    return out;
}

void relay_eval_step(relay_state_t *st, relay_io_t *io)
{
    uint16_t mode;
    uint16_t now_sec;
    uint16_t elapsed_s;
    uint16_t t_on_s;
    uint16_t t_off_s;
    uint16_t desired;
    uint16_t rem_cmd;

    if (st->init_magic != RELAY_INIT_MAGIC || st->init_magic2 != RELAY_INIT_MAGIC2) {
        relay_state_init(st);
    }

    /* Fail-safe boot clear of 0xE218 remote command (stock EEPROM holds 0x7FFF) */
    if (!st->boot_ctrl_cleared) {
        io->ctrl_reg = 0U;
        st->boot_ctrl_cleared = 1U;
    }

    now_sec = st->sec_ticks;
    elapsed_s = (uint16_t)(now_sec - st->last_sec);
    st->last_sec = now_sec;

    mode = relay_mode_clamp(io->mode);
    if (mode != st->last_mode) {
        st->debounce_sec = 0U;
        st->pending = 0U;
        if (mode != RELAY_MODE_STD) {
            st->relay_on = 0U;
        }
        st->last_mode = mode;
    }

    rem_cmd = (uint16_t)(io->ctrl_reg & RELAY_CTRL_REM_CMD);
    if (mode != RELAY_MODE_MAN || io->th_on != RELAY_MAN_REM) {
        rem_cmd = 0U;
    }

    if (mode == RELAY_MODE_STD) {
        st->relay_on = relay_eval_stock_std(io);
        st->debounce_sec = 0U;
        st->pending = 0U;
    } else if (!relay_thresholds_valid(mode, io->th_on, io->th_off)) {
        /* Fail-safe OFF when thresholds are out of bounds for the active mode */
        st->relay_on = 0U;
        st->debounce_sec = 0U;
        st->pending = 0U;
    } else if (mode == RELAY_MODE_MAN) {
        if (io->th_on == RELAY_MAN_ON) {
            st->relay_on = 1U;
        } else if (io->th_on == RELAY_MAN_REM) {
            st->relay_on = rem_cmd ? 1U : 0U;
        } else {
            st->relay_on = 0U;
        }
        st->debounce_sec = 0U;
        st->pending = 0U;
    } else {
        switch (mode) {
        case RELAY_MODE_CUR:
            desired = relay_hysteresis(io->load_cur_01a, io->th_on, io->th_off,
                                       st->relay_on);
            break;
        case RELAY_MODE_PWR:
            desired = relay_hysteresis(io->load_power_w, io->th_on, io->th_off,
                                       st->relay_on);
            break;
        case RELAY_MODE_SOC:
            desired = relay_hysteresis(io->soc_pct, io->th_on, io->th_off,
                                       st->relay_on);
            break;
        case RELAY_MODE_PV:
            desired = relay_hysteresis(io->pv_power_w, io->th_on, io->th_off,
                                       st->relay_on);
            break;
        case RELAY_MODE_GRD: {
            uint16_t grid_ok = (io->vgrid_01v >= RELAY_GRID_PRESENT_01V) ? 1U : 0U;
            desired = (io->th_on == RELAY_GRD_OK) ? grid_ok : (grid_ok ? 0U : 1U);
            break;
        }
        case RELAY_MODE_TMP: {
            uint16_t t_u = (io->temp_max_01c > 0) ? (uint16_t)io->temp_max_01c : 0U;
            desired = relay_hysteresis(t_u, io->th_on, io->th_off, st->relay_on);
            break;
        }
        default:
            desired = 0U;
            break;
        }

        if (desired == st->relay_on) {
            st->debounce_sec = 0U;
            st->pending = 0U;
        } else {
            uint16_t target_s;
            relay_delay_unpack(io->delay_reg, &t_on_s, &t_off_s);
            target_s = desired ? t_on_s : t_off_s;
            if (target_s == 0U) {
                st->relay_on = desired;
                st->debounce_sec = 0U;
                st->pending = 0U;
            } else if (!st->pending) {
                /* Start fresh countdown; do not credit time elapsed before mismatch */
                st->debounce_sec = 0U;
                st->pending = 1U;
            } else {
                uint32_t acc = (uint32_t)st->debounce_sec + (uint32_t)elapsed_s;
                if (acc >= (uint32_t)target_s) {
                    st->relay_on = desired;
                    st->debounce_sec = 0U;
                    st->pending = 0U;
                } else {
                    st->debounce_sec = (uint16_t)acc;
                    st->pending = 1U;
                }
            }
        }
    }

    io->relay_out = st->relay_on ? 1U : 0U;
    io->ctrl_reg = (uint16_t)(rem_cmd
                              | (io->relay_out ? RELAY_CTRL_LIVE_ON : 0U)
                              | (st->pending ? RELAY_CTRL_PENDING : 0U));
}

static void relay_menu_bounds(uint16_t menu_id, uint16_t mode,
                              uint16_t *out_min, uint16_t *out_max,
                              uint16_t *out_step)
{
    uint16_t m = relay_mode_clamp(mode);

    if (menu_id == RELAY_MENU_MODE) {
        *out_min  = 0U;
        *out_max  = RELAY_MODE_COUNT - 1U;
        *out_step = 1U;
        return;
    }

    if (menu_id == RELAY_MENU_DELAY) {
        *out_min  = 0U;
        *out_max  = RELAY_DELAY_MAX_S;
        *out_step = 5U;
        return;
    }

    if (menu_id == RELAY_MENU_TH_ON) {
        switch (m) {
        case RELAY_MODE_CUR:
            *out_min = 10U;  *out_max = 300U;  *out_step = 5U;   return;
        case RELAY_MODE_PWR:
            *out_min = 100U; *out_max = 5500U; *out_step = 100U; return;
        case RELAY_MODE_SOC:
            *out_min = 1U;   *out_max = 100U;  *out_step = 5U;   return;
        case RELAY_MODE_PV:
            *out_min = 100U; *out_max = 6000U; *out_step = 100U; return;
        case RELAY_MODE_GRD:
            *out_min = 0U;   *out_max = 1U;    *out_step = 1U;   return;
        case RELAY_MODE_MAN:
            *out_min = 0U;   *out_max = 2U;    *out_step = 1U;   return;
        case RELAY_MODE_TMP:
            *out_min = 0U;   *out_max = 900U;  *out_step = 10U;  return;
        default:
            *out_min = 0U;   *out_max = 0U;    *out_step = 0U;   return;
        }
    }

    if (menu_id == RELAY_MENU_TH_OFF) {
        switch (m) {
        case RELAY_MODE_CUR:
            *out_min = 0U;   *out_max = 300U;  *out_step = 5U;   return;
        case RELAY_MODE_PWR:
            *out_min = 0U;   *out_max = 5500U; *out_step = 100U; return;
        case RELAY_MODE_SOC:
            *out_min = 0U;   *out_max = 100U;  *out_step = 5U;   return;
        case RELAY_MODE_PV:
            *out_min = 0U;   *out_max = 6000U; *out_step = 100U; return;
        case RELAY_MODE_TMP:
            *out_min = 0U;   *out_max = 900U;  *out_step = 10U;  return;
        default:
            *out_min = 0U;   *out_max = 0U;    *out_step = 0U;   return;
        }
    }

    *out_min = 0U;
    *out_max = 0U;
    *out_step = 0U;
}

uint16_t relay_menu_read(uint16_t menu_id, uint16_t mode, uint16_t th_on,
                         uint16_t th_off, uint16_t delay_reg)
{
    uint16_t t_on_s;
    uint16_t t_off_s;
    uint16_t mn;
    uint16_t mx;
    uint16_t stp;
    uint16_t v;

    switch (menu_id) {
    case RELAY_MENU_MODE:
        return relay_mode_clamp(mode);
    case RELAY_MENU_TH_ON:
        v = th_on;
        break;
    case RELAY_MENU_TH_OFF:
        v = th_off;
        break;
    case RELAY_MENU_DELAY:
        relay_delay_unpack(delay_reg, &t_on_s, &t_off_s);
        return t_off_s;
    default:
        return 0U;
    }

    relay_menu_bounds(menu_id, mode, &mn, &mx, &stp);
    if (stp == 0U) {
        return 0U;
    }
    if (v < mn) {
        return mn;
    }
    if (v > mx) {
        return mx;
    }
    return v;
}

uint16_t relay_menu_step(uint16_t menu_id, uint16_t mode, uint16_t cur_val,
                         int16_t delta)
{
    uint16_t mn;
    uint16_t mx;
    uint16_t stp;
    int32_t next;

    relay_menu_bounds(menu_id, mode, &mn, &mx, &stp);
    if (stp == 0U) {
        return 0U;
    }

    if (delta > 0) {
        next = (int32_t)cur_val + (int32_t)stp;
        if (next > (int32_t)mx) {
            /* Wrap enum selectors (Mode, GRD, MAN); clamp numeric thresholds */
            if (stp == 1U && mx <= (RELAY_MODE_COUNT - 1U)) {
                return mn;
            }
            return mx;
        }
        return (uint16_t)next;
    }

    if (delta < 0) {
        next = (int32_t)cur_val - (int32_t)stp;
        if (next < (int32_t)mn) {
            if (stp == 1U && mx <= (RELAY_MODE_COUNT - 1U)) {
                return mx;
            }
            return mn;
        }
        return (uint16_t)next;
    }

    return cur_val;
}

/*
 * Evaluate LCD save for Menus 39..42.
 * Returns number of EEPROM writes to perform (0..3), populating out_regs/out_vals.
 */
uint16_t relay_menu_save(uint16_t menu_id, uint16_t val,
                         uint16_t *mode, uint16_t *th_on,
                         uint16_t *th_off, uint16_t *delay_reg,
                         uint16_t *out_regs, uint16_t *out_vals)
{
    uint16_t mn;
    uint16_t mx;
    uint16_t stp;

    if (menu_id == RELAY_MENU_MODE) {
        uint16_t new_mode = relay_mode_clamp(val);
        uint16_t old_mode = relay_mode_clamp(*mode);
        uint16_t n = 0U;

        *mode = new_mode;
        out_regs[n] = RELAY_REG_ADDR_MODE;
        out_vals[n] = new_mode;
        n++;

        /* Switching mode initializes clean mode-appropriate thresholds */
        if (new_mode != old_mode) {
            uint16_t def_on = 0U;
            uint16_t def_off = 0U;
            relay_mode_defaults(new_mode, &def_on, &def_off);
            *th_on  = def_on;
            *th_off = def_off;
            out_regs[n] = RELAY_REG_ADDR_TH_ON;
            out_vals[n] = def_on;
            n++;
            out_regs[n] = RELAY_REG_ADDR_TH_OFF;
            out_vals[n] = def_off;
            n++;
        }
        return n;
    }

    if (menu_id == RELAY_MENU_TH_ON) {
        relay_menu_bounds(menu_id, *mode, &mn, &mx, &stp);
        if (stp == 0U) {
            return 0U;
        }
        if (val < mn) {
            val = mn;
        }
        if (val > mx) {
            val = mx;
        }
        *th_on = val;
        out_regs[0] = RELAY_REG_ADDR_TH_ON;
        out_vals[0] = val;
        return 1U;
    }

    if (menu_id == RELAY_MENU_TH_OFF) {
        relay_menu_bounds(menu_id, *mode, &mn, &mx, &stp);
        if (stp == 0U) {
            return 0U;
        }
        if (val < mn) {
            val = mn;
        }
        if (val > mx) {
            val = mx;
        }
        *th_off = val;
        out_regs[0] = RELAY_REG_ADDR_TH_OFF;
        out_vals[0] = val;
        return 1U;
    }

    if (menu_id == RELAY_MENU_DELAY) {
        uint16_t cur_on_s = 0U;
        uint16_t cur_off_s = 0U;
        uint16_t t_off_s = (val > RELAY_DELAY_MAX_S) ? RELAY_DELAY_MAX_S : val;
        uint16_t packed;

        /* Preserve existing T_on set via Modbus/HA when editing T_off on LCD */
        relay_delay_unpack(*delay_reg, &cur_on_s, &cur_off_s);
        (void)cur_off_s;
        packed = relay_delay_pack(cur_on_s, t_off_s);

        *delay_reg = packed;
        out_regs[0] = RELAY_REG_ADDR_DELAY;
        out_vals[0] = packed;
        return 1U;
    }

    return 0U;
}

void relay_menu_format_disp(uint16_t menu_id, uint16_t mode, uint16_t val,
                            relay_disp_t *disp)
{
    uint16_t m = relay_mode_clamp(mode);

    disp->kind       = RELAY_DISP_STR;
    disp->val        = RELAY_STR_DASH;
    disp->dec_places = 0U;
    disp->unit_icon  = RELAY_UNIT_NONE;

    if (menu_id == RELAY_MENU_MODE) {
        disp->val = relay_mode_clamp(val); /* RELAY_STR_STD..RELAY_STR_TMP == 0..7 */
        return;
    }

    if (menu_id == RELAY_MENU_DELAY) {
        disp->kind = RELAY_DISP_NUM;
        disp->val  = (val > RELAY_DELAY_MAX_S) ? RELAY_DELAY_MAX_S : val;
        return;
    }

    if (menu_id == RELAY_MENU_TH_ON) {
        if (m == RELAY_MODE_GRD) {
            disp->val = (val == RELAY_GRD_OK) ? RELAY_STR_OK : RELAY_STR_LOS;
            return;
        }
        if (m == RELAY_MODE_MAN) {
            if (val == RELAY_MAN_ON) {
                disp->val = RELAY_STR_ON;
            } else if (val == RELAY_MAN_REM) {
                disp->val = RELAY_STR_REM;
            } else {
                disp->val = RELAY_STR_OFF;
            }
            return;
        }
    }

    if (menu_id == RELAY_MENU_TH_ON || menu_id == RELAY_MENU_TH_OFF) {
        switch (m) {
        case RELAY_MODE_CUR:
            disp->kind       = RELAY_DISP_NUM;
            disp->val        = (val > 999U) ? 999U : val;
            disp->dec_places = 1U;
            disp->unit_icon  = RELAY_UNIT_A;
            return;
        case RELAY_MODE_PWR:
        case RELAY_MODE_PV:
            disp->kind       = RELAY_DISP_NUM;
            {
                uint32_t scaled = ((uint32_t)val + 5UL) / 10UL; /* W -> 0.01 kW */
                disp->val = (scaled > 999UL) ? 999U : (uint16_t)scaled;
            }
            disp->dec_places = 2U;
            disp->unit_icon  = RELAY_UNIT_KW;
            return;
        case RELAY_MODE_SOC:
            disp->kind       = RELAY_DISP_NUM;
            disp->val        = (val > 100U) ? 100U : val;
            disp->dec_places = 0U;
            disp->unit_icon  = RELAY_UNIT_NONE;
            return;
        case RELAY_MODE_TMP:
            disp->kind       = RELAY_DISP_NUM;
            disp->val        = (val > 900U) ? 900U : val;
            disp->dec_places = 1U;
            disp->unit_icon  = RELAY_UNIT_NONE;
            return;
        default:
            /* STD, GRD (Menu 41), MAN (Menu 41) -> "---" */
            return;
        }
    }
}
