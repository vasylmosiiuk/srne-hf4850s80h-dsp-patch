# SRNE HF4850S80-H DSP Firmware `V6.66` — Architecture & Decompilation Reference

> **Status:** Complete Ghidra 12.2 (`TMS320C28x:LE:32:default`) disassembly and decompilation (`549` functions, `39,952` instructions, `411 ok / 138 warn / 0 fail`).
> **Target Binary:** `HF4850S80H_mixload_20220706_1950_V6.66.bin` (`229,376` bytes / `114,688` 16-bit words, loaded at `0x3D8000..0x3F3FFF`, active code/data limit `0x3E986B`).
> **Target MCU:** Texas Instruments `TMS320F28069` (C28x + FPU32 + CLA1 @ `90.0 MHz`, `128 KiW` / `256 KiB` on-chip Flash).
> **Embedded Version Register (`0x0014`):** `0x029A` (`666` decimal → `V6.66`, written by `fn_3E1713`).

---

## 1. Architectural Overview & Headline Additions over `V6.17`

`V6.66` (`HF4850S80H_mixload_20220706_1950_V6.66.bin`) is built on the same `TMS320F28069` hardware platform, 8-task cooperative RTOS kernel, bit-banged 24Cxx EEPROM, and `0x0438` XMODEM-1K bootloader handoff as `V6.17`, but expands active Flash usage by `+10,478` words (`+45` functions, `+6,978` instructions) to add four major capabilities:

1. **Active Solar+Grid Mix-Load Blending** (`fn_3D910F`, `fn_3DD354`) using `GPIO8` remapped from plain GPIO output to **`EPWM5A`** (`GPAMUX1 = 0x04555555`, `GPADIR = 0x28000`).
2. **Full Dual-Port Lithium BMS Stack** (completely absent in `V6.17` and `V6.33`):
   - **RS485-2 (`SCIB`, `0x7750..0x775F`)** with dedicated PIE `INT9.4` RX ISR (`0x0DC6` → `fn_3E2F44`), RAM-resident byte handler (`0x00B040`/`0x00B091`), and 11 serial BMS protocols (`0..9, 11` via `fn_3E2905`, `fn_3E0A7E`, `fn_3E11F3`).
   - **CAN Bus (`eCAN-A`, `0x6000..0x61FF`)** with 7 driver functions (`107` MMIO references, Mailboxes 11/12/13 in `fn_3E1C24` / `fn_3E1FA1` / `fn_3E57D9`) supporting CAN BMS protocols `0x10` and `0x11`.
3. **Extended Hardware Model Table (`0x1A` — 48 V / 230 V / 5 kW / 100 A)** (`fn_3D9A38`) and smooth **Thermal PV Power Derating Ramp** (`fn_3DE717`, the sole new function added between `V6.64` and `V6.66`).
4. **Cycle-Accurate ISR Profiling** inside `isr_adcint1_control` (`fn_3E2B94`) reading CPU Timer 0 (`*puRam0000f7e4`) across every inner-loop stage into diagnostic RAM `0xF800..0xF80E`.

---

## 2. Flash & Memory Layout

| Address Range (Words) | Size (Words) | Section / Purpose | Notes |
|---|---:|---|---|
| `0x3D8000..0x3D8001` | `2` | App validity header | Magic words `0x1234`, `0x5678` (bootloader contract unchanged) |
| `0x3D8002..0x3D8EB7` | `3,766` | CLA1 program load image | Copied to L3 SARAM `0x009000..0x009EB5` (`fn_3E6645(0x9000, 0x0EB6)`, `-258w` vs `V6.17`) |
| `0x3D9000..0x3D9001` | `2` | App entry trampoline | `LB 0x3E66BE` (`_c_int00`) |
| `0x3D9004..0x3E72DF` | `~58,076` | `.text` application code | `549` functions (`+45` functions vs `V6.17`, incl. `eCAN-A` & `SCIB` BMS stacks) |
| `0x3E72E0..0x3E7F97` | `~3,256` | `.econst` / Modbus tables | 4-word descriptors `[attr, min, max, default]` (`DF20`, `E100`, `E000`, `E200`) + read-only tables |
| `0x3E7F98..0x3E9083` | `4,332` | `.ramfuncs` load image | Copied to L4/L5 SARAM `0x00A000..0x00B0EB` (`fn_3E6645(0xA000, 0x10EC)`, `+601w` vs `V6.17`) |
| `0x3E9084..0x3E986B` | `~2,024` | `.cinit` table | TI C28x compressed initialization records processed by `_c_int00` (`0x3E66BE`) |
| `0x3E986C..0x3F3FFF` | `42,900` | Erased Flash (`0xFFFF`) | `37.4%` unused application Flash margin |

