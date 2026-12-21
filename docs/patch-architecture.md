# SRNE HF4850S80-H `V6.17` Patch Architecture & Hook Map

This document summarizes the **implemented and hardware-verified** `V6.17` DSP patch built by [`tools/patch_v617.py`](../tools/patch_v617.py) from [`src/`](../src/). It supersedes the earlier 3-hook Pylontech-only design notes in [`v617-bms-port-design.md`](./v617-bms-port-design.md), which remain useful for the original `V6.17` ↔ `V6.66` consumer-symbol provenance.

---

## 1. Memory & ABI Invariants

| Property | Value |
|---|---|
| Target MCU | TI `TMS320F28069` (`90 MHz` C28x, `LOSPCP = 3` → `LSPCLK = 15 MHz`) |
| Compiler / ABI | TI C2000 CGT `cl2000 -v28 -ml -mt --abi=coffabi -O2` (pure integer, **zero FPU instructions**) |
| Flash Cave Allocation | `0x3E7000..0x3E8FFF` (`8,192` words / `16 KiB` reserved inside erased `0x3E6F7E..0x3F3FF7`) |
| Current Flash Usage | `5,318` words (`10,636 B`), `2,874` words free |
| Entry Trampoline Table | `0x3E7000..0x3E7013` (`10 × 2`-word `LB` instructions in `src/bms_entry.asm`) |
| SARAM Allocation (`.bss`, `NOINIT`) | `0x00E800..0x00E9FF` (`512` words reserved; `V6.17` RAM ends at `0xE794`) |
| Current RAM Usage | `320` words (`640 B`) — `g_bms` + `g_relay` explicitly zeroed in `bms_scib_init()` on every boot |
| Untouched Subsystems | `CLA1`, `ePWM`, `ADCINT1`, `GPIO8`, `.ramfuncs`, PIE vector table, Sector A bootloader (`0x3F4000..0x3F7FFF`) |

---

## 2. Entry Table (`0x3E7000..0x3E7013`)

| Entry Address | Target Function | Purpose |
|---|---|---|
| `0x3E7000` | `bms_scib_init` | Initializes `g_bms` & `g_relay` RAM, configures `SCIB` (`9600 8N1`, polled FIFOs, `GPIO18/19/27`) |
| `0x3E7002` | `bms_timer1_hook` | Calls stock `fn_3DC093()`, ticks `relay_1ms_tick()` and `bms_scib_1ms_tick()` (O(1), <= 4 FIFO bytes/ms) |
| `0x3E7004` | `bms_comms_hook` | Normalizes boot sentinels (`0xE215`/`0xE217`/`0xE218`), runs BMS state machine when Menu 32 == RS485 BMS, else falls through to stock `fn_3DAC6B()` |
| `0x3E7006` | `bms_menu_save_hook` | Handles LCD save + 24C64 EEPROM write for Menus `32`, `33`, `39..43`; forwards `0..38` to `fn_3DC348()` |
| `0x3E7008` | `bms_menu_draw_hook` | Renders LCD strings/units for Menu `33` (`JKB`), Menus `39..42` (relay), and Menu `43` (fan) |
| `0x3E700A` | `relay_eval_hook` | Evaluates 8-mode dry-contact relay, updates `0xE07F` bit 6 atomically, mirrors live state into `0xE218` |
| `0x3E700C` | `relay_menu_read_hook` | Returns clamped display values for Menus `39..43`; forwards `0..38` to `fn_3DC116()` |
| `0x3E700E` | `relay_menu_step_hook` | Applies per-mode UP/DOWN bounds and step sizes for Menus `39..43`; forwards `0..38` to `fn_3DBC26()` |
| `0x3E7010` | `modbus_persist_hook` | Intercepts Modbus FC `0x06` persistence to skip 24C64 EEPROM writes for volatile `0xE218` |
| `0x3E7012` | `fan_eval_hook` | Evaluates fan modes `0..4` (`STD`/`BYP`/`TMP`/`ECO`/`MAX`), invoking stock `fn_3E161A()` for `STD` or open-NTC fail-safe |

---

## 3. All 27 In-Place Binary Sites Verified by `tools/patch_v617.py`

### 3.1 Code Trampolines (14 sites)
- **Hooks 1a/1b (`0x3DA3C6`, `0x3DA3CE`):** Bind `SCIB` channel `0xDBC0` port ID = `1` and init callback = `0x3E7000`.
- **Hook 2 (`0x3E100A`):** `Timer 1` 1 ms ISR → `0x3E7002`.
- **Hook 3 (`0x3DADF7`):** `task_comms` `SCIB` poll → `0x3E7004`.
- **Hook 4 (`0x3DBD3D`):** LCD menu save (`FUN_003dbd4e`) → `0x3E7006`.
- **Hook 5 (`0x3DD3AE`):** LCD menu draw (`fn_3DD39B`) → `0x3E7008`.
- **Hook 6 (`0x3DCCCD`):** Replace stock dry-contact comparator in `battery_charger_fsm` with `LCR 0x3E700A` + epilogue.
- **Hooks 7a/7b/7c (`0x3DBD07`, `0x3DBD98`, `0x3DBDB9`):** All 3 callers of `fn_3DC116` (menu value read) → `0x3E700C`.
- **Hooks 8a/8b (`0x3DBDA1`, `0x3DBDC1`):** Both callers of `fn_3DBC26` (menu UP/DOWN step) → `0x3E700E`.
- **Hook 9 (`0x3DA175`):** Modbus FC `0x06` EEPROM persist (`fn_3DA171`) → `0x3E7010`.
- **Hook 10 (`0x3E1964`):** `power_stage_telemetry_sync` call to `fn_3E161A` → `0x3E7012`.

