# SRNE HF4850S80-H `V6.17` — RS485-2 (`SCIB`) Pylontech BMS Port Specification

> **Status:** Foundational design specification for the initial Pylontech BMS port (assembly-verified against `V6.17` and `V6.66`). For the **final implemented and hardware-verified patch** — which adds native JK BMS Modbus (`JKB`), 8-mode programmable dry-contact relay (`Menus 39..42`), and 5-mode cooling fan control (`Menu 43`) — see [`patch-architecture.md`](./patch-architecture.md).
> **Target Binary:** `HF4850S80H_56KW_20220825_2141_V6.17.bin` (`229,376` bytes / `114,688` 16-bit words, Flash `0x3D8000..0x3F3FFF`).
> **Goal:** Add autonomous RS485-2 (`SCIB`, `9600 8N1`) Pylontech ASCII BMS support (`V6.66` protocols `2`, `3`, `8`, `11`) to the factory `V6.17` (`56KW`) DSP firmware **without touching `CLA1`, `ePWM`, `GPIO8`, `ADCINT1`, `.ramfuncs`, or PIE interrupt vectors**.

---

## 1. Why Port into `V6.17` Instead of Flashing `V6.66`

As documented in [`version-changes.md`](./version-changes.md), cross-flashing `V6.66` onto a factory `V6.17` unit carries medium-high hardware risk:
- `V6.66` unconditionally remaps `GPIO8` from a non-pulled input (`V6.17`) to `EPWM5A` (`40 kHz` PWM) at boot.
- `V6.66` changes the main bridge switching law from grid-locked variable period (`16–30 kHz`) to a fixed `20 kHz` carrier and replaces the `CLA1` co-processor program (`0.38` similarity).
- `V6.66` raises internal regulator power ceilings (`5000 → 6000`), hardcodes PI gains, and auto-engages mix-load (`uRam0000f750 bit 7`).

By contrast, `V6.17` **already contains the entire BMS-consumer skeleton and `SCIB` RS485-2 hardware wiring** — it lacks only the `SCIB` UART initializer and the Pylontech polling/parser state machine.

---

## 2. Verified `V6.17` Resources & Pre-Existing BMS Skeleton

### 2.1 Memory Budget (`TMS320F28069`)

| Region | Address Range (Words) | Size | Status in `V6.17` | Allocation for Patch |
|---|---|---:|---|---|
| **Application Flash** | `0x3E6F7E..0x3F3FFF` | `53,378 w` (`106.7 KiB`) | Erased (`0xFFFF`) | **`0x3E7000..0x3E8FFF`** (`8,192 w` / `16 KiB` reserved; expected code `< 2,500 w`) |
| **SARAM (L6/L7/L8)** | `0x00E800..0x00FFFF` | `6,144 w` (`12.3 KiB`) | Unreferenced by `V6.17` (`V6.17` ends at `0xE794`) | **`0x00E800..0x00E9FF`** (`512 w` / `1 KiB` for BMS state + RX/TX buffers) |
| **`SCIB` Context** | `0x00DBC0..0x00DCBF` | `256 w` | Already allocated & serviced by `fn_3DADD6` | Reused for `SCIB` channel handle |

### 2.2 Existing `SCIB` (RS485-2) Hardware Plumbing in `V6.17`

| Element | Verified `V6.17` Location | Details |
|---|---|---|
| Peripheral base | `0x7750..0x775F` | `SCIB` (`PCLKCR0.SCIBENCLK` already enabled; `func_0x0000ae8f(0x7750)` already called at init) |
| UART RX/TX pins | `fn_3DA2B7(1)` (`0x3DA2B7`) | `GPAMUX2.L = 0xA0` → **`GPIO18` (`SCITXDB`)** and **`GPIO19` (`SCIRXDB`)**; clears pull-ups on `GPIO18/19/27` |
| RS485-2 DE/RE pin | `fn_3DA2A8` (`0x3DA2A8`) | **`GPIO27`** (`GPASET.H` `0x6FC3` / `GPACLEAR.H` `0x6FC5`, bit `0x0800`: `1` = TX, `0` = RX) |
| External RJ45 port | Inverter `RS485-2` jack | Pin 7 = `RS485-A2`, Pin 8 = `RS485-B2`, Pin 2 = `GND` (Pin 1 `+5V` unused) |
| Why inactive in stock `V6.17` | `fn_3DA3AE` (`0x3DA3C6..0x3DA3D3`) | Sets `uRam0000dbc6 = 3` (instead of `1`) and binds `pcRam0000dbc4 = fn_3DA2F0` (which hardcodes `0x7050` `SCIA` instead of `0x7750` `SCIB`) |

