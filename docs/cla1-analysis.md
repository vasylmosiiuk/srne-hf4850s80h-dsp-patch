# TMS320F28069 CLA1 Coprocessor Decompilation & Cross-Version Diff

Complete 100%-coverage Type-0 CLA disassembly and pseudo-C analysis (`7,520 / 7,520` instructions decoded, `0` unknown opcodes) of the `TMS320F28069` Control Law Accelerator (`CLA1`) firmware across all four SRNE `HF4850S80-H` DSP releases: `V6.17`, `V6.33`, `V6.64`, and `V6.66`.

---

## 1. CLA1 Memory Map & Trigger Architecture

All four firmware versions configure `CLA1` identically at boot:

- **Program copy:** Flash `0x3D8002` → `L3 SARAM` `0x009000` (hard ceiling: `0x1000` 16-bit words = **`2,048` 32-bit CLA instructions**).
- **Memory assignment (`MMEMCFG = 0x0771`):**
  - `L3 SARAM` (`0x9000..0x9FFF`): CLA1 program RAM (`PROGE = 1`).
  - `L0` (`0x8000..0x87FF`), `L1` (`0x8800..0x8BFF`), `L2` (`0x8C00..0x8FFF`): CLA1 data RAM (PI gains in `0x8C00..0x8CFF`, state structs & 444-sample RC delay lines in `0x8000..0x8BFF`).
- **Message RAMs:**
  - `Cla1ToCpuMsgRAM`: `0x1480..0x14FF` (16-bit/float outputs & 4-channel debug scope).
  - `CpuToCla1MsgRAM`: `0x1500..0x157F` (ADC samples, references, mode flags, reset selector).
- **Task dispatch:** `MIER = 0x00FF`, `MPISRCSEL1 = 0x11111111` (software-triggered exclusively via C28x writes to `MIFRC` at `0x1424`).

---

## 2. Task Vector & Instruction Budget Comparison

| Task (`MIFRC` bit) | `V6.17` (`0xFB8` w / `2,012` insns = **98.2%**) | `V6.33` (`0xDAA` w / `1,749` insns = **85.4%**) | `V6.64` (`0xEA8` w / `1,876` insns = **91.6%**) | `V6.66` (`0xEB6` w / `1,883` insns = **91.9%**) |
|---|---|---|---|---|
| **Task 1, 6, 7** | 4-insn `MSTOP` stubs | 4-insn `MSTOP` stubs | 4-insn `MSTOP` stubs | 4-insn `MSTOP` stubs |
| **Task 2** (`bit 1`) | `0x0000` (`431` insns): Unidirectional **AC-DC PFC Rectifier** | `0x0000` (`719` insns, **+67%**): Dual-mode **PFC + Mix-Load CSI** | `0x0000` (`815` insns): Expanded **PFC + Mix-Load CSI** (`+11` telemetry slots) | `0x0000` (`820` insns): Same + `ClaToCpu_148F` (`EPwm1` mod) |
| **Task 3** (`bit 2`) | `0x035E` (`296` insns): **Off-Grid DC-AC Inverter** (reads `EPwm1.TBPRD`) | `0x07C8` (`265` insns): **Off-Grid DC-AC Inverter** (`AQCTLA`/`AQSFRC`, fixed carrier) | `0x065E` (`291` insns): Same + upgraded RC (`SUB_0CDA`) | `0x0668` (`291` insns): Same + upgraded RC (`SUB_0CE8`) |
| **Task 4** (`bit 3`) | `0x0C40` (`224` insns): **DC-DC `EPwm4.CMPA` PI** (dead: **0 callers** in C28x!) | **Removed** (4-insn stub) | **Removed** (4-insn stub) | **Removed** (4-insn stub) |
| **Task 5** (`bit 4`) | `0x0A1A` (`275` insns): **Battery DC-DC `EPwm5.CMPB` Dual Adaptive PI** (called by `fn_3DE526`) | **Removed** (moved to C28x FPU) | **Removed** (moved to C28x FPU) | **Removed** (moved to C28x FPU) |
| **Task 8** (`bit 7`) | `0x05AE` (`289` insns): State/RC reset (`switch` cases `2, 3, 4, 5`) | `0x09DA` (`264` insns): State/RC reset (`switch` cases `2, 3`) | `0x0ACE` (`262` insns): State/RC reset (`switch` cases `2, 3`) | `0x0AD8` (`264` insns): State/RC reset (`switch` cases `2, 3` + 11 new Task 2 vars) |
| **`PI_Calc()`** | `SUB_07F0` (`277` insns) | `SUB_059E` (`277` insns, identical) | `SUB_08A4` (`277` insns, identical) | `SUB_08AE` (`277` insns, identical) |
| **`RC_Calc()`** | `SUB_0E00` (`172` insns): `Q=0.95`, lead `+20` | `SUB_0BEA` (`172` insns): `Q=0.95`, lead `+20` | `SUB_0CDA` (`179` insns): **DC-offset removal**, `Q=0.94`, lead `+7` | `SUB_0CE8` (`179` insns): **DC-offset removal**, `Q=0.94`, lead `+7` |
| **`Scope_Export()`** | `SUB_0F58` (`36` insns, 4 ch) | `SUB_0D42` (`32` insns, 4 ch) | `SUB_0E40` (`32` insns, 4 ch) | `SUB_0E4E` (`32` insns, 4 ch) |