### 3.2 LCD Menu Navigation & Visibility (7 sites)
- **Nav 1..5 (`0x3DBBE3`, `0x3DBBEA`, `0x3DBBED`, `0x3DBC1A`, `0x3DBC1D`):** Extend menu table ceiling in `fn_3DBBDB` from `39` (`00..38`) to `44` (`00..43`) with wrap-around.
- **Menu bitmask (`0x3E5AAC`):** `0x0078` → `0x0FFB` (enables Menus `32`, `33`, `39..43`).
- **Menu 33 count (`0x3E5959`):** `0x0001` → `0x000A` (`10` options: `0..8` `PAC..PYL`, `9` = `JKB`).

### 3.3 Modbus / EEPROM Parameter Descriptors (`0x3E571E..0x3E5735`, 6 sites)
In `V6.17`, `table_desc_e200` at `0x3E56CA` stores 4-word descriptors `(is_unsigned, min, max, default)` used by both boot EEPROM validation and Modbus FC `0x06` validation (`fn_3DFC97`):

| Register | Flash Addr | Patched Descriptor `(unsigned, min, max, default)` | Notes |
|---|---|---|---|
| `0xE215` | `0x3E571E` | `(1, 0, 5, 0)` | Fan mode `0..4`; stock EEPROM `0x7FFF` clamps to sentinel `5`, normalized to `0` (`STD`) at boot |
| `0xE216` | `0x3E5722` | `(1, 0, 0x3C3C, 0x030F)` | Packed `(t_on_s << 8) | t_off_s`, clamped `0..60 s` per byte (stock `0x0014` → `0s / 20s`) |
| `0xE217` | `0x3E5726` | `(1, 0, 8, 0)` | Relay mode `0..7`; sentinel `8` normalized to `0` (`STD`) at boot |
| `0xE218` | `0x3E572A` | `(1, 0, 1, 0)` | Unsigned `0..1` volatile remote command (RAM-only via Hook 9; cleared at boot; bits `8..9` carry live status) |
| `0xE219` | `0x3E572E` | `(1, 0, 9999, 150)` | Relay ON threshold / sub-mode |
| `0xE21A` | `0x3E5732` | `(1, 0, 9999, 110)` | Relay OFF threshold |

---

## 4. Safety Mechanisms & Edge Cases Covered

1. **Boot Fail-Safe Normalization:** `bms_scib_init()` explicitly re-initializes `g_bms` and `g_relay` on every cold, warm, or WDT reset. `bms_comms_hook()` runs sentinel normalization unconditionally on the first tick (before `0xE69D` enables power-stage loops): clears `0xE218`, maps out-of-range `0xE215`/`0xE217` to `0` (`STD`), and clamps `0xE216` delay bytes to `<= 60 s`.
2. **Per-Mode Relay Threshold Lower & Upper Bounds:** `relay_thresholds_valid()` enforces both lower and upper bounds (`CUR: 10..300`, `PWR: 100..5500`, `SOC: 5..100`, `PV: 100..6000`, `TMP: 10..900`) so leftover `GRD`/`MAN` values (`0..2`) after a Modbus/MQTT mode change always fail-safe OFF until valid thresholds are written.
3. **Open-NTC Fan Fail-Safe:** In `V6.17`, an open heatsink NTC saturates to `-35.0 °C` (`-350`). If `T_DC-DC <= -30.0 °C` or `T_DC-AC <= -30.0 °C`, `fan_eval_step()` sets `use_stock = 1` in `BYP`/`TMP`/`ECO` modes so `fan_eval_hook()` executes stock `fn_3E161A()` verbatim.
4. **Atomic Bit Updates on ISR-Shared Status Words:** Updates to `0xE6A9` (bits `15:13`), `0xE6B8` (bit `7`), and `0xE07F` (bit `6`) disable interrupts briefly around the read-modify-write and emit zero writes when unchanged.
5. **10-Second BMS Failsafe:** If no valid SOC or limits frame arrives within `10.0 s` (`2000` ticks @ 5 ms), the patch clears `0xE6B8` bit 7 (blinking LCD BMS icon), clears BMS low-SOC bits (`0xE6A9 & 0xE000`), restores the pre-BMS user RAM snapshot (`0xE20A`, `0xE007..0xE009`), and wakes charger task `4`.