### 2.3 Existing BMS Consumers & Fixed Symbols in `V6.17`

Every downstream inverter subsystem in `V6.17` already reads the standard BMS registers and status flags:

| Role | `V6.17` Address / Symbol | `V6.66` Equivalent | Confirmed Behavior in `V6.17` |
|---|---|---|---|
| Modbus RAM base ptr | `lRam0000da8a` → `0xDCC0` | `lRam0000e548` → `0xE780` | Backing store for all Modbus register groups |
| System options ptr (`0xE11D`) | `puRam0000da88` = `da8a + 0x109` | `puRam0000e54a` = `e548 + 0x109` | Bits `7..8` (`& 0x180`): `0x00` = Off, **`0x80` = RS485-2 BMS**, `0x100` = CAN BMS (LCD Menu 32 `case 0x20` in `fn_3DC116`) |
| BMS protocol reg (`0xE21B`) | `*(da8a + 0x139)` | `*(e548 + 0x134)` (`0xE216`) | Read by LCD Menu 33 (`case 0x21` in `fn_3DC116`) |
| Battery SOC (`0..100%`) | `iRam0000e5f6` | `iRam0000f6f2` | `fn_3DD1D2` stops overwriting `e5f6` with voltage-estimated SOC when `(*puRam0000da88 & 0x180) != 0`; feeds LCD 4-bar gauge (`fn_3E0DB9`) and Modbus `0x0100` (`da8a + 0x40` in `fn_3DD9B6`) |
| BMS online flag | `uRam0000e6b8` bit 7 (`0x0080`) | `uRam0000f750` bit 11 (`0x0800`) | Checked by `fn_3E0DB9`: when `(*da88 & 0x180) != 0`, bit 7 = `0` blinks the Lithium icon (BMS offline); bit 7 = `1` holds it solid (BMS online). Verified unused by any other function in `V6.17` |
| Low-SOC protection flags | `uRam0000e6a9` bits `13..15` (`0x2000` / `0x4000` / `0x8000`) | `uRam0000f745` bits `13..15` | `fn_3DD1D2` preserves bits `13..15` when `(*da88 & 0x180) != 0`. Consumed by `fn_3D9AB1` (faults), `fn_3D9C11` (SBU transfer), `fn_3D91A1` (inverter stop), `fn_3DC981` (charger), `fn_3DD865` |
| BMS alarm word | `uRam0000e6ab` | `uRam0000f747` | Checked by `fn_3DBFC3` (`iRam0000e6ab == 0`) |
| Max charge current (`0xE20A`) | `*(da8a + 0x128)` | `*(e548 + 0x128)` | Dynamic Charge Current Limit (`CCL`) target (`0.1 A` units) |
| Charge voltages (`0xE007..0xE009`) | `*(da8a + 0xCD..0xCF)` | `*(e548 + 0xCD..0xCF)` | Dynamic Charge Voltage Limit (`CVL`) target (Equalize/Boost/Float) |
| Wake Charger task | `fn_3E38D4(4)` | `fn_3E618B(4)` | Posts RTOS event to Battery/Charger task (`fn_3DD261`) after updating limits |
| EEPROM write word | `fn_3DFA88(uint16_t reg)` | `fn_3E16A5(uint16_t reg)` | Persists a Modbus register to external 24C64 EEPROM (use only for user config changes, **never** on periodic BMS limit updates) |