**Root cause of `Task 4` & `Task 5` removal:** `V6.17` filled `2,012 / 2,048` (`98.2%`) of `L3 SARAM` (only `36` instructions free). To accommodate the `+389`-instruction bidirectional Mix-Load grid-tied controller inside `CLA_TASK2`, SRNE deleted the dead `CLA_TASK4` (`224` insns) and migrated the slower battery DC-DC charger loop (`CLA_TASK5`, `275` insns, `EPwm5.CMPB`) back onto the main 90 MHz C28x FPU (`V6.66:fn_3DEDE0` → `fn_3DF12E` [445 words] + `fn_3DF2EB` [432 words]).

---

## 3. Detailed Functional Changes by Task

### 3.1 `CLA_TASK2` — From Unidirectional PFC (`V6.17`) to 4-Quadrant Grid-Tied Controller (`V6.33+`)

#### `V6.17` (`0x0000..0x035C`, 431 instructions): Unidirectional AC-DC PFC Rectifier Only
1. **Outer DC bus voltage PI** (`ClaRam_854E`, `Vbus_ref [1516]` vs `Vbus [150A]`), executed every PWM cycle, clamped to current limit `CpuToCla_151A`, multiplied by `|sin(θ)|` (`CpuToCla_1502`).
2. **Grid voltage feed-forward:** `3686.4f * (Vbus - |Vgrid * scale|) / Vbus` scaled by a soft-start ramp `ClaRam_8572` (`0..1000`, step `+0.005`/cycle).
3. **Inner inductor current PI** (`ClaRam_855C`, `I_ref` vs `-|I_ac| [1508]`), single-threshold Bus-OVP zeroing (`Vbus >= Vovp [1518]`), output clamped to `[0, 3800]` and scaled by `2240.0f / 4096.0f`.
4. **Full-bridge modulation (`EPwm1` HF leg, `EPwm2` 50 Hz LF leg):**
   - `Vgrid > +150`: `EPwm1.CMPA = duty`, `CMPB = 1`, `EPwm1.AQCSFRC` A=active / B=Low, `EPwm2.AQCSFRC` A=High / B=Low.
   - `Vgrid < -100`: `EPwm1.CMPB = duty`, `CMPA = 1`, `EPwm1.AQCSFRC` A=Low / B=active, `EPwm2.AQCSFRC` A=Low / B=High.
   - `-100 <= Vgrid <= +150`: zero-crossing deadband forces both `EPwm1` and `EPwm2` OFF.

#### `V6.33` → `V6.64` → `V6.66` (`719` → `815` → `820` instructions): Dual-Mode PFC + Bidirectional Mix-Load CSI
`CLA_TASK2` branches on mode flag **`CpuToCla_1529`** (`CpuToCla_1527` in `V6.33`):

- **Branch A (`CpuToCla_1529 != 0`) — Upgraded AC-DC PFC Rectifier:**
  - Decimates the outer DC bus voltage PI (`ClaRam_884A`) by **10×** (`ClaRam_8896 >= 10` → 2 kHz outer loop) with a `1`-unit/step soft Vbus reference ramp.
  - Adds **two-stage soft Bus-OVP derating**: at `Vbus >= Vovp - 50` cuts duty by `0.5×` and decays integrators by `0.98×`; at `Vbus >= Vovp` zeroes duty and decays integrators by `0.90×`.
  - Adds adaptive gain selector (`CpuToCla_1528`: `{0.5, 0.5, 0.3}` vs `{0.8, 0.9, 1.0}`).
  - In `V6.64`/`V6.66`, lowers grid feed-forward constant from `3686.4f` (`V6.17`/`V6.33`) to **`3000.0f`** (clamped `<= 3000.0f`).
- **Branch B (`CpuToCla_1529 == 0`, `V6.66: L_041C..0610`) — Grid-Tied Current-Source Inverter (Mix-Load):**
  - Scales inner current PI gains (`V6.64`/`V6.66`: `Kp *= 0.632126`, `Ki *= 0.0025`).
  - Computes grid voltage feed-forward **`1.08f * Vgrid [1516] * scale [150E] + CpuToCla_1524`**.
  - Regulates **signed bidirectional AC current reference `CpuToCla_1520`**, clamped to **`[-7200, +7200]`**, against measured AC inductor current `CpuToCla_1508` — injecting PV/battery energy into the AC bus in phase with utility power (or drawing seamlessly without relay switching).
  - Normalizes output by DC bus voltage (`out / Vbus [150A]`), clamps `[-1.0, +1.0]`, and multiplies by `2175.0f`.
  - **Synchronous 4-quadrant bridge modulation:** dynamically flips **`EPwm1Regs.AQCTLA`** (`CAU=Set, CAD=Clear` `0x0060` for positive half-cycle vs `CAU=Clear, CAD=Set` `0x0090` for negative half-cycle) and sets **`EPwm2Regs.AQSFRC` `RLDCSF = 0`** so polarity transitions align synchronously to `TBCTR = 0`.
