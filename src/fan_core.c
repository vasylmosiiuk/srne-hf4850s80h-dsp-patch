#include "fan_core.h"

uint16_t fan_mode_clamp(uint16_t mode)
{
    if (mode >= FAN_MODE_COUNT) {
        return FAN_MODE_STD;
    }
    return mode;
}

static uint16_t clamp_pct(uint32_t v)
{
    if (v < 10UL) {
        return 10U;
    }
    if (v > 100UL) {
        return 100U;
    }
    return (uint16_t)v;
}

static uint16_t calc_ratio_pct(uint16_t val, uint16_t denom, uint16_t scale_num,
                               uint16_t scale_den)
{
    uint32_t pct;
    if (denom == 0U) {
        return 10U;
    }
    pct = ((uint32_t)val * 100UL * (uint32_t)scale_num) /
          ((uint32_t)denom * (uint32_t)scale_den);
    return clamp_pct(pct + 10UL);
}

static int16_t fan_effective_temp_01c(int16_t t_dcac, int16_t t_dcdc, int16_t t_xfmr)
{
    int16_t t_semi = (t_dcdc > t_dcac) ? t_dcdc : t_dcac;
    int16_t t_xfmr_eff = (int16_t)(t_xfmr - FAN_XFMR_OFFSET_01C);
    return (t_xfmr_eff > t_semi) ? t_xfmr_eff : t_semi;
}

static uint16_t fan_temp_pct(int16_t t_eff, uint16_t base_pct)
{
    uint32_t span;
    if (t_eff <= FAN_TEMP_ON_01C) {
        return base_pct;
    }
    if (t_eff >= FAN_TEMP_FULL_01C) {
        return 100U;
    }
    span = (uint32_t)(FAN_TEMP_FULL_01C - FAN_TEMP_ON_01C);
    return clamp_pct((uint32_t)base_pct +
                     ((uint32_t)(t_eff - FAN_TEMP_ON_01C) * (100UL - (uint32_t)base_pct)) / span);
}