> **EEPROM Wear Protection Improvement vs `V6.66`:** `V6.66:fn_3E2206` calls `fn_3E16A5(0xE20A)` and `fn_3E16F8(..., 0xE007)` whenever dynamic BMS limits change, risking 24C64 EEPROM wear during frequent CVL/CCL throttling. The `V6.17` patch updates the RAM mirror registers (`0xE20A`, `0xE007..0xE009`) and invokes `fn_3E38D4(4)` **in RAM only**, preserving the user's EEPROM fallback settings intact upon reboot or BMS timeout.

---

## 3. Zero-ISR `SCIB` Architecture & Surgical Hook Map

### 3.1 Why No New PIE Interrupts Are Needed

`TMS320F28069` `SCIB` includes a **4-byte hardware RX FIFO** (`SCIFFRX` @ `0x775B`) and a **4-byte hardware TX FIFO** (`SCIFFTX` @ `0x775A`):
- At **`9600 8N1`** (`1.042 ms/byte`), the 4-byte RX FIFO buffers up to **`4.16 ms`** without overrun.
- `V6.17` already executes **`Timer 1` ISR (`fn_3E0FE5`) every `1.000 ms`**.
- Polling `SCIB` RX/TX FIFOs and DE/RE (`GPIO27`) inside a lightweight `bms_scib_1ms_tick()` called from `Timer 1` ISR gives >`4×` FIFO timing margin with **zero PIE vector changes, zero `.ramfuncs` modifications, and zero changes to `ADCINT1` / `CLA1` / `ePWM`**.

### 3.2 Exact Trampoline Patches in `V6.17` (6 Words / 12 Bytes Total)

All new code lives at `0x3E7000+` (`0xFFFF` region). Only **3 in-place sites** in original `V6.17` Flash are modified — with identical instruction lengths and zero code shifting:

| # | `V6.17` Function & Address | Original Words | Patched Words | Effect |
|---:|---|---|---|---|
| **1a** | `fn_3DA3AE` @ `0x3DA3C6` | `56BF 0306` (`MOVB @0x6,#0x3,UNC`) | `56BF 0106` (`MOVB @0x6,#0x1,UNC`) | Sets `SCIB` port ID = `1` (matches `fn_3DA2B7(1)`) |
| **1b** | `fn_3DA3AE` @ `0x3DA3CE` | `8F3D A2F0` (`MOVL XAR4,#0x3da2f0`) | `8F3E 7000` (`MOVL XAR4,#0x3e7000`) | Points `SCIB` init callback (`0xDBC4`) to `bms_scib_init` (`0x7750`, `9600 8N1`, FIFOs enabled, `GPIO18/19/27`) |
| **2** | `fn_3E0FE5` (`Timer 1` 1 ms ISR) @ `0x3E100A` | `767D C093` (`LCR 0x003dc093`) | `767E 70xx` (`LCR bms_timer1_hook`) | Calls original `fn_3DC093()`, then runs `bms_scib_1ms_tick()` (drains RX FIFO `0x7757`, feeds TX FIFO `0x7759`, drops `GPIO27` DE/RE when `SCICTL2.TXEMPTY == 1`) |
| **3** | `fn_3DADD6` (`task_comms`) @ `0x3DADF7` | `767D AC6B` (`LCR 0x003dac6b`) | `767E 70yy` (`LCR bms_comms_hook`) | Checks `(*puRam0000da88 & 0x180) == 0x80` (RS485-2 BMS enabled): if enabled, runs `bms_pylontech_poll()`; otherwise falls through to original `fn_3DAC6B(0xDBC0, 0xD040)` (preserves legacy Modbus on `RS485-2` when BMS is off) |

*(Optional Hook 4: extend `fn_3DC348` LCD menu setter to allow editing Menu 32 [`0xE11D & 0x180`] and Menu 33 [`0xE21B`] from front-panel buttons. Without Hook 4, both registers remain readable on the LCD and configurable via Modbus/EW11.)*

