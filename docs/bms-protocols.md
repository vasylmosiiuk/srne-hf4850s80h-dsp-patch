# RS485-2 BMS Stack: Pylontech ASCII & Native `9600 bps` JK BMS (`JKB`)

User and protocol reference for the autonomous RS485-2 (`SCIB`, `9600 8N1`) BMS subsystem added to **SRNE HF4850S80-H `V6.17`** (`src/bms_core.{h,c}`, `src/bms_c28x.c`).

- **Wiring & cable pinouts:** [`connectors-and-pinouts.md`](./connectors-and-pinouts.md) §3 (`RS485-2 / CAN` RJ45 Pin `7`/`8` ↔ JK BMS RS485 adapter / JK PB `RS485-1`)
- **Hook map & memory layout:** [`patch-architecture.md`](./patch-architecture.md)
- **Original `V6.17` ↔ `V6.66` consumer-symbol provenance:** [`v617-bms-port-design.md`](./v617-bms-port-design.md)

---

## 1. Quick Setup (LCD Menus `32` & `33` + JK BMS App)

1. **Wire the BMS cable** to the inverter's **`RS485-2 / CAN`** RJ45 jack (**Pin 7 = `RS485-A2`**, **Pin 8 = `RS485-B2`**, optional **Pin 2 = `GND`**; leave Pin 1 `+5 V` disconnected — see [`connectors-and-pinouts.md`](./connectors-and-pinouts.md) §3 for both **JK-B\* + official JK RS485 adapter** and **JK PB Series** wiring).
2. **Enable RS485-2 BMS on the inverter LCD:**
   - **Menu 32** (`0xE11D` bits `8:7` = `0x80`): select **`485`** / **`BMS`** (disables stock Modbus slave on `SCIB` and activates the polled BMS master).
   - **Menu 33** (`0xE21B`): select the BMS protocol:
     - **`9` (`JKB`)** — Native JK BMS RS485 Modbus V1.0 / V1.1 (**recommended for JK BMS** — works directly with non-inverter black **JK-B\*** models such as `JK-B1A24S15P` via the official **JK BMS RS485 adapter**, even when the BMS firmware has no `9600 bps` Pylontech protocol, as well as **JK PB** inverter BMS units; no external proxy needed).
     - **`2`**, **`3` (`PYL`)**, **`8`**, or **`11`** — Pylontech RS485 ASCII dialects (also compatible with Pylontech batteries and RS485 bridges).
3. **Configure JK BMS (for `Menu 33 = JKB`):**
   - **Non-inverter black JK-B\* series (e.g., `JK-B1A24S15P`, hardware-verified):**
     - Plug the official **JK BMS RS485 adapter** (4-pin JST-GH / `RS485` port on the BMS) and wire its **`A` (`D+`)** / **`B` (`D-`)** (and optionally **`GND`**) outputs to SRNE **`RS485-2` Pin 7 / Pin 8 (/ Pin 2)**.
     - In the JK BMS app, ensure **RS485 Protocol** is set to **`013`** (*JK BMS RS485 Modbus V1.0 / V1.1*, `9600 bps`) and **Device Address** = **`1`** (`Slave ID = 0x01`).
   - **Inverter-series JK PB BMS:**
     - Set DIP address to **`1`** (`SW1 = ON`, `SW2..4 = OFF`), configure `RS485-1` / `UART1` to **Protocol `013`** (`9600 8N1`), and wire SRNE `RS485-2` to JK PB `RS485-1`.
4. **Verify online status:**
   - The inverter LCD **BMS icon** (`0xE6B8` bit `7`) turns **solid** (blinking = BMS enabled in Menu 32, waiting for valid frames).
   - Battery SOC (`0x0100`) updates to the live BMS percentage within ~1.5 s.

---

## 2. Supported Protocols (`Menu 33` / Modbus `0xE21B`)

The `SCIB` UART runs polled at **`9600 8N1`** (`GPIO18/19` RX/TX, `GPIO27` half-duplex DE/RE) inside `Timer 1` (1 ms ISR, O(1), max 4 FIFO bytes/ms, zero new PIE interrupts). Polls issue every **`500 ms`** (`100` ticks @ 5 ms `task_comms`).

| `0xE21B` (Menu 33) | LCD Label | Framing | Poll Sequence (3-step round-robin, 500 ms per step) |
|---:|---|---|---|
| **`9`** | **`JKB`** | Binary Modbus RTU (`Slave 0x01`, FC `0x03`, CRC-16, `>= 6 ms` silence) | Step 0: `0x1290` (`qty=25`) → Step 1: `0x1004` (`qty=28`) → Step 2: `0x106C` (`qty=6`) |
| `3`, `11` | `PYL` *(extended)* | Pylontech ASCII (`~...<CR>`, `ADR=0x02`) | `CID2 = 0x61` (analog) → `0x62` (alarms) → `0x63` (CVL/CCL/mgmt) |
| `8` | `PYL` *(extended)* | Pylontech ASCII (`~...<CR>`, `ADR=0x12`) | `CID2 = 0x61` (analog) → `0x62` (alarms) → `0x63` (CVL/CCL/mgmt) |
| `0..2`, `4..7` | `PAC..PYL` *(standard)* | Pylontech ASCII (`~...<CR>`, `ADR=0x01/0x02`) | `0x42` (analog + 16/24-bit Ah SOC) → `0x44` (alarms) → `0x63` (`ADR=0x02` limits) |

---

## 3. Native JK BMS Modbus Protocol (`013` / `Menu 33 = JKB`)