### Key SARAM Regions (Shifted Relative to `V6.17`)

| SARAM Range | Purpose |
|---|---|
| `0x000050..0x000058` | Bootloader handoff mailbox (`0xA1A2`, `0xA3A4`, mode, baud, checksum — unchanged) |
| `0x009000..0x009EB5` | CLA1 program memory (`L3 SARAM`, `3,766` words, `-258w` vs `V6.17`) |
| `0x00A000..0x00B0EB` | Zero-wait-state `.ramfuncs` (`InitFlash` @ `0xB0C0`, `ECAP1_INT` @ `0xAD9D`, `SCIB` handlers @ `0xB040`/`0xB091`) |
| `0x00E548` | Pointer (`lRam0000e548`) to Modbus register backing store base `0x00E780` (shifted `+0x0AC0` from `V6.17`'s `0xDCC0`) |
| `0x00E680..0x00E77F` | `SCIB` (RS485-2) BMS port context buffer |
| `0x00E780..0x00E91F` | Unified Modbus register RAM image (Groups 0–9: `0x000A..0xFA01`) |
| `0x00F12E..0x00F340` | `eCAN-A` CAN BMS context, parsed BMS telemetry & flags (`0xF30A`, `0xF327`/`0xF328`) |
| `0x00F744..0x00F760` | Inverter status/fault/mix-load bitfields (`uRam0000f74e`, `uRam0000f74f`, `uRam0000f750`) |
| `0x00F800..0x00F83F` | `ADCINT1` ISR stage cycle-count profiler & CLA1 overrun counters |

---

## 3. Hardware Compatibility & Pinout Delta vs `V6.17`

Detailed MMIO comparison between `V6.17` and `V6.66` hardware initializers proves board-level compatibility for 48 V hardware with **one critical GPIO/PWM pin difference**:

| Peripheral Init | `V6.17` | `V6.66` | Compatibility Verdict |
|---|---|---|---|
| **ADC Stage 1** (25 MMIO writes) | `fn_3E23D6` | `fn_3E46C4` | **100% bit-for-bit identical** |
| **ADC Stage 2** (63 MMIO writes) | `fn_3E25B9` | `fn_3E48A7` | **100% bit-for-bit identical** |
| **ePWM1–6 Init** (123 MMIO writes) | `fn_3E0670` (`EPWM4.TBPRD = 0x08CA`) | `fn_3E3861` (`0x0465` at init → `fn_3D9A38` sets **`0x08CA`** for all 48 V models `0x14/0x16/0x18/0x1A`) | **Identical runtime config on 48 V boards** |
| **GPIO Mux** (23 MMIO writes) | `fn_3E283D`: `GPAMUX1 = 0x04545555` (`GPIO8` = GPIO out, `GPADIR = 0x28100`) | `fn_3E4E43`: `GPAMUX1 = 0x04555555` (**`GPIO8` = `EPWM5A`**, `GPADIR = 0x28000`) | **1-pin difference (`GPIO8` → `EPWM5A`)** — required for mix-load stage |
| **PIE Vectors** | 21 vectors (`SCIA` only) | 22 vectors (**adds `0x0DC6` = `INT9.4` `SCIRXINTB` → `fn_3E2F44`**) | Safe if `SCIB` BMS disabled (`0xE216 = 0`) |
| **eCAN-A** (`0x6000..0x61FF`) | Unused | Initialized (`fn_3E1C24`) when CAN BMS mode (`*0xE54A & 0x180 == 0x100`) active | Safe if CAN BMS disabled |

### Hardware Model Auto-Detection (`fn_3D9A38` + `fn_3E60DE`)

| Model ID (`0xE116`) | Nominal Battery | Nominal AC | Rated Power | Max Charge Current | Notes |
|---|---|---|---|---|---|
| `0x14` | `48 V` (`0x1E0`) | `230 V` (`0xE6`) | `5,000 W` | `80 A` (`800`) | **HF4850S80-H** (sets `EPWM4.TBPRD = 0x08CA`) |
| `0x15` | `24 V` (`0xF0`) | `230 V` (`0xE6`) | `3,300 W` | `80 A` (`800`) | HF2430S80-H (keeps `EPWM4.TBPRD = 0x0465`) |
| `0x16` | `48 V` (`0x1E0`) | `120 V` (`0x78`) | `4,500 W` | `60 A` (`600`) | 120 V 48 V variant (`EPWM4.TBPRD = 0x08CA`) |
| `0x17` | `24 V` (`0xF0`) | `120 V` (`0x78`) | `4,500 W` | `60 A` (`600`) | 120 V 24 V variant |
| `0x18` | `48 V` (`0x1E0`) | `120 V` (`0x78`) | `5,000 W` | `80 A` (`800`) | HF4850U80-H (`EPWM4.TBPRD = 0x08CA`) |
| **`0x1A`** *(added in `V6.64/V6.66`)* | `48 V` (`0x1E0`) | `230 V` (`0xE6`) | `5,000 W` | **`100 A` (`1000`)** if `sub == 0x41`, else `80 A` | High-current 100 A 48 V model (`EPWM4.TBPRD = 0x08CA`) |

---

## 4. Mix-Load (Solar + Grid Blending) State Machine (`fn_3D910F`)

`fn_3D910F` (`300` words, expanded `+124w` over `V6.17:fn_3D90F1`) implements hysteresis-controlled solar+grid blending while on utility bypass:

- **Preconditions:** PV present (`uRam0000f74e & 1`) AND mix-load feature active (`uRam0000f750 >> 7 & 1`).
- **Engage Mix-Load** (`uRam0000f750 |= 0x40`, clears pure-bypass flag `uRam0000f74e &= ~0x8000`): triggered when PV power/current metric `uRam0000f200 >= 50` (`0x32`).
- **Disengage Mix-Load** (`uRam0000f750 &= ~0x40`, restores pure bypass `uRam0000f74e |= 0x8000`): triggered when `uRam0000f200 < 20` (`0x14`) for `50` consecutive ticks (`uRam0000f70a > 0x31`).
- **UPS Coordination (`fn_3DD354`)**: coordinates mix-load transitions with `0xE20B == 1` (`UPS` fast-transfer AC input mode) and inverter state `4`.

---

## 5. Dual-Port Lithium BMS Architecture (`SCIB` + `eCAN-A`)

Dispatched from `fn_3E2206` (`700` words) based on configuration bits in `*puRam0000e54a & 0x180` and protocol selector register **`0xE216`** (`lRam0000e548 + 0x134`, range widened from `20..100` in `V6.17` to **`0..100`, default `0`** in `V6.64/V6.66`):

### 5.1 RS485-2 (`SCIB`) BMS Path (`(*0xE54A & 0x180) == 0x80`)
- **Hardware:** `SCIB` (`0x7750..0x775F`), RX interrupt on PIE `INT9.4` (`0x0DC6` → `fn_3E2F44`) invoking RAM-resident byte parser `0x00B040(0xE680)`, plus periodic tick `0x00B091(0xE680)` called inside `isr_adcint1_control` (`fn_3E2B94`).
- **State Machine (`fn_3E2905`, `655w`):** manages TX polling, 600-tick timeouts, frame framing (`0xAA`, `0x42`/`0x44`), and dispatches decoded frames to two large multi-vendor parsers:
  - `fn_3E0A7E` (`1,260w`, largest function in `V6.66`): protocols `0, 1, 4, 5, 6, 7, 9` (markers `0x25`, `0x9E` — Pylontech/PACE/SRNE-class RS485 BMS frames).
  - `fn_3E11F3` (`1,033w`): protocols `0, 2, 3, 8` (markers `0x42`, `0x44`, `0x61`, `0x62` — Narada/Growatt/binary RS485 BMS frames); protocol `11` (`0x0B`) handled alongside protocol `3` in `fn_3E2905`.

### 5.2 CAN Bus (`eCAN-A`) BMS Path (`(*0xE54A & 0x180) == 0x100`)
- **Hardware:** `eCAN-A` (`0x6000..0x61FF`), initialized by `fn_3E1C24` (`549w`), configuring Mailboxes `11`, `12`, `13` (`0x6150+` RAM area).
- **State Machine (`fn_3E57D9`, `306w`):** 1,000-tick timer supervision (`fn_3E5EE8`), TX/RX state steps (`0xDD`, `0xEE`, `0xAA` via `fn_3E1F6C` / `fn_3E1F90` / `fn_3E1F9F`).
- **Frame Parser (`fn_3E1FA1`, `492w`):** supports CAN BMS protocol IDs **`0x10` (16)** and **`0x11` (17)**, extracting charge voltage/current limits, SOC, SOH, cell temperature, and BMS alarms from Mailboxes 11–13 (`0x615C..0x615F`) and setting BMS-online flags (`uRam0000f750 |= 0x800`).

---

## 6. Thermal PV Power Derating (`fn_3DE717`, New in `V6.66`)

`fn_3DE717` (`218` words, called from `task_pv_mppt` `0x3DE955`) is the **only new function** added between `V6.64` and `V6.66`:
- Monitors thermal derating flags (`uRam0000f74f` bits `9` and `14`).
- **Derate down:** when excess temperature above `75.0 °C` (`0x2EE` = `750` in `0.1 °C`) increases, reduces PV power limit `iRam0000f248` by `50 * excess` (`-0x32`).
- **Recover up:** when thermal flags clear, ramps `iRam0000f248` smoothly back up by `+100` every `50` ticks (`uRam0000f258 > 0x31`) toward rated limit `iRam0000f760`.
- **Per-Model Q12 Current Clamps (`iRam0000f24e`):**
  - Model `0x15` (24 V): `0x0A66` (`65%` FS)
  - Model `0x1A` + sub-code `0x41` (48 V `100 A`): `0x1000` (`100%` FS)
  - All other 48 V `80 A` models (`0x14`, `0x16`, `0x18`): `0x0E66` (`90%` FS)

---

## 7. Modbus Contract, Parameter Table Deltas & Bootloader Handoff

- **Modbus Register Ranges:** 100% external contract compatibility with `V6.17` (`0x000A..0x0049`, `0x0100..0x010F`, `0x0200..0x0225`, `0x0438`, `0xDF00..0xDF61`, `0xE000..0xE025`, `0xE100..0xE131`, `0xE200..0xE21B`, `0xF000..0xF04D`, `0xF800..0xFA01`), plus additional write cases for `0x20F8`, `0x20FD`, and `0xDF02` in `fn_3DB903`.
- **Parameter Descriptor Table Differences vs `V6.17`** (out of `182` total descriptors in `DF20/E000/E100/E200`, only 4 differ):
  - `0xE001`: `(1, 0, 1000, 800)` in `V6.17` → `(1, 0, 50, 80)` in `V6.33/V6.64/V6.66` (overridden dynamically per detected model)
  - `0xE120`: `(1, 32767, 32767, 32767)` in `V6.17/V6.33` → `(1, 600, 800, 600)` in `V6.64/V6.66`
  - `0xE130`: default lowered `900` → `850` in `V6.64/V6.66`
  - `0xE216` (BMS Protocol ID): `(0, 20, 100, 20)` in `V6.17/V6.33` → **`(0, 0, 100, 0)`** in `V6.64/V6.66`
- **Bootloader Handoff (`0x0438`):** Identical protocol (`fn_3DB903` → `fn_3DB2BD(0x0438)` → `task_post_event(1)` → `task_supervisor` `0x3E61D6` → `fn_3E5FD9` shutdown → `fn_3E6228` writes `0xA1A2/0xA3A4` to `RAM[0x0050..0x0058]` → jumps to `0x3F7FF6`). Like `V6.17`, **no standby interlock is checked** before accepting `0x0438`.