void fan_eval_step(fan_io_t *io)
{
    uint16_t mode;
    int16_t t_eff;
    uint16_t want_on = 0U;
    uint16_t allow_off = 0U;
    uint16_t target_pct = 10U;
    uint16_t eff_load;
    uint16_t p_temp;
    uint16_t p_load;
    uint16_t p_pv;
    uint16_t p_chg;

    io->use_stock        = 0U;
    io->skipped          = 0U;
    io->pwm_enable       = 0U;
    io->cmpa             = 1U;
    io->post_fault_event = 0U;

    mode = fan_mode_clamp(io->mode);
    if (mode == FAN_MODE_STD) {
        io->use_stock = 1U;
        return;
    }

    /* Exact match to stock fn_3E161A early return when *(0xE6B4) == 0x14 */
    if (io->sys_state == 0x14U) {
        io->skipped = 1U;
        return;
    }

    /* Open-NTC fail-safe (A-M2): stock fn_3E15D4 saturates open NTC to -35.0 C.
     * In BYP/TMP/ECO, fall back to stock STD if any temperature sensor <= -30.0 C. */
    if (mode != FAN_MODE_MAX &&
        (io->t_dcac_01c <= FAN_TEMP_OPEN_FAULT_01C ||
         io->t_dcdc_01c <= FAN_TEMP_OPEN_FAULT_01C ||
         io->t_xfmr_01c <= FAN_TEMP_OPEN_FAULT_01C)) {
        io->use_stock = 1U;
        return;
    }

    t_eff = fan_effective_temp_01c(io->t_dcac_01c, io->t_dcdc_01c, io->t_xfmr_01c);
    eff_load = io->is_bypass ? 0U : io->load_pct;

    if (mode == FAN_MODE_MAX) {
        want_on    = 1U;
        allow_off  = 0U;
        target_pct = 100U;
        io->fan_on  = 1U;
        io->on_cnt  = 0U;
        io->off_cnt = 0U;
    } else if (mode == FAN_MODE_TMP) {
        /* Pure thermal control (silent < 45 C, 100% by 68 C, stops <= 40 C) */
        want_on    = (t_eff >= FAN_TEMP_ON_01C) ? 1U : 0U;
        allow_off  = (t_eff <= FAN_TEMP_OFF_QUIET_01C) ? 1U : 0U;
        target_pct = fan_temp_pct(t_eff, 25U);
    } else if (mode == FAN_MODE_ECO) {
        /* Quiet Hybrid: ignore Bypass load, higher start thresholds, 60% power slope + thermal floor */
        if ((io->pv_active && io->pv_power_w >= 1500U) ||
            eff_load >= 30U ||
            io->chg_cur_01a >= 250U ||
            t_eff >= FAN_TEMP_ON_01C) {
            want_on = 1U;
        } else if (t_eff <= FAN_TEMP_OFF_QUIET_01C) {
            allow_off = 1U;
        }
        p_temp = fan_temp_pct(t_eff, 25U);
        p_load = clamp_pct(((uint32_t)eff_load * 6UL) / 10UL + 10UL);
        p_pv   = io->pv_active ? calc_ratio_pct(io->pv_power_w, io->pv_max_w, 6U, 10U) : 10U;
        p_chg  = calc_ratio_pct(io->chg_cur_01a, io->chg_max_01a, 6U, 10U);
        target_pct = p_temp;
        if (p_load > target_pct) { target_pct = p_load; }
        if (p_pv   > target_pct) { target_pct = p_pv;   }
        if (p_chg  > target_pct) { target_pct = p_chg;  }
    } else {
        /* FAN_MODE_BYP (Smart Bypass): stock curve, ignoring load_pct in Bypass */
        if ((io->pv_active && io->pv_power_w >= 500U) ||
            eff_load >= 10U ||
            io->chg_cur_01a >= 100U ||
            t_eff >= FAN_TEMP_ON_01C) {
            want_on = 1U;
        } else if (t_eff <= FAN_TEMP_OFF_BYP_01C) {
            allow_off = 1U;
        }
        p_temp = fan_temp_pct(t_eff, 30U);
        p_load = clamp_pct((uint32_t)eff_load + 10UL);
        p_pv   = io->pv_active ? calc_ratio_pct(io->pv_power_w, io->pv_max_w, 1U, 1U) : 10U;
        p_chg  = calc_ratio_pct(io->chg_cur_01a, io->chg_max_01a, 1U, 1U);
        target_pct = p_temp;
        if (p_load > target_pct) { target_pct = p_load; }
        if (p_pv   > target_pct) { target_pct = p_pv;   }
        if (p_chg  > target_pct) { target_pct = p_chg;  }
    }

    /* Stock ON/OFF hysteresis counters (non-MAX modes) */
    if (mode != FAN_MODE_MAX) {
        if (want_on) {
            io->on_cnt = (uint16_t)(io->on_cnt + 1U);
            if (io->on_cnt >= FAN_ON_TICKS) {
                io->on_cnt  = 0U;
                io->fan_on  = 1U;
                io->off_cnt = 0U;
            }
        } else if (allow_off) {
            io->off_cnt = (uint16_t)(io->off_cnt + 1U);
            if (io->off_cnt >= FAN_OFF_TICKS) {
                io->fan_on  = 0U;
                io->lpf_q16 = 0L;
                io->off_cnt = 0U;
            }
        }
    }

    /* Stock 1/32 IIR LPF in Q16.16 */
    {
        int32_t target_q16 = ((int32_t)target_pct) << 16;
        int32_t diff = target_q16 - io->lpf_q16;
        io->lpf_q16 += (diff >> 5);
    }

    /* PWM output computation (exact match to fn_3E161A 0x3E170C..0x3E1756) */
    if (io->fan_on || io->fan_fault) {
        io->pwm_enable = 1U;
        if (io->fan_fault) {
            io->cmpa = FAN_FAULT_CMPA;
        } else {
            int16_t lpf_hi = (int16_t)(io->lpf_q16 >> 16);
            uint32_t c;
            if (lpf_hi < 1) {
                lpf_hi = 1;
            }
            c = ((uint32_t)(uint16_t)lpf_hi * (uint32_t)FAN_EPWM_TBPRD) / 100UL;
            if (c < 1UL) {
                c = 1UL;
            } else if (c > (uint32_t)FAN_EPWM_TBPRD) {
                c = (uint32_t)FAN_EPWM_TBPRD;
            }
            io->cmpa = (uint16_t)c;
        }
    } else {
        io->pwm_enable = 0U;
        io->cmpa       = 1U;
        /* Match stock 0x3E1755: reset high word of LPF to 10% while OFF */
        io->lpf_q16    = ((int32_t)10L << 16) | (io->lpf_q16 & 0x0000FFFFL);
    }

    /* Stock tachometer Fault 21 state machine (exact match to 0x3E1757..0x3E1791) */
    if (io->fan_on) {
        if (!io->fan_fault) {
            if (!io->tach_ok) {
                io->tach_fail_cnt = (uint16_t)(io->tach_fail_cnt + 1U);
                if (io->tach_fail_cnt >= FAN_TACH_FAIL_TICKS) {
                    io->tach_fail_cnt    = 0U;
                    io->fan_fault        = 1U;
                    io->tach_rec_cnt     = 0U;
                    io->post_fault_event = 1U;
                }
            } else {
                io->tach_fail_cnt = 0U;
            }
        }
    } else {
        io->tach_fail_cnt = 0U;
    }

    if (io->fan_fault && io->tach_ok) {
        io->tach_rec_cnt = (uint16_t)(io->tach_rec_cnt + 1U);
        if (io->tach_rec_cnt > FAN_TACH_REC_TICKS) {
            io->fan_fault     = 0U;
            io->tach_rec_cnt  = 0U;
            io->tach_fail_cnt = 0U;
        }
    }
}

uint16_t fan_menu_step(uint16_t cur_val, int16_t delta)
{
    uint16_t v = fan_mode_clamp(cur_val);
    if (delta > 0) {
        return (v + 1U >= FAN_MODE_COUNT) ? 0U : (uint16_t)(v + 1U);
    }
    if (delta < 0) {
        return (v == 0U) ? (uint16_t)(FAN_MODE_COUNT - 1U) : (uint16_t)(v - 1U);
    }
    return v;
}
