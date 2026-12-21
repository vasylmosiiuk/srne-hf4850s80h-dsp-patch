# Selectable Cooling Fan Algorithms (`Menu 43`, `0xE215`)

User and technical reference for the 5-mode cooling fan controller added to **SRNE HF4850S80-H `V6.17`** (`src/fan_core.{h,c}`, Hook 10 at `0x3E1964`).

- **Hook map & EEPROM descriptor:** [`patch-architecture.md`](./patch-architecture.md) §3
- **Open-NTC `-35.0 °C` hardware quirk:** [`hardware-quirks-and-transcripts.md`](./hardware-quirks-and-transcripts.md) §3.2

---

## 1. Why Custom Fan Modes?

In stock `V6.17` (`fn_3E161A`), the inverter computes fan PWM from AC load percentage (`0xE547`) **even in AC Grid Bypass mode** (`0xE6B5 == 0`), where pass-through current flows through the AC transfer relays rather than the DC-AC IGBT bridge. As a result, a boiling kettle or heater on grid bypass spins the fans up loudly even while the heatsinks are cool.

The patch adds **Menu 43** (`0xE215`) with five selectable algorithms while reusing stock `EPWM7` (`20 kHz`, `TBPRD = 2250`), stock `1/32` Q16.16 IIR smoothing (`0xE55E:0xE55F`), stock ON/OFF debounce counters (`10` / `50` ticks), and stock **Fault 21** tachometer supervision.

---

## 2. Fan Operating Modes (`Menu 43` / Modbus `0xE215`)

| `0xE215` | LCD Label | Turn-ON Conditions (`10` ticks) | Turn-OFF Condition (`50` ticks) | Speed Curve (`target_pct`) | Recommended Use |
|---:|---|---|---|---|---|
| **`0`** | **`STD`** | Stock `V6.17` `fn_3E161A()` verbatim | Stock `V6.17` | Stock `V6.17` | Factory baseline / troubleshooting |
| **`1`** | **`BYP`** | Bypass load ignored (`eff_load = 0` when bypassed); starts if `eff_load >= 10 %`, `PV >= 500 W`, `I_chg >= 10.0 A`, or `T_eff >= 45.0 °C` | All ON triggers clear and `T_eff <= 42.0 °C` | `max(T_curve(30%..100%), eff_load + 10%, PV/PV_max + 10%, I_chg/I_max + 10%)` | **Best daily default** — quiet on grid bypass, full factory cooling during battery/solar/charging |
| **`2`** | **`TMP`** | Pure thermal: `T_eff >= 45.0 °C` | `T_eff <= 40.0 °C` | Linear thermal ramp: `25 %` at `45.0 °C` → `100 %` at `68.0 °C` (`70..93 °C` transformer) | Silent operation in cool rooms; reacts strictly to actual heatsink/transformer temperature |
| **`3`** | **`ECO`** | Bypass load ignored; starts if `eff_load >= 30 %`, `PV >= 1500 W`, `I_chg >= 25.0 A`, or `T_eff >= 45.0 °C` | All ON triggers clear and `T_eff <= 40.0 °C` | `max(T_curve(25%..100%), 0.6 × load/PV/chg ratio + 10%)` | Quiet hybrid curve for moderate loads with thermal safety floor |
| **`4`** | **`MAX`** | Immediate continuous ON | Never | Constant **`100 %`** (`CMPA = 2250`) | Diagnostics, high-ambient enclosures, or burn-in testing |

---

## 3. Effective Temperature & Thermal Curve (`T_eff`)

All three inverter NTC sensors are monitored continuously (`0.1 °C` resolution):

```text
T_semi     = max(T_DC-AC [0xE127], T_DC-DC [0xE128])
T_xfmr_eff = T_xfmr [0xE129] - 25.0 °C
T_eff      = max(T_semi, T_xfmr_eff)
```

- **Semiconductor heatsinks (`T_DC-AC`, `T_DC-DC`):** turn ON at **`45.0 °C`**, reach **`100 %`** linearly by **`68.0 °C`** (safely below factory `70 °C` / `75 °C` power derating and `80 °C` over-temperature trips), turn OFF at `<= 42.0 °C` (`BYP`) or `<= 40.0 °C` (`TMP`/`ECO`).
- **Transformer (`T_xfmr`):** the `25.0 °C` offset maps `70.0..93.0 °C` transformer temperatures onto the exact same `45.0..68.0 °C` curve (`100 %` by `93.0 °C`, well below the `95 °C` thermal limit).

---

## 4. Safety & Factory Fail-Safes Preserved

1. **Open-NTC fail-safe (`<= -30.0 °C`):** In `V6.17`, an unplugged or broken heatsink NTC (`fn_3E15D4`) saturates to **`-35.0 °C`** (`-350`). If **any** of `T_DC-AC`, `T_DC-DC`, or `T_xfmr` reads `<= -30.0 °C` while in `BYP`, `TMP`, or `ECO`, `fan_eval_step()` immediately falls back to **`STD`** (`fn_3E161A()` verbatim) so a dead sensor can never silence the fans under load.
2. **Tachometer Fault 21 (`0xE6A9` bit `4`):** Preserved verbatim — `10` consecutive ticks without tachometer pulses (`0xE07B` bit `4 == 0`) while `fan_on == 1` latches Fault 21, posts system event `(1, 1)`, and forces `EPWM7` to `40 %` duty (`CMPA = 900`); recovers after `> 25` good tach ticks.
3. **System state `0x14` passthrough:** Matches stock `fn_3E161A()` early return when `*(0xE6B4) == 0x14` (no hardware write).
4. **Stock `0x7FFF` EEPROM sentinel normalization:** Unprogrammed factory EEPROM holds `0x7FFF` → clamped to sentinel `5` → normalized to `0` (`STD`) on first boot tick.
5. **Seamless mode switching:** Because `fan_core.c` shares the exact stock RAM state variables (`lpf_q16`, `on_cnt`, `off_cnt`, `fan_on`, `tach_fail_cnt`, `tach_rec_cnt`) with `fn_3E161A()`, switching modes via LCD Menu 43 or Modbus `0xE215` is glitch-free with zero fan surge or drop-out.