All three polls use standard **Modbus RTU Read Holding Registers (`FC 0x03`)**, Slave ID **`0x01`**, big-endian 32-bit fields, verified by exact expected byte count and Modbus CRC-16 (`0xA001`).

### 3.1 Polled JK BMS Register Blocks

| Step | Start Reg | Qty | Expected Frame | Extracted Fields |
|---:|---|---:|---:|---|
| 0 (`TELEM`) | `0x1290` | `25` (`50 B`) | `55 B` | `0x1290` (`+0`) Pack Voltage (`mV` → `0.1 V`); `0x1298` (`+8`) Pack Current (`mA` signed → `0.1 A`); `0x12A0` (`+16`) 32-bit Protection Alarm bitmask; `0x12A6` (`+23`) SOC (`0..100 %`); `0x12C0` (`+48/+49`) Charge / Discharge MOSFET live state (`0/1`) |
| 1 (`CFG`) | `0x1004` | `28` (`56 B`) | `61 B` | `0x1004` (`+0`) `VolCellUV` (`mV`); `0x100C` (`+8`) `VolCellOV` (`mV`); `0x1018` (`+20`) `VolSOC100%` (`mV`); `0x1020` (`+28`) `VolCellRCV` (`mV`); `0x102C` (`+40`) `CurBatCOC` (`mA` → `0.1 A` CCL); `0x1038` (`+52`) `CurBatDcOC` (`mA` → `0.1 A` DCL) |
| 2 (`SWITCH`) | `0x106C` | `6` (`12 B`) | `17 B` | `0x106C` (`+0`) `CellCount` (`4..24`); `0x1070` (`+4`) `BatChargeEN` (`0/1`); `0x1074` (`+8`) `BatDisChargeEN` (`0/1`) |

### 3.2 CVL, DVL, CCL & Charge-Block Derivation (`jk_recompute_limits`)

- **Cell count (`cells`):** uses live `0x106C` (`4..24`); falls back to `unit_12v * 4` (`16S` for 48 V, `8S` for 24 V) until `SWITCH` arrives.
- **Per-cell CVL priority:**
  1. `VolCellRCV` (`0x1020`, JK V1.1 primary, validated `2500..4250 mV`), else
  2. `VolSOC100%` (`0x1018`, JK V1.0 fallback, validated `2500..4250 mV`), else
  3. `VolCellOV - 100 mV` (`0x100C`, validated `2600..4350 mV`).
- **OVP safety margin:** `cell_cvl_mv` is always capped at **`<= VolCellOV - 50 mV`** so the inverter never commands a charge voltage right on top of cell OVP.
- **Pack CVL / DVL:** `cvl_mv = cell_cvl_mv * cells`, `dvl_mv = (VolCellUV + 100 mV) * cells`.
- **Alarm filtering (`0x12A0`):**
  - Real protection mask `0x0033FFFF` intentionally ignores informational bits `BIT18` (`GPSDisconnected`) and `BIT19` (`ModifyPWD`).
  - **Charge-blocking alarms (`0x000103F0`):** Cell OVP (`4`), Pack OVP (`5`), Charge OCP (`6`), Charge SCP (`7`), Charge OTP (`8`), Charge UTP (`9`), Charge MOS fault (`16`).
- **Charge / Discharge gating:** if `BatChargeEN == 0`, `Charge MOS == 0`, or any charge-blocking alarm is active, `CHG_ENABLE` is cleared and **`CCL` is forced to `0.0 A`** (`0xE20A = 0`).

---

## 4. Safe Inverter Integration & Failsafe Behavior

| Target (`V6.17` RAM) | Behavior |
|---|---|
| `SOC` (`0x0100` / `0xE5F6`) | Updated from live BMS SOC (`0..100 %`) |
| `CVL` (`0xE007..0xE009`) | Quantized **downward (floor)** per 12 V unit (`unit_12v = 4` on 48 V) and clamped safely between `0xE00C` (UV warn) and `0xE005` (OV disconnect); applied in **RAM only** (zero 24C64 EEPROM writes) |
| `CCL` (`0xE20A`) | Quantized **downward (floor)** to `0.5 A` steps (`BMS_CCL_STEP_0P1A = 5`), capped to inverter rated max (`0xE6D2`), forced to `0` when `CHG_ENABLE == 0`; wakes charger task `4` on change |
| Low-SOC faults (`0xE6A9` bits `15:13`) | Atomic bit update with **5-frame debounce** (~7.5 s): `<= 10 %` → Fault 30 (clears `>= 11 %`), `<= 5 %` → Fault 31 (clears `>= 11 %`), `== 0 %` → Fault 32 (clears `>= 3 %`) |
| BMS alarms (`0xE6AB`) | Populated from Pylontech `0x62`/`0x44` or masked JK `0x12A0` |
| LCD BMS icon (`0xE6B8` bit `7`) | Atomic bit update: `1` = solid online, `0` = offline / blinking |

### Zero-EEPROM Snapshot & 10-Second Timeout Restore
- Before applying the first BMS CVL/CCL override, the patch snapshots the user's original RAM values of `0xE007`, `0xE008`, `0xE009`, and `0xE20A`.
- If no valid SOC or limits frame arrives for **`10.0 s`** (`2000` ticks @ 5 ms) — or if Menu 32 is disabled — `bms_restore_fallback()` immediately clears `0xE6B8` bit `7`, clears `0xE6A9` bits `15:13` and `0xE6AB`, restores the saved user battery settings in RAM, and reloads charger task `4`.
