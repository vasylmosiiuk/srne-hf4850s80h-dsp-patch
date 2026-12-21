# Programmable 8-Mode Dry-Contact Relay (`Menus 39..42`, `0xE216..0xE21A`)

User and technical reference for the custom dry-contact relay controller added to **SRNE HF4850S80-H `V6.17`** (`src/relay_core.{h,c}`, Hook 6 at `0x3DCCCD`).

- **Physical terminal (`NC` / `N` / `NO`) & contact ratings:** [`connectors-and-pinouts.md`](./connectors-and-pinouts.md) §4 (`125/230 VAC 1 A`, `30 VDC 1 A`)
- **Hook map & EEPROM descriptors:** [`patch-architecture.md`](./patch-architecture.md) §3

---

## 1. Operating Modes (`Menu 39` / Modbus `0xE217`)

The patch replaces the stock battery-voltage-only dry-contact comparator with 8 selectable modes while keeping mode `0` (`STD`) bit-exact with factory `V6.17`:

| `0xE217` | LCD Label | Trigger Variable (`V6.17` Source) | Threshold Unit | Valid Range (`th_on` / `th_off`) | Default (`th_on` / `th_off`) |
|---:|---|---|---|---|---|
| `0` | `STD` | Stock battery voltage (`0xE5CC`, Menus `04`/`05`, 60-tick integrator) | — | — *(factory)* | Factory behavior |
| `1` | `CUR` | AC load current (`0x0219`) | `0.1 A` | `10..300` (`1.0..30.0 A`) | `150` / `110` (`15.0` / `11.0 A`) |
| `2` | `PWR` | AC load active power (`0x021B`) | `1 W` | `100..5500 W` | `3000` / `2200 W` |
| `3` | `SOC` | Battery State of Charge (`0x0100`) | `1 %` | `5..100 %` | `80` / `60 %` |
| `4` | `PV` | PV charging power (`0x0109`) | `1 W` | `100..6000 W` | `1000` / `500 W` |
| `5` | `GRD` | AC grid voltage (`0x0213 >= 100.0 V`) | sub-mode (`th_on`) | `0 = LOS` (grid loss), `1 = OK` (grid present) | `0` (`LOS`) |
| `6` | `MAN` | Manual / Network remote | sub-mode (`th_on`) | `0 = OFF`, `1 = ON`, `2 = REM` (`0xE218` bit `0`) | `0` (`OFF`) |
| `7` | `TMP` | Max heatsink NTC `max(T_DC-AC, T_DC-DC)` (`0xE127`, `0xE128`) | `0.1 °C` | `10..900` (`1.0..90.0 °C`) | `500` / `420` (`50.0` / `42.0 °C`) |

> **Switching modes on the LCD (`Menu 39`)** automatically initializes clean, mode-appropriate default values into `0xE219` (`th_on`) and `0xE21A` (`th_off`) and persists all three registers to EEPROM.
> **Switching modes over Modbus (`0xE217`)** requires writing valid thresholds to `0xE219`/`0xE21A` for the new mode; until they are inside the mode's valid range, the relay stays fail-safe **OFF**.

---

## 2. Dual-Direction Hysteresis (`CUR`, `PWR`, `SOC`, `PV`, `TMP`)

The comparator automatically infers trigger polarity from the relationship between `th_on` (`0xE219`) and `th_off` (`0xE21A`):

- **High-trigger (`th_on >= th_off`):**
  - Turns **ON** when `value >= th_on` (for `T_on` seconds).
  - Turns **OFF** when `value <= th_off` (or `< th_off` if `th_on == th_off`) (for `T_off` seconds).
  - *Examples:* dump excess solar to a water heater when `SOC >= 85 %` and stop at `<= 75 %`; shed a non-critical load when `PWR >= 3500 W` and restore at `<= 2500 W`; drive an external cabinet fan when `TMP >= 50.0 °C` and stop at `<= 42.0 °C`.
- **Low-trigger (`th_on < th_off`):**
  - Turns **ON** when `value <= th_on` (for `T_on` seconds).
  - Turns **OFF** when `value >= th_off` (for `T_off` seconds).
  - *Examples:* auto-start a backup generator when `SOC <= 20 %` and stop at `>= 80 %`; energize a battery cabinet heater when `TMP <= 5.0 °C` and stop at `>= 10.0 °C`.