### 3.3 `SCIB` UART Register Setup (`9600 8N1`, Matching Verified `SCIA`)

Verified directly against `V6.17:fn_3E30A0` (`LOSPSP` @ `0x701B = 3` → `LSPCLK = SYSCLK / 6`) and `V6.17:fn_3DA2F0` (`SCIA` @ `0x7050`, proven live at `9600 8N1` with EW11A):
- Call `fn_3DA2B7(1)` (`GPIO18/19` = `SCITXDB/SCIRXDB`, `GPIO27` = output DE/RE) and `fn_3DA2A8(0)` (RX mode).
- `SCICCR` (`0x7750`) = `0x0007` (8N1, 1 stop bit, no parity).
- `SCICTL1` (`0x7751`) = `0x0003` → `0x0023` (RXENA + TXENA + SW RESET release).
- `SCIHBAUD` (`0x7752`) / `SCILBAUD` (`0x7753`): computed dynamically from `SYS_LOSPCP` (`0x701B = 3` → `LSPCLK = 90 MHz / 6 = 15 MHz`, `BRR = 15,000,000 / (9600 * 8) - 1 = 194 = 0x00C2`, identical to stock `SCIA` at `9600 bps`).
- `SCIFFTX` (`0x775A`) = `0xE040` (FIFO enabled, TX FIFO reset released, **TXFFIENA = 0** — polling only).
- `SCIFFRX` (`0x775B`) = `0x204F` (RX FIFO reset released, **RXFFIENA = 0** — polling only).
- `SCIFFCT` (`0x775C`) = `0x0000`.

---

## 4. Wire Protocol Contract: Pylontech RS485 ASCII (`~20...`, `9600 8N1`)

The patch mirrors `V6.66:fn_3E1020`, `fn_3E2905`, and `fn_3E11F3` so both off-the-shelf Pylontech packs and the companion **`jkbms-proxy` ESPHome RS485 bridge** (`BK7231N` `UART2` → isolated `TP8485E` → SRNE `RS485-2`) interoperate cleanly.

### 4.1 Supported `0xE21B` Protocol IDs

| `0xE21B` Value | Protocol Dialect | Poll Sequence (`CID1 = 0x46`) | Request `ADR` | Request `LENGTH` |
|---:|---|---|---:|---|
| **`2`** | Classic Pylontech RS485 (YD/T 1363.3) | `0x42` (Analog) → `0x44` (Alarm) | `0x01` | `E002` + INFO `01` (20 bytes) |
| **`3` / `11`** | Pylontech RS485 v3.5 (Compact) | `0x61` (System Analog) → `0x63` (Charge/Discharge Mgmt) | `0x02` | `0000` (18 bytes) |
| **`8`** *(recommended for `jkbms-proxy`)* | Pylontech RS485 v3.5 (Full) | `0x61` (System Analog) → `0x62` (System Alarm) → `0x63` (Charge/Discharge Mgmt) | `0x12` | `0000` (18 bytes) |

### 4.2 ASCII Frame Framing & Checksums (`fn_3E1020` / `fn_3E0FE8` / `fn_3E1005`)

```
[SOI '~' 0x7E] [VER "20"] [ADR 2-hex] [CID1 "46"] [CID2/RTN 2-hex] [LENGTH 4-hex] [INFO N*2-hex] [CHKSUM 4-hex] [EOI '\r' 0x0D]
```
- **`LCHKSUM`** (top nibble of `LENGTH`): `((~( (len>>8)&0xF + (len>>4)&0xF + (len&0xF) ) + 1) & 0xF) << 12 | (len & 0xFFF)`.
- **`CHKSUM`**: `(~sum(ASCII bytes from VER through end of INFO) + 1) & 0xFFFF`, encoded as 4 uppercase hex ASCII chars.
- **Response validation:** `SOI == '~'`, `EOI == '\r'`, `CHKSUM` matches, `RTN == 0x00` (normal), `LCHKSUM` matches decoded INFO length.