- **Expanded telemetry (`V6.64` / `V6.66`):** exports `11` internal loop states (`ClaToCpu_1484..148E`) in `V6.64` and `12` (`+ClaToCpu_148F = ClaRam_888A`, modulated PWM count) in `V6.66` every switching cycle.

---

### 3.2 `CLA_TASK3` — Off-Grid DC-AC Sine Inverter & Repetitive Controller (`RC`)

- **Core loop (all 4 versions):** `RC_Calc()` → outer AC voltage PI (`810E`/`8116`) → inner inductor current PI (`8100`) with `Vout_ref` feed-forward → DC bus normalization (`out * scale / Vbus`) → `[-1, +1]` clamp → `× 2175.0f` scaling.
- **Carrier & modulation delta (`V6.17` → `V6.33+`):**
  - `V6.17` reads **`EPwm1Regs.TBPRD`** dynamically on every positive half-cycle (`CMPA = TBPRD - |mod|`), matching its variable line-locked carrier frequency.
  - `V6.33`/`V6.64`/`V6.66` drop `EPwm1Regs.TBPRD` reads and switch to the same dynamic **`EPwm1Regs.AQCTLA` + `EPwm2Regs.AQSFRC`** polarity-flip scheme used by `CLA_TASK2`.
- **Repetitive Controller upgrade (`V6.17`/`V6.33` → `V6.64`/`V6.66`):**
  - `V6.17` (`SUB_0E00`) & `V6.33` (`SUB_0BEA`): `N <= 444`, `Q(z) = 0.95`, phase lead **`+20` samples** (`~1.0 ms`), no DC-component subtraction.
  - `V6.64` (`SUB_0CDA`) & `V6.66` (`SUB_0CE8`): adds **cycle-by-cycle DC offset accumulation & subtraction** (accumulates `e[k]` over each 50 Hz cycle, computes `DC_avg = sum / N` on positive zero-crossing `prev < 1e-6 && curr > 1e-6`, and stores `e[k] - DC_avg` into the delay line), reduces `Q(z)` to **`0.94`**, and shortens phase lead from `+20` to **`+7` samples** (`~0.35 ms`) to prevent DC flux drift under half-wave/nonlinear loads.

---

### 3.3 `CLA_TASK4` & `CLA_TASK5` (`V6.17` Only)

- **`CLA_TASK4` (`0x0C40`, 224 insns):** Dual-loop PI controller targeting `EPwm4Regs.CMPA` (clamped to `0.90 × EPwm4Regs.TBPRD`, with two-step Bus-OVP decay `0.95×` / `0.85×`). Confirmed **unreachable** in `V6.17` (`fn_3E1F44` `MIFRC |= 0x08` has zero callers).
- **`CLA_TASK5` (`0x0A1A`, 275 insns):** Bidirectional/adaptive dual-loop PI controller targeting `EPwm5Regs.CMPB` (clamped to `0.95 × EPwm5Regs.TBPRD`, dynamic gain switching on error sign/magnitude). Actively triggered in `V6.17` by `fn_3DE526` → `fn_3E1F56` (`MIFRC |= 0x10`). In `V6.33`–`V6.66`, its logic runs on the main C28x FPU instead (`V6.66:fn_3DEDE0` → `fn_3DF12E` + `fn_3DF2EB`).

---

## 4. Practical Implications for `V6.17` BMS Porting

1. **Zero `CLA1` modifications needed for RS485-2 BMS:** All power-stage loops (`CLA_TASK2`, `CLA_TASK3`, `CLA_TASK5`, `CLA_TASK8`) in `V6.17` remain 100% untouched by the `SCIB` Pylontech port described in [`v617-bms-port-design.md`](./v617-bms-port-design.md).
2. **Reinforces the do-not-cross-flash rule:** Even with `mixload` disabled in user settings, `V6.33`/`V6.64`/`V6.66` alter `CLA_TASK2` PFC feed-forward (`3686.4 -> 3000.0`) & loop decimation (`10x`), alter `CLA_TASK3` `EPwm1.AQCTLA`/`EPwm2.AQSFRC` modulation (dropping dynamic `TBPRD`), and move `EPwm5.CMPB` regulation from `CLA_TASK5` to the C28x FPU while remapping `GPIO8` to `EPWM5A`.