---

## 3. Debounce Delays (`Menu 42`, `0xE216`)

Modbus register **`0xE216`** packs two independent 1-second-resolution debounce timers (`0..60 s` each):

```text
0xE216 = (T_on_s << 8) | T_off_s
Default = 0x030F  ->  T_on = 3 s, T_off = 15 s
```

- **LCD Menu 42** edits **`T_off`** (`0..60 s` in `5 s` steps) while preserving whatever `T_on` was configured via Modbus.
- **`T_on` and `T_off`** can both be set with `1 s` precision via Modbus FC `0x06` to `0xE216`.
- Debounce applies to `CUR`, `PWR`, `SOC`, `PV`, `GRD`, and `TMP` modes. Changing mode resets the debounce countdown. `MAN` mode acts immediately without debounce.
- While a transition is counting down, **`0xE218` bit `9` (`PENDING`)** reads `1`.

---

## 4. Volatile Remote Control & Live Status (`0xE218`, Zero EEPROM Wear)

In **`MAN` → `REM`** mode (`0xE217 = 6`, `0xE219 = 2`), the relay is driven over Modbus/MQTT by writing `0` or `1` to **`0xE218`**:

| Bit(s) of `0xE218` | Access | Meaning |
|---:|---|---|
| Bit `0` (`0x0001`) | R/W | Remote command (`0 = OFF`, `1 = ON`) — active only when `mode == MAN` and `th_on == REM` |
| Bit `8` (`0x0100`) | R/O | Live physical dry-contact state (mirrors `0xE07F` bit `6`) across **all** modes |
| Bit `9` (`0x0200`) | R/O | `1` while a `T_on` or `T_off` debounce timer is actively counting down |

- **Zero EEPROM wear:** Hook 9 (`modbus_persist_hook` at `0x3DA175`) skips 24C64 EEPROM writes for `0xE218`, so Home Assistant / automation scripts can toggle it indefinitely without wearing out EEPROM.
- **Fail-safe boot:** `0xE218` is explicitly cleared to `0` (`OFF`) on every cold boot, warm reset, or watchdog reset.

---

## 5. LCD Menus (`39..42`) & Modbus Register Summary

| LCD Menu | Modbus Reg | Step (LCD) | Displayed Values / Units |
|---:|---|---|---|
| **`39`** | `0xE217` | `1` (wrap) | `STD`, `CUR`, `PWR`, `SOC`, `PV`, `GRD`, `MAN`, `TMP` |
| **`40`** | `0xE219` | `CUR`: `0.5 A`, `PWR`/`PV`: `0.10 kW`, `SOC`: `5 %`, `TMP`: `1.0 °C`, `GRD`/`MAN`: `1` | ON threshold or `LOS`/`OK` (`GRD`), `OFF`/`ON`/`REM` (`MAN`), `---` (`STD`) |
| **`41`** | `0xE21A` | Same as Menu 40 | OFF threshold, or `---` (`STD`/`GRD`/`MAN`) |
| **`42`** | `0xE216` (lo) | `5 s` (`0..60 s`) | `T_off` delay in seconds |
| *(Modbus only)* | `0xE218` | `0` / `1` | Volatile remote command (bit `0`) + live state (bit `8`) + pending (bit `9`) |

---

## 6. Fail-Safe Protections

1. **Out-of-bounds threshold guard:** `relay_thresholds_valid()` enforces both lower and upper bounds (`CUR: 10..300`, `PWR: 100..5500`, `SOC: 5..100`, `PV: 100..6000`, `TMP: 10..900`). If a remote client changes `0xE217` without updating `0xE219`/`0xE21A` (for example leaving `GRD`/`MAN` values `0..2`), the relay stays safely **OFF**.
2. **Stock `0x7FFF` EEPROM sentinel handling:** Unprogrammed factory `V6.17` EEPROM cells hold `0x7FFF`; `table_desc_e200` clamps `0xE217` to sentinel `8`, which `bms_comms_hook()` normalizes to `0` (`STD`) on the first tick before power-stage startup.
3. **Atomic output updates:** Updates to `0xE07F` bit `6` disable interrupts around the read-modify-write so ISR-driven bits in the same word are never clobbered.
