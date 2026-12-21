# SRNE HF4850S80-H DSP Firmware `V6.17` — Architecture & Decompilation Reference

> **Status:** Complete Ghidra 12.2 (`TMS320C28x:LE:32:default`) disassembly and decompilation (`504` functions, `32,974` instructions, `365 ok / 139 warn / 0 fail`).
> **Target Binary:** `HF4850S80H_56KW_20220825_2141_V6.17.bin` (`229,376` bytes / `114,688` 16-bit words, loaded at `0x3D8000..0x3F3FFF`, active code/data limit `0x3E6F7D`).
> **Target MCU:** Texas Instruments `TMS320F28069` (C28x + FPU32 + CLA1 @ `90.0 MHz`, `128 KiW` / `256 KiB` on-chip Flash).
> **Embedded Version Register (`0x0014`):** `0x0269` (`617` decimal → `V6.17`, written by `fn_3DFAF6`).

---

## 1. Flash & Memory Layout

The application image occupies Flash Sectors H through B (`0x3D8000..0x3F3FFF`, `114,688` words = `229,376` bytes). Sector A (`0x3F4000..0x3F7FFF`, `32,768` bytes) is permanently reserved for the SRNE XMODEM-1K bootloader (`codestart` at `0x3F7FF6`) and is never erased during application updates (`Flash2806x_Erase(0xFE)` masks out Sector A).

| Address Range (Words) | Size (Words) | Section / Purpose | Notes |
|---|---:|---|---|
| `0x3D8000..0x3D8001` | `2` | App validity header | Magic words `0x1234`, `0x5678` checked by bootloader before jumping to `0x3D9000` |
| `0x3D8002..0x3D8FB9` | `4,024` | CLA1 program load image | Copied at boot to L3 SARAM `0x009000..0x009FB7` (`fn_3E3DF4(0x9000, 0x0FB8)`) |
| `0x3D9000..0x3D9001` | `2` | App entry trampoline | `LB 0x3E3E57` (`_c_int00`) — bootloader jump target |
| `0x3D9004..0x3E4D55` | `~48,466` | `.text` application code | `504` functions: RTOS kernel, ISRs, Modbus, control state machines, FPU32 metering, HMI |
| `0x3E4D56..0x3E5AB3` | `~3,422` | `.econst` / Modbus tables | 4-word descriptors `[attr, min, max, default]` (`DF20`, `E000`, `E100`, `E200`) + read-only tables |
| `0x3E5AB4..0x3E6946` | `3,731` | `.ramfuncs` load image | Copied at boot to L4/L5 SARAM `0x00A000..0x00AE92` (`fn_3E3DF4(0xA000, 0x0E93)`) |
| `0x3E6947..0x3E6F7D` | `~1,591` | `.cinit` table | TI C28x compressed variable initialization records processed by `_c_int00` (`0x3E3E57`) |
| `0x3E6F7E..0x3F3FFF` | `53,378` | Erased Flash (`0xFFFF`) | `46.5%` unused application Flash margin |

### Key SARAM Regions