### 4.3 Decoded Payload Fields (`V6.66:fn_3E11F3` Exact Byte Offsets)

#### Protocol `8` / `3` / `11` (Pylontech RS485 v3.5 — Primary Target for `jkbms-proxy`)

1. **`CID2 = 0x61` (System Analog, INFO ≥ 10 bytes):**
   - `info[0..1]` (`u16 BE`): Pack voltage in `0.01 V` (scaled `/10` → `0.1 V`)
   - `info[2..3]` (`i16 BE`): Pack current in `0.01 A` (scaled `/10` → `0.1 A`, positive = charge)
   - `info[4]` (`u8`): **SOC (`0..100%`)** → `iRam0000e5f6` & Modbus `0x0100`
   - `info[9]` (`u8`): Pack temperature / SOH metric
2. **`CID2 = 0x62` (System Alarm Info, INFO ≥ 4 bytes, Proto `8`):**
   - `info[0..3]`: 4-byte protection & warning bitmask (cell/pack OVP, UVP, charge/discharge OCP, OTP, UTP) → mapped into `uRam0000e6ab`
3. **`CID2 = 0x63` (Charge/Discharge Management Info, INFO == 9 bytes):**
   - `info[0..1]` (`u16 BE`): **Charge Voltage Limit (`CVL`)** in `mV` (`0.001 V`, e.g. `56000` = `56.0 V`, floor-divided to per-12V `0.1 V` units and strictly clamped inside `(UV_WARN .. OV_DISCONNECT)` before updating RAM `0xE007..0xE009`)
   - `info[2..3]` (`u16 BE`): **Discharge Voltage Limit (`DVL`)** in `mV` (`0.001 V`)
   - `info[4..5]` (`u16 BE`): **Charge Current Limit (`CCL`)** in `0.1 A` (clamped `<=` rated model max `800` / `80.0 A`, rounded to `0.5 A` steps, written to RAM `0xE20A`)
   - `info[6..7]` (`u16 BE`): **Discharge Current Limit (`DCL`)** in `0.1 A`
   - `info[8]` (`u8`): Management status flags:
     - `bit 7 (0x80)` = Charge Enable (`0` → force `CCL = 0`)
     - `bit 6 (0x40)` = Discharge Enable
     - `bit 5 (0x20)` = Charge Immediately 1
     - `bit 4 (0x10)` = Charge Immediately 2

#### Protocol `2` (Classic Pylontech `0x42` / `0x44`)
- `CID2 = 0x42`: parses `cell_cnt = info[2]` (`< 17`), `temp_cnt = info[3 + cell_cnt*2]` (`< 11`), then extracts pack current, pack voltage, remaining capacity, total capacity, and computes `SOC = rem * 100 / total`.
- `CID2 = 0x44`: parses per-cell/temp/voltage/current alarm bytes.

### 4.4 Companion `jkbms-proxy` Side Alignment

In `jkbms-proxy/esphome/components/jk_rs485_bridge`:
- Keep `UART1` (`P10`/`P11` @ `115200 bps`) reading JK BMS (`000 - 4G-GPS Remote module`) into ESPHome / Home Assistant.
- Switch `UART2` (`P0`/`P1`, isolated `TP8485E` RS485 side) to **`9600 8N1`** and add a **Pylontech RS485 v3.5 responder (`0x61` / `0x62` / `0x63`)** fed from the cached JK BMS telemetry (pack voltage, current, SOC, cell max/min voltages, MOS/battery temps, charge/discharge MOSFET states, and configurable CVL/CCL/DCL with automatic taper near full SOC / cell OVP).

---

## 5. Failsafe, Timeout & Low-SOC State Machine