| SARAM Range | Purpose |
|---|---|
| `0x000050..0x000058` | Bootloader handoff mailbox (`0xA1A2`, `0xA3A4`, mode, baud, 1's-complement checksum) |
| `0x009000..0x009FB7` | CLA1 program memory (`L3 SARAM`, `4,024` words, enabled via `MMEMCFG = 0x0771`) |
| `0x00A000..0x00AE92` | Zero-wait-state `.ramfuncs` (`InitFlash` @ `0xAE67`, `ECAP1_INT` @ `0xABD9`, inner control loops) |
| `0x00D040..0x00D2FF` | RS485 frame buffers & digital oscilloscope / live waveform capture (`fn_3DF3E0`) |
| `0x00DA8A` | Pointer (`lRam0000da8a`) to Modbus register backing store base `0x00DCC0` |
| `0x00DCC0..0x00DE5F` | Unified Modbus register RAM image (Groups 0–9: `0x000A..0xFA01`) |
| `0x00E400..0x00E4A0` | Cooperative RTOS kernel state (ready bitmask `0xE400`, active ID `0xE401`, TCBs `0xE447`) |

---

## 2. Boot Sequence & Hardware Initialization

1. **Bootloader entry (`0x3F7FF6`)** verifies `*(0x3D8000) == 0x1234` and `*(0x3D8001) == 0x5678` (and no valid RAM handoff magic at `0x0050`) and jumps to `0x3D9000`.
2. **`0x3D9000` → `_c_int00` (`0x3E3E57`)**: disables watchdog (`WDCR = 0x68`), initializes stack pointer (`SP = 0x100`), unpacks `.cinit` from `0x3E6947`, and transfers control to startup initialization.
3. **`hardware_init` (`0x3E270A`, 307 words)**:
   - Initializes PLL and peripheral clocks (`fn_3E2FF1`, `90.0 MHz` SYSCLKOUT).
   - Configures CLA1 task vectors (`MVECT1..8` at `0x1400..0x1407`, `MPISRCSEL1/2 = 0x1111`, `MIER = 0xFF`).
   - Copies `.ramfuncs` (`0x0E93` words → `0xA000`) and CLA1 code (`0x0FB8` words → `0x9000`), then executes `InitFlash()` in SARAM (`0xAE67`).
   - Initializes GPIO mux (`fn_3E283D`, 23 MMIO writes): `GPAMUX1 = 0x04545555` (`GPIO8` configured as a plain GPIO output, `GPADIR = 0x28100` — **key difference vs `mixload` builds `V6.33/V6.64/V6.66`** where `GPIO8` is `EPWM5A`).
   - Configures CPU Timers at `90.0 MHz` (`fn_3E39D8`):
     - **Timer 0 (`0x0C00`)**: `8,000,000 µs` (`8.0 s`) free-running / profiling base.
     - **Timer 1 (`0x0C08`)**: `1,000 µs` (`1.0 ms`) periodic interrupt (`INT13` / `0x0D1A` → `fn_3E0FE5`) driving RTOS task timers.
   - Initializes ADC (`fn_3E23D6` + `fn_3E25B9`), ePWM1–6 (`fn_3E0670`, `EPWM4.TBPRD = 0x08CA` = `2,250`), eCAP, and **only `SCIA`** (`0x7050..0x705F`). Neither `SCIB` (`0x775x`) nor `eCAN-A` (`0x6000..0x61FF`) is initialized or present in `V6.17`.
   - Installs all PIE interrupt vectors and enables CLA1 (`MMEMCFG = 0x0771`, `MCTL |= 4`).
4. **Hardware Model Auto-Detection (`fn_3D9847` + `fn_3DFDD4`)**:
   - Reads the board hardware-ID resistor divider via ADC (`fn_3E3A98`) and stores the model ID at `base + 0x102` (Modbus `0xE116`) and `base + 0x11` (Modbus `0x001B`):
     - `0x14`: `48 V` (`0x1E0`), `230 V` (`0xE6`), `5,000 W`, `80 A` → **HF4850S80-H**
     - `0x15`: `24 V` (`0xF0`), `230 V` (`0xE6`), `3,300/5,000 W`, `80 A` → **HF2430S80-H**
     - `0x16`: `48 V`, `120 V` (`0x78`), `4,500 W`, `60 A`
     - `0x17`: `24 V`, `120 V`, `4,500 W`, `60 A`
     - `0x18`: `48 V`, `120 V`, `5,000 W`, `80 A` → **HF4850U80-H**
   - Loads persisted settings from external bit-banged **24Cxx I2C EEPROM** (`0xA0`/`0xA1`, `fn_3DFA3F`/`fn_3DFA88`), falling back to Flash descriptor defaults (`0x3E4D56..0x3E5739`).

---

## 3. Interrupt Architecture (PIE Vector Table)

Installed by `hardware_init` (`0x3E270A`):

| PIE Addr | Vector | Handler | Role |
|---|---|---|---|
| `0x0D1A` | `INT13` (`TINT1`) | `fn_3E0FE5` (`67w`) | `1 ms` system tick & RTOS software timers |
| `0x0D3E` | `ILLEGAL` | `fn_3E3C98` | Illegal opcode trap |
| `0x0D40` | `INT1.1` (`ADCINT1`) | `fn_3E0E6A` (`202w`) | **Primary PWM-synchronized real-time control ISR** (saves FPU32 `STF`, runs `.ramfuncs` `0xA568`/`0xA000`/`0xAE82`/`0xA0BB`/`0xAA87`/`0xA890`/`0xACB5` + `fn_3E1CF9`/`fn_3E1F88`, checks CLA1 `MIFR`/`MIRUN` tasks 3 & 4) |
| `0x0D46` | `INT1.4` (`XINT1`) | `fn_3E0F34` (`86w`) | External interrupt 1 (grid zero-crossing / hardware trip) |
| `0x0D48` | `INT1.5` (`XINT2`) | `fn_3E0F8A` (`74w`) | External interrupt 2 |
| `0x0D50` | `INT2.1` (`EPWM1_TZINT`) | `fn_3E1028` (`112w`) | ePWM1 Trip-Zone hardware overcurrent / fault ISR |
| `0x0D54` | `INT2.3` (`EPWM3_TZINT`) | `fn_3E1098` (`73w`) | ePWM3 Trip-Zone fault ISR |
| `0x0D56` | `INT2.4` (`EPWM4_TZINT`) | `fn_3E10E1` (`54w`) | ePWM4 Trip-Zone fault ISR |
| `0x0D70` | `INT4.1` (`ECAP1_INT`) | `0x00ABD9` (`.ramfuncs`) | eCAP1 AC grid period/phase capture for PLL synchronization |
| `0x0DC0` | `INT9.1` (`SCIRXINTA`) | `fn_3E1117` (`36w`) | RS485-1 (`SCIA`) RX ISR (Modbus RTU + scope frames) |
| `0x0DC2` | `INT9.2` (`SCITXINTA`) | `fn_3E113B` (`78w`) | RS485-1 (`SCIA`) TX ISR |
| `0x0DE0..0x0DEE` | `INT11.1..11.8` (`CLA1_INT1..8`) | `fn_3E1189..0x3E1223` (`22w` ea.) | CLA1 Task 1–8 completion ISRs |
| `0x0DF0` | `INT12.1` (`XINT3`) | `fn_3E0FD4` (`17w`) | External interrupt 3 |

---

## 4. Cooperative Event-Driven RTOS & 8 Tasks

The firmware implements a lightweight 8-task event-driven kernel:
- `task_wait_event` (`0x3E389C`): blocks current task until an event bit is set in its 10-word TCB (`0xE447 + id*10`), clearing its bit in the global ready mask `0xE400` and invoking `task_switch` (`0x3E383B`).
- `task_post_event` (`0x3E38D4`): sets `(1 << event_bit)` in the target TCB and marks the task ready in `0xE400`.

| Task | Entry Addr | Size | Subsystem & Behavior |
|---|---|---:|---|
| Supervisor / Handoff | `0x3E391F` | `64w` | Periodic 5-tick supervisor; **Event `1`**: disables power stage (`fn_3E3712`) and executes `boot_handoff` (`0x3E3971` → `0x3F7FF6`); **Event `7`**: disables power stage and enters infinite loop (WDT reset) |
| Master Inverter FSM | `0x3D9C11` | `479w` | Core inverter mode state machine (`23` callees); reads `0xE204` (`base+0x122`: `0=SOL`, `1=UTI`, `2=SBU`) and drives `fn_3D90F1` (176w, **no mix-load blending**) and `fn_3D91A1` |
| RS485 / Modbus Comms | `0x3DADD6` | `51w` | Polls `SCIA` channels (`fn_3DAC6B`) for Modbus RTU (`fn_3DA401` / `fn_3DA7A3`) and factory oscilloscope protocol (`fn_3DF3E0`, `1,208w`) |
| AC Grid & Protection | `0x3DB9F6` | `82w` | AC voltage/frequency qualification (`APL`/`UPS` via `0xE20B`), transfer relays, overload/fault latches (`fn_3DB0D0`, `fn_3DBA48`) |
| Battery & Charger | `0x3DD261` | `56w` | Battery telemetry, 3-stage/equalize charging, charge source priority (`0xE20F`), DC-DC stage coordination (`fn_3DC981`, `fn_3DCCFE`) |
| PV / MPPT Controller | `0x3DE077` | `288w` | MPPT hill-climbing, PV voltage/current limits, solar buck/boost PWM control (`fn_3DE1E0`, `fn_3DDD78`) |
| FPU32 Metering | `0x3E0407` | `560w` | Hardware FPU32 RMS voltage/current, active/apparent power, load %, energy integration, and `0xE20B`/`0xE205` clamp persistence (`fn_3DFA88`) |
| HMI / Front Panel | `0x3E2DDB` | `66w` | LCD/LED status display, keypad input, and buzzer driver (`fn_3E2C60`, `fn_3E2CB0`) |

---

## 5. Modbus RTU Engine & Register Groups

- **Address Mapper (`fn_3DA401`, 682w)** maps incoming Modbus register numbers to linear offsets within the `0x00DCC0` RAM array (`lRam0000da8a`) and enforces privilege levels (`*(ctx + 0xB1)`):

| Group | Modbus Range | RAM Base | Access / Privilege | Description |
|---:|---|---|---|---|
| 0 | `0x000A..0x0049` | `0xDCC0` | Write requires priv `>= 4` (else exc `0x0B`) | Identity, FW version `0x0014` (`0x0269`), model ID `0x001B`, serial |
| 1 | `0x0100..0x010F` | `0xDD00` | Read-only | Battery SOC/V/I, PV V/I/W, controller temps |
| 2 | `0x0200..0x0225` | `0xDD10` | Read-only | Operating mode, Grid V/F, Inverter V/F, Load A/W/VA/%, faults |
| 3 | `0xDF00..0xDF0D`, `0x0438` | `0xDD36` | Write (`FC 0x06`/`0x10`) | Commands, password unlock, reset (`0x0028`), **bootloader handoff (`0x0438`)** |
| 4 | `0xDF20..0xDF61` | `0xDD44` | Diagnostic / peek | Debug & memory dump trigger (`0xDF20` enables raw DSP word readback) |
| 5 | `0xE000..0xE025` | `0xDD86` | Write requires priv `>= 1` | Battery chemistry, charge current (`0xE001`: `0..1000`, def `800`), voltage thresholds |
| 6 | `0xE100..0xE131` | `0xDDAC` | Write requires priv `>= 4` | Factory calibration & power limits (`0xE116` model ID, `0xE130` def `900`) |
| 7 | `0xE200..0xE21B` | `0xDDDE` | User read/write (no priv lock) | User settings: `0xE204` Output Priority (`0=SOL, 1=UTI, 2=SBU`, def `1`), `0xE20B` AC Range (`0=APL, 1=UPS`, def `1`), `0xE20F` Charge Priority (`0..3`, def `2`), `0xE216` (`20..100`, def `20`) |
| 8 | `0xF000..0xF04D` | `0xDDFA` | Read-only | Fault history log |
| 9 | `0xF800..0xFA01` | `0xDE48` | Read-only | Extended telemetry (zeroed/unused BMS slots in `V6.17`) |

- **Write Executor (`fn_3DA7A3`, 851w)** validates values against the 4-word Flash parameter descriptor tables (`0x3E4D56`, `0x3E5632`, `0x3E5136`, `0x3E56CA`), commits to RAM + bit-banged I2C EEPROM (`fn_3DFA88`), and dispatches side effects via `fn_3DA185`.

---

## 6. Bootloader Handoff Protocol (`0x0438`) & Safety Interlock Analysis

Sending Modbus `FC 0x10` (Write Multiple Registers) to address `0x0438` with `qty = 2` (`4` data bytes: `[mode, baud_code]`):
1. `fn_3DA7A3` checks `qty == 2`, `byte_count == 4`, `mode in {0, 2}`, and `baud_code <= 0x0500` (e.g., `0x0480` = `115,200 bps` / `0x0060` = `9,600 bps`).
2. Stores `mode` in `uRam0000da86` and `baud_code` in `uRam0000da83`, sends the Modbus ACK, and calls `fn_3DA185(0x0438)` → **`task_post_event(1)`** (`fn_3E38D4(1)`).
3. Supervisor task `fn_3E391F` receives Event `1`: clears bit 5 of `uRam0000e07f`, invokes `fn_3E3712()` (disables PWM/interrupts/outputs), and calls `boot_handoff` (`0x3E3971`):
   - Clears `RAM[0x0050..0x005F]`.
   - Writes `0x0050 = 0xA1A2`, `0x0051 = 0xA3A4`, `0x0054 = mode`, `0x0055 = baud_code`, `0x0058 = checksum16(0x0050, 8)`.
   - Jumps directly to `0x3F7FF6` (Sector A bootloader `codestart`).

> **Critical Safety Finding:** Neither `fn_3DA401` nor `fn_3DA7A3` checks inverter standby status or Modbus privilege level before accepting `0x0438`. Issuing `0x0438` under live load will immediately force an abrupt power-stage shutdown (`fn_3E3712`) followed by Sector B–H Flash erase (`Flash2806x_Erase(0xFE)`) in the bootloader. Always shut down AC output and isolate loads before initiating DSP firmware updates.

---

## 7. Non-Volatile Storage (External 24Cxx EEPROM)

`V6.17` does not use the TMS320F28069 hardware I2C peripheral (`0x7900`). Instead, `fn_3DFA3F` (read word) and `fn_3DFA88` (write word) bit-bang an external 24Cxx I2C EEPROM at slave address `0xA0`/`0xA1` via GPIO helpers (`fn_3E2E1D` Start, `fn_3E2E4C` Stop, `fn_3E2E76` WriteByte, `fn_3E2F82` ReadWord, `fn_3E2EFD` WriteWord) with up to 20 ACK-poll retries.