| Condition | Action in `V6.17` Patch |
|---|---|
| Valid Pylontech frame received | Reset timeout counter; set `uRam0000e6b8 |= 0x0080` (BMS online); update `iRam0000e5f6 = soc`; update `0xE20A` (`CCL`) and `0xE007..0xE009` (`CVL`) in RAM + `fn_3E38D4(4)` |
| `SOC <= 10%` (debounced) | Set `uRam0000e6a9 |= 0x2000` (Low-SOC warning) |
| `SOC <= 5%` (debounced) | Set `uRam0000e6a9 |= 0x4000` (Critical Low-SOC) |
| `SOC == 0%` (debounced) | Set `uRam0000e6a9 |= 0x8000` (Zero-SOC discharge stop) |
| `SOC > 10%` (hysteresis) | Clear `uRam0000e6a9 &= ~0xE000` |
| **BMS timeout (`> 10 s` without fresh SOC or limits)** | Clear `uRam0000e6b8 &= ~0x0080` (blinks Li-ion LCD icon); clear `uRam0000e6a9 &= ~0xE000`; restore `0xE20A` / `0xE007..0xE009` from the saved pre-BMS RAM snapshot and wake task 4 (`fn_3E38D4(4)`) so the inverter falls back cleanly to voltage-based battery protection without dropping AC load |
| `(*puRam0000da88 & 0x180) != 0x80` | Patch stays completely dormant; `SCIB` falls through to original `V6.17` Modbus handler |

---

## 6. Build Toolchain, Verification & Pre-Flash Safety Checklist

### 6.1 Build & Test Pipeline
1. **Compiler:** Install Texas Instruments **C2000 Code Generation Tools (`cl2000`, `ti-cgt-c2000`)** with `-v28 -ml -mt --abi=coffabi` (integer-only C28x; no FPU registers touched in `Timer 1` ISR or `task_comms`) and a custom linker command file (`v617_bms_patch.cmd`) placing `.text`/`.econst` at `0x3E7000` (`PAGE 0`) and `.bms_bss` at `0x00E800` (`PAGE 1`), resolving fixed `V6.17` symbols via `PROVIDE`/equates.
2. **Binary Patcher (`scripts/patch_v617_bms.py`):**
   - Verifies exact SHA-256 of the input `V6.17` binary (must match the live-dumped `app` Flash image!).
   - Verifies all 6 original instruction words at `0x3DA3C6`, `0x3DA3CE`, `0x3E100A`, `0x3DADF7` and confirms `0x3E7000..0x3E8FFF` is `0xFFFF` before writing.
   - Outputs patched `229,376`-byte `.bin` plus disassembly listing of the cave and trampoline hooks for review.
3. **Host Unit Tests:** Compile the pure-C Pylontech frame builder/parser/state-machine on macOS/Linux (`clang`/`gcc`) with tests covering Proto `2`, `3`, `8`, `11`, bad checksums, truncated frames, CVL/CCL clamping, charge-disable bit, SOC hysteresis, and 10 s comms-loss fallback.

### 6.2 Mandatory Pre-Flash Safety Gates
1. **Live Flash Dump Verification:** Complete the ongoing autonomous `app` dump (`0x3D8000..0x3F4000`) on EW11A and confirm byte-for-byte identity with `HF4850S80H_56KW_20220825_2141_V6.17.bin` (and keep a verified backup).
2. **Live Read-Only Pre-Check:** Read `0xE116..0xE118`, `0xE11D`, `0xE21B`, `0xE007..0xE009`, `0xE20A`, and confirm `LOSPSP` (`0x701B`) baud divisor in `V6.17:fn_3E2FF1`.
3. **Physical `RS485-2` Transceiver Check:** Verify on the inverter's `RS485-2` RJ45 port (pins 7/8) that the RS485 transceiver IC is populated and functional (e.g., idle differential bias / loopback or sniff with `SCIB` Modbus mode before enabling BMS).
4. **Zero-Load Flash Procedure:** Disconnect AC loads, PV, and AC input; verify an independent USB-RS485 XMODEM-1K (`1K CRC-16`, `255 → 1` block-counter quirk per [`bootloader-analysis.md`](./bootloader-analysis.md)) recovery tool is ready with the untouched original `V6.17.bin` before initiating any DSP flash write.
