# SRNE HF4850S80-H DSP Firmware — Cross-Version Evolution & Compatibility (`V6.17` / `V6.33` / `V6.64` / `V6.66`)

> **Scope:** This document compares four SRNE HF4850S80-H DSP application images at assembly level. It covers branch lineage and the identity constants embedded in each image, the functional changes between versions, the hardware-facing configuration (GPIO, ePWM, ADC, clocks, CLA, communication peripherals), and whether one version can be flashed safely in place of another.
> **Images & Reference SHA-256 Digests:**
>
> | Tag | Source / File Name | Size | Functions | Code End | SHA-256 |
> |---|---|---:|---:|---|---|
> | `V6.17` (live dump) | Live `DF20`/`DF21` `app` dump (`0xFFFF` erased gaps) | `229,376 B` | 504 | `0x3E6F7D` | `3678e13bd72c038ba7e78088de26d1b6858b277bd6c8b21f7355fafe1e7ee000` |
> | `V6.17` (vendor `.bin`) | `HF4850S80H_56KW_20220825_2141_V6.17.bin` (`0x0000` padded gaps) | `229,376 B` | 504 | `0x3E6F7D` | `3d8af74f258c1b63ea7ded81d112f6ad2a69d1ffee595d13f2e1cd3a5cce460d` |
> | `V6.33` (vendor `.bin`) | `HF4850S80H_mixload_56KW_20220709_1412_V6.33.bin` | `229,376 B` | 500 | `0x3E70CF` | `1b7e7ce823fcd21f83e565cb998271a024c3b199a4f403ab3b228b78dc216bb5` |
> | `V6.64` (vendor `.bin`) | `HF4850S80H_mixload_20220602_1117__V6.64.bin` | `229,376 B` | 547 | `0x3E96CD` | `b3b6708c7f8f87f15c0def5fc3d07f74df718f8ee8eaf8811a7c7e5a2e9cd7a2` |
> | `V6.66` (vendor `.bin`) | `HF4850S80H_mixload_20220706_1950_V6.66.bin` | `229,376 B` | 549 | `0x3E986B` | `37e6294767073a03e975d3ea8f160bcf96673e3df6d6e591cef82febc0b6f6d5` |
> | `Boot v201` (live dump) | Live `DF20`/`DF21` Sector A `boot` dump (`0x3F4000..0x3F7FFF`) | `32,768 B` | — | — | `affb257a93f5110b00e3dbedc60829f13f426908526be90577eddd779efb8352` |
>
> *Note on `0xFFFF` vs. `0x0000` gaps:* Between the live `V6.17` Flash dump and the vendor `V6.17` `.bin`, all `61,245` active code/data/vector/footer words match bit-for-bit; the remaining `53,443` unallocated Flash gap words are `0xFFFF` (erased NOR Flash) on a factory-programmed unit vs. `0x0000` (zero-padded) in vendor distribution `.bin` files. The same gap-padding difference applies when comparing a live `V6.33`/`V6.64`/`V6.66` dump against its vendor `.bin` digest.
>
> **Companion documents:** `v617-architecture.md` and `v666-architecture.md` in this folder. This document is the cross-version reference. Where its findings differ from the companions, section 9 lists the differences.

## 0. Method & Status Legend

| Tag | Meaning |
|---|---|
| **Confirmed** | Read directly from the disassembly (`all.asm`) or from the raw image words, and cross-checked: instruction bytes, immediates and addresses are quoted. |
| **Inferred** | A semantic interpretation of confirmed code, such as the physical meaning of a constant or the purpose of a function. It is consistent with the evidence but not proven. |
| **Open** | Not resolved from the images alone. Needs a live read-out, a schematic or further reverse engineering. |

**Evidence sources:**
- The pre-computed structural diff (`version_diff_index.txt`).
- The per-version `all.asm`, `index.tsv` and `callgraph.tsv`.
- The raw `.bin` words. Image word `N` maps to address `0x3D8000 + N`.
- A supplementary disassembly of the RAM-resident code region (see below).

**Supplementary RAM disassembly.** The original `all.asm` does not disassemble the RAM-resident code (`.TI.ramfunc`) of `V6.64`/`V6.66`, and covers only a few functions of it for `V6.17`/`V6.33`. That region was therefore disassembled separately (Ghidra 12.2, `TMS320C28x:LE:32:default`, base `0xA000`), with no undecoded gaps. RAM addresses below (`0xAxxx`) refer to that disassembly.

**Addressing conventions:**
- `DP:off` is a C28x data-page-relative variable: address `DP×64 + off`. For example, `3DD:0x10` is RAM `0xF750`.
- `base+N` is the Modbus register mirror. `base` is `0xDCC0` in `V6.17` and `0xE780` in `V6.33`/`V6.64`/`V6.66`.

---

## 1. Identity Matrix & Branch Lineage

### 1.1 Embedded identity

| Item | `V6.17` | `V6.33` | `V6.64` | `V6.66` | Status |
|---|---|---|---|---|---|
| Firmware version written to the info block | `#0x269` = 617 @ `0x3DFC41` | `#0x279` = 633 @ `0x3DF094` | `#0x298` = 664 @ `0x3E170B` | `#0x29A` = 666 @ `0x3E1886` | **Confirmed** |
| `__DATE__ __TIME__` string | `"Aug 25 2022 20:42:56"` @ `0x3E5A13` | `"Jul  9 2022 14:00:40"` @ `0x3E5905` | `"Jun  2 2022 11:16:45"` @ `0x3E7D57` | `"Jul  6 2022 19:50:24"` @ `0x3E7EDB` | **Confirmed** |
| File name tag | `56KW` | `mixload_56KW` | `mixload` | `mixload` | **Confirmed** |
| Boot version source | word `0x3F4F00` (bootloader sector, value `201` on the live unit) | same | same | same | **Confirmed** |
| Control version / product type constants | 200 / 4 | 200 / 4 | 200 / 4 | 200 / 4 | **Confirmed** |
| Modbus RAM mirror base (`reg 0x000A`) | `0xDCC0` | `0xE780` | `0xE780` | `0xE780` | **Confirmed** |
| Model codes tested (register `0xE116` = `base+0x102`) | 20, 21, 22, 23, 24 | 20, 21, 22, 23, 24 | 20–24 **+ 26** | 20–24 **+ 26** | **Confirmed** |
| Rating codes tested (register `0xE118` = `base+0x104`) | `56` | `56` | `65`, `0x24` = 36 | `65`, `36` (more uses) | **Confirmed** |
| eCAN-A / SCI-B drivers | absent | absent | present | present | **Confirmed** |
| CLA program image (flash → RAM `0x9000`) | `0x3D8002..0x3D8FBA` (2012 CLA instructions) | `..0x3D8DAC` (1749) | `..0x3D8EAA` (1876) | `..0x3D8EB8` (1883) | **Confirmed** |
| RAM functions (flash → RAM `0xA000`) | `0x3E5AB4..0x3E6947` (3731 w) | `0x3E5994..0x3E69D0` (4156 w) | `0x3E7E14..0x3E8EF1` (4317 w) | `0x3E7F98..0x3E9084` (4332 w) | **Confirmed** |

**Copy-loop evidence (`V6.17`), Confirmed.** The boot code copies both regions with the same routine:
- RAM functions: `0x3E2766 MOVL XAR5,#0x3e5ab4`, `0x3E2768 MOVL XAR4,#0x3e6947`, destination `0x3E276F MOVL XAR4,#0xa000`, call `LCR 0x3e3df4`.
- CLA program: `0x3E2773 MOVL XAR5,#0x3d8002`, `0x3E2775 MOVL XAR4,#0x3d8fba`, destination `0x3E277B MOVL XAR4,#0x9000`, same call.

The `V6.66` equivalent is at `0x3E4D67`.

**The `0x3D8000..0x3D8FFF` "table diffs" are CLA program changes, not data tables (Confirmed).** That region holds 32-bit CLA instructions: `0x7FA00000` = `MNOP`, `0x75C0xxxx` / `0x7600xxxx` = `MMOV32` stores and loads, `0x799Fxxxx` = branch. The region-to-region similarity (SequenceMatcher over 32-bit instructions) is:

| Pair | Ratio |
|---|---:|
| `V6.64`→`V6.66` | 0.985 |
| `V6.33`→`V6.64` | 0.602 |
| `V6.33`→`V6.66` | 0.599 |
| `V6.17`→`V6.33` | 0.448 |
| `V6.17`→`V6.64` | 0.378 |
| `V6.17`→`V6.66` | 0.377 |

### 1.2 Why `V6.17` has a later date than `V6.33` and `V6.66`

- **Confirmed:** the build order by date is `V6.64` (02 Jun) → `V6.66` (06 Jul) → `V6.33` (09 Jul) → `V6.17` (25 Aug 2022). Version numbers therefore do not follow build order.
- **Inferred:** the middle digit selects a **source branch**, not a release sequence. Each line was maintained in parallel:
  - `6.1x`: the plain "56KW" line.
  - `6.3x`: "mixload 56KW".
  - `6.6x`: "mixload", with BMS communication.
- **Inferred:** `V6.17` is a **late maintenance build of the oldest code line**. Evidence for this:
  1. `V6.17` keeps a different RAM layout: Modbus mirror at `0xDCC0`. All three other builds use `0xE780`.
  2. Its CLA program is the most divergent (0.38–0.45 similarity).
  3. It lacks code that `V6.33` shares with the `6.6x` line:
     - the battery-voltage threshold function (`V6.33 0x3E01EA` ≈ `V6.64 0x3DE763`);
     - the strings `Toinvfail` / `Toinvfail2` / `waitphlck.` / `toInv.` / `ok4Chg`;
     - CPU-side filter-coefficient tables.
  4. It keeps older items that the others dropped: `SendPowerOn.` @ `0x3E5A5E` and `Swerr` @ `0x3E50A6` (only in `V6.17`), and `lpljeb` / `txtrli` (only in `V6.17`/`V6.33`).
- **Inferred:** `V6.33` sits structurally **between** `V6.17` and `V6.6x`. It shares the newer RAM layout, state-machine strings and CLA style with `V6.6x`, but lacks the BMS communication stack and model 26.
- **Confirmed (strings):**
  - `V6.33` uniquely carries `sw2Wait` @ `0x3E4C2E`, `SwInvWaitPoint` @ `0x3E4C3E` and `invSuccessful` @ `0x3E4C4E`.
  - `V6.17`, `V6.64` and `V6.66` carry `SwLineWaitPoint` (`0x3E5086` / `0x3E748C` / `0x3E7610`).
- **Inferred:** these strings mark an experimental line-to-inverter transfer sequence in the `6.3x` "mixload" line.

### 1.3 Model codes, rated power and voltage class

Register addresses below follow from the Modbus block map in section 1.4 (**Confirmed** arithmetic): `base+0xEC` = `0xE100`, `base+0x11E` = `0xE200`.

| Register | Mirror | Usage in firmware | Status |
|---|---|---|---|
| `0xE116` | `base+0x102` | Model code; the live unit reports 20 | **Confirmed** mapping; meaning **Inferred** |
| `0xE117` | `base+0x103` | Sub-variant; tested `== 9` in `V6.64` only | **Confirmed** |
| `0xE118` | `base+0x104` | Rating code; tested against 56 (`V6.17`/`V6.33`), 65 and 36 (`V6.6x`) | **Confirmed** |

- **Inferred:** the `0xE118` rating code is power in 0.1 kW: 56 = 5.6 kW, 65 = 6.5 kW, 36 = 3.6 kW. This matches the `56KW` file tag.
- **Open:** the live unit's nameplate (5 kVA / 5 kW) and the `0xE118` value have not been correlated yet.

**Model → power ceiling table.** Functions: `V6.17 fn_3D946E`, `V6.33 fn_3D9482`, `V6.64`/`V6.66 fn_3D955D`. Each writes a watt value (RAM `39B:0xE` in `V6.17`, `0x20` in newer builds) plus a Q12 scale factor.
- **Confirmed:** the constants and branches below.
- **Inferred:** that the value is the output/inverter power ceiling in W.

| Model (`0xE116`) | `V6.17` | `V6.33` | `V6.64` / `V6.66` |
|---|---|---|---|
| 20 / 24 | `0xE118==56` → **6000**, else 5500; factor 1.0; aux `0x1543`, `XAR4=0x16BB` | as `V6.17`, but `XAR4=0x19A4` | **5500 only**; the `==56 → 6000` branch is removed |
| 21 | 5500, factor 1.0 | 5500, factor **0.8** (`0xCCC`) | **4000** (`0xFA0`), aux `0x14AB`, `XAR4=0x1155` |
| 22 | 4200, factor 1.0, aux `0x1346` | 4200, factor **0.8** | 4200 |
| 23 | 3500, factor 0.65 (`0xA66`) | same | 3500 |
| 26 | — | — | **new**: `0xE118==65` → **6500** (`0x1964`), else 5500 |

**Output-voltage validation:** `V6.17 0x3DFD1F`, `V6.33 0x3DF172`, `V6.64 0x3E17E9`, `V6.66 0x3E1964`.
- **Confirmed:** model `0x1A` (26) is added to the 230 V class list in `V6.64`/`V6.66`.
- **Inferred:** model 26 is a new 6.5 kW power-stage variant, supported only by the `6.6x` line.

### 1.4 Modbus register map — identical in all four (Confirmed)

The block-dispatch function (130 w) is `V6.17 fn_3DAE32`, `V6.33 fn_3DBD36`, `V6.64 fn_3DBFAA` and `V6.66 fn_3DBFF1`. It maps RAM windows to register blocks with identical sizes in all versions:

| Register block | Words | `V6.17` RAM | `V6.33`/`V6.64`/`V6.66` RAM |
|---|---:|---|---|
| `0x000A..0x0059` | 80 | `0xDCC0..0xDD0F` | `0xE780..0xE7CF` |
| `0x0200..0x0225` | 38 | `0xDD10..0xDD35` | `0xE7D0..0xE7F5` |
| `0xDF00..0xDF0D` | 14 | `0xDD36..0xDD43` | `0xE7F6..0xE803` |
| `0xDF20..0xDF87` | 104 | `0xDD44..0xDDAB` | `0xE804..0xE86B` |
| `0xE100..0xE131` | 50 | `0xDDAC..0xDDDD` | `0xE86C..0xE89D` |
| `0xE200..0xE21B` | 28 | `0xDDDE..0xDDF9` | `0xE89E..0xE8B9` |
| `0xF000..0xF04D` | 78 | `0xDDFA..0xDE47` | `0xE8BA..0xE907` |

Range-check immediates (`#0xdf00`, `#0xdf20`, `#0xdf39`, `#0xe100`, `#0xe200`) occur the same number of times in every version.

- **Confirmed:** no Modbus register block was added, removed or resized between versions.
- **Inferred:** the EW11 bridge contract (`0xE204` write; telemetry reads) is version-independent.
- **Confirmed:** register **`0xE216`** (`base+0x134`) is referenced only by `V6.64`/`V6.66` (12 references each, 0 in `V6.17`/`V6.33`). It selects the BMS CAN profile (section 4.2).

---

## 2. `V6.17` ↔ `V6.33` (both "56KW")

Structural summary from the diff index (**Confirmed**):
- 402 modified matched functions.
- 22 functions only in `V6.17`; 19 functions only in `V6.33`.
- The largest modifications are:
  - RAM control function `0xA0BB` (flash load address `0x3E5B6F` → `0x3E5A4F`, +209 w);
  - the ADC ISR (`0xA568` → `0xA656`);
  - `0x3E0407` → `0x3DFE62`, `0x3DBA48` → `0x3DAC15`, `0x3DB0D0` → `0x3DA1E4`.

Remember that `V6.33` was built **before** `V6.17`. "Added in `V6.33`" therefore means "present in the 6.3x line but not in the 6.1x line".

| # | Change | `V6.17` | `V6.33` | Status |
|---|---|---|---|---|
| 1 | **GPIO8 pin function** | GPIO input, pull-up disabled (`0x3E285F OR @0xc,#0x100` GPAPUD bit 8; `0x3E288B AND @0x7,#0xfffc` GPAMUX1 GPIO8 = 0) | EPWM5A output (`0x3E2719 AND @0xc,#0xfeff`; `0x3E2745..47` GPAMUX1 GPIO8 = 1) | **Confirmed** |
| 2 | **Grid-synchronous switching period (EPWM1/2/8 `TBPRD`)** | `fn_3DAF73`: TBPRD written at runtime, clamped to **[1500, 2813]** (`0x3DB0B0` / `0x3DB0B8`) | `fn_3DA0E6`: clamped to **[2074, 2813]** (`0x3DA188` / `0x3DA190`). Written at `0x3DA19C/9F` (EPWM1/2) and `0x3DA1A7` (EPWM8 = 2×TBPRD−1) | **Confirmed** |
| 3 | **Frequency-tracking window by output frequency and AC input range** | Fixed classification only: 40.00–54.50 Hz and 55.50–70.00 Hz (`fn_3E1C8F` @ `0x3E1C95`: `#0xfa0`, `#0x154a`, `#0x15ae`, `#0x1b58`; the same classifier survives as `V6.33 fn_3E1F03`) | New window in `fn_3DA0E6` (`0x3DA110..0x3DA176`), keyed on `0xE209` (`base+0x127`) and `0xE20B` (`base+0x129`); see below | **Confirmed** code; **Inferred** meaning |
| 4 | **Battery-voltage threshold logic** | absent | `fn_3E01EA` (156 instructions) with 4100 / 4400 / 4500 / 3600 / 3900 / 3800 / 3700 / 4300 | **Confirmed**; **Inferred** 0.01 V units on a 48 V bus |
| 5 | **Model table factors** | models 21/22 factor 1.0 | models 21/22 factor 0.8 (`0xCCC`); model 20/24 aux pointer `0x16BB` → `0x19A4` | **Confirmed** |
| 6 | **Filter/regulator coefficient storage** | CPU writes coefficient sets into CLA data RAM `0x8C00..0x8C64` through the CPU→CLA message RAM `0x1411`/`0x1426` (`fn_3DE734`, `fn_3DDEF1`, `fn_3DE83C`, `fn_3DDFD3`; parameter indices `0x9D..0xA0`, `0xAB..0xAE`) | Same parameter indices stored in CPU RAM `0xF29C..0xF352` (`fn_3DF664`, `fn_3E00AE`, `fn_3DF72F`, `fn_3E016A`) | **Confirmed** addresses; **Inferred** that the computation moved from CLA to CPU |
| 7 | **CLA program** | 2012 instructions; writes `EPWM1.TBPRD`, `EPWM4.TBPRD` and `EPWM5.TBPRD` once each; no `EPWM1.AQCTLA` / `EPWM2.AQSFRC` writes | 1749 instructions; no `TBPRD` writes; 8 × `EPWM1.AQCTLA` and 4 × `EPWM2.AQSFRC` writes | **Confirmed**; **Inferred** different full-bridge switching scheme |
| 8 | **Charge-current management** | `fn_3DEA33` (`0xE205` / `0xE20A` mirrors `base+0x123` / `0x128`; 2400 / 2280 / 1100 / 5500) | rewritten as `fn_3E02D7` with the same constants | **Confirmed**; behavioural delta **Open** |
| 9 | **Line↔inverter transfer state machine** | strings `SwLineWaitPoint`, `Swerr`, `SendPowerOn.` | `sw2Wait`, `SwInvWaitPoint`, `invSuccessful`, `Toinvfail(2)`, `waitphlck.`, `toInv.`, `ok4Chg` | **Confirmed** strings; **Inferred** that the 6.3x line added a phase-lock wait (`waitphlck`) before transfer |
| 10 | **Debug GPIO** | GPIO36/38 `GPBSET` used (same set as `V6.33`) | same; GPIO26 toggled in the ADC ISR | **Confirmed** |

**Item 3 detail: the `V6.33` frequency window.**
- **Confirmed:** values are in 0.01 Hz. The code is at `0x3DA117` (`#0x1770`), `0x3DA125` (`#0x1964`), `0x3DA12D` (`#0x157c`), `0x3DA136` (`#0x1b58`), `0x3DA13E` (`#0x1388`), `0x3DA158`, `0x3DA160` (`#0x1194`), `0x3DA169`, `0x3DA171` (`#0xfa0`).

| `0xE209` (output frequency) | `0xE20B == 1` (UPS) | `0xE20B != 1` (APL) |
|---|---|---|
| 6000 (60 Hz) | 55.00–65.00 Hz | 50.00–70.00 Hz |
| 5000 (50 Hz) | 45.00–55.00 Hz | 40.00–60.00 Hz |

- **Inferred:** `0xE209` is the output frequency in 0.01 Hz.
- **Confirmed:** the repository register map lists `0xE20B` as the AC input range (0 = APL, 1 = UPS).
- **Inferred:** `V6.33` makes the grid-frequency tracking/acceptance window depend on the APL/UPS setting. `V6.17` uses a fixed window.

**Switching frequency.** At SYSCLK = 90 MHz in up-down mode, f_sw = 45 MHz / TBPRD (**Inferred**):
- `V6.17` may move the inverter switching frequency between 16.0 and 30.0 kHz.
- `V6.33` limits it to 16.0–21.7 kHz.

**Net assessment (Inferred).** `V6.33` is a mix-load / transfer-logic line that adds:
- APL/UPS-dependent frequency windows;
- a phase-locked transfer state;
- battery-voltage hysteresis tables;
- model-21/22 derating to 0.8.

It also drives an extra PWM output (EPWM5A on GPIO8). `V6.17`, built 6 weeks later on the older line, **does not** contain these features. It deliberately parks GPIO8 as a non-pulled input.

---

## 3. `V6.64` → `V6.66` (complete list)

Structural summary (**Confirmed**):
- 428 matched functions. Every entry with `sim=1.00` and `Δ=0` in the diff index is relocation only.
- 1 new function: `fn_3DE717`.
- Several MOD entries (`0x3DF94B`→`0x3DEBD2`, `0x3DF385`→`0x3DE525`, `0x3DC30B`/`0x3DC2DA`, `0x3DDAEE`/`0x3DDAAE`, `0x3E4F9D`/`0x3E4F7B`, `0x3DAEA4`) differ only by data-page reloads, jump-table order or literal-pool position.

Every functional change found:

| # | Location (`V6.64` → `V6.66`) | Change | Status |
|---|---|---|---|
| 1 | info init `fn_3E15B4` → `fn_3E1713` | Version `0x298` → `0x29A`. Clears `base+0x78` (= register `0xDF02`) and calls `fn_3E16F8(0xDF02, 1)` twice (`0x3E17CF..0x3E17D9`, `0x3E1802..0x3E180E`) | **Confirmed**; purpose of `0xDF02` **Open** |
| 2 | PI regulator `fn_3DB108` → `fn_3DB116` | `V6.64` clamps the output to **3000 (model 21) / 5000 (others)** (`0x3DB184..0x3DB1AA`). `V6.66` replaces this with a float path: input × 2.19780e-4, clamped **0..6000** (`0x1770` @ `0x3DB1CD`), × 16.918, plus a 100-unit slew limiter (state pointers `0xF222`/`0xF20E` in `3C7:0x10`), 200- and 30-tick debounce (`0xC8` / `0x1E`), and a stack frame | **Confirmed**; **Inferred** a power-reference ramp |
| 3 | PI gains (same function) | `V6.64` takes Kp/Ki from `0xDF60`/`0xDF61` (`base+0xC4`/`0xC5`) when flag `3DD:4` bit 2 is set. `V6.66` always uses `3C8:0x33`/`0x34` | **Confirmed** |
| 4 | init `fn_3DAE10` → `fn_3DAE24` | `3C8:0x33`/`0x34` become fixed **3096 / 2000** (`0xC18` / `0x7D0`) instead of copies of `0xDF60`/`0xDF61`. Four limits `3C8:0x2F`, `0x31`, `0x1B`, `0x1D` raised **5000 → 6000** | **Confirmed** |
| 5 | **new** `fn_3DE717` (218 w), called from `fn_3DE955` @ `0x3DE9E5` when `3DD:0x10` bit 6 is set | Limiter that outputs a Q12 per-unit factor: **0.65** (`0xA66`) for model 21, **1.0** for model 26 with `0xE118==0x41`, **0.9** (`0xE66`) otherwise. Uses 400- and 50-tick timers and ×100 scaling | **Confirmed** constants; **Inferred** derating limiter (the companion `V6.66` doc calls it thermal PV derating; input quantity **Open**) |
| 6 | `fn_3DA8D9` → `fn_3DA8DD` (2 places: `0x3DA8F9`, `0x3DA9CC`) | Condition `0xE117 == 9` replaced by `0xE118 == 0x24 (36) && 0xE116 == 21` | **Confirmed**; **Inferred** re-keying of a 3.6 kW model-21 variant |
| 7 | `fn_3DD30D` → `fn_3DD354` | Bit-9 test of `3DD:0x10` removed. New gating: if `3DB:0xE == 4` require `3DA:0x22 ≥ 50`; if `== 2` require `3DA:0x22 < 35` | **Confirmed** |
| 8 | battery thresholds `fn_3DE763` → `fn_3DEFA6` | If `3DD:0x10` bit 7 is set: `3DB:0x1B = 4450`, `3DB:0x1A = 4550`, then skip the table | **Confirmed**; **Inferred** fixed 44.5 / 45.5 V thresholds for one battery mode |
| 9 | RAM comparator `0xAA38` → `0xAA41`/`0xAAAA` | Threshold compare of `3DB:0x1A` vs `3BB:0x3A` gains `+50` on the set path (`ADDB AL,#0x32` @ `0xAA83`). This gives symmetric ±50 hysteresis instead of the asymmetric `V6.64` logic | **Confirmed**; **Inferred bugfix** |
| 10 | flag word `3DD:0x10` (`fn_3E208B`→`fn_3E2206` CAN logic; `fn_3D9E2A`) | Bits renumbered 12→11, 11→10, 10→9. `fn_3D9E2A` also sets `3DD:0xD = 2` | **Confirmed** |
| 11 | `fn_3DAEF7` → `fn_3DAEFE` | Uses `0.9 × var@0x16` (`0x3F666666`) instead of `var@0x14` directly | **Confirmed** |
| 12 | RAM control `0xA0B6` | New CPU→CLA message: `3BB:0x34` → float → `0x152C`. The `TBIT 3DD:0xE` bit-8 gate is ORed with `3DD:0x10` bit 6 | **Confirmed** |
| 13 | RAM ADC ISR `0xA66C` | Offset subtraction changed from the constant `ADD #0xF802` (−2046) to `SUB AL,@0x18` (a run-time calibrated offset) | **Confirmed**; **Inferred bugfix**: ADC zero-offset calibration |
| 14 | CLA program (22 hunks, ratio 0.985) | CLA data variables shift (`0x1490..0x1493` → `0x1493..0x1497`; `0x152C` → `0x1534`). Two short blocks inserted (`0x3D841E`, `0x3D865C`, `0x3D8AEA`). One 7-instruction block moved from `0x3D8E42` to `0x3D8E7A`. Branch offsets are adjusted | **Confirmed**; **Inferred** CLA side of items 12/13 |

**Net assessment (Inferred).** `V6.66` is a surgical tuning release:
- It raises internal power-reference limits from 5000 to 6000.
- It decouples PI gains from the Modbus registers `0xDF60`/`0xDF61`.
- It adds a model-dependent derating limiter and ADC offset calibration.
- It fixes a hysteresis asymmetry.

It has no pinout, PWM, ADC-channel or Modbus-map changes.

---

## 4. `V6.17`/`V6.33` vs `V6.64`/`V6.66` — the "+45 functions / +10 k words"

Diff index: `V6.33`→`V6.66` has 65 functions only in `V6.66`; `V6.17`→`V6.66` has 80 (**Confirmed**). They fall into these groups:

### 4.1 Groups of added functions

| Group | Representative `V6.66` functions | Evidence | Status |
|---|---|---|---|
| **eCAN-A driver** | `fn_3E1C24` (init, 549 w), `fn_3E1E57`, `fn_3E1E9F`, `fn_3E1F6C`, `fn_3E1F90`, `fn_3E1FA1` (RX, 492 w), `fn_3E218D` (`V6.64`: `fn_3E1AA9`, `fn_3E1CDC`, `fn_3E1D24`, `fn_3E1DF1`, `fn_3E1E15`, `fn_3E1E26`, `fn_3E2012`) | Only versions that touch `0x6000..0x61FF`. Init programs CANMC/CANBTC (`0x6014`/`0x6016`) and all 32 mailboxes (`0x6100+`) | **Confirmed** |
| **CAN profile selection** | `fn_3E5786` → `fn_3E1E49` → `fn_3E1C24` | `0xE216` (`base+0x134`) `== 0x10` → profile A, else profile B (section 4.2) | **Confirmed** |
| **RS485 ASCII BMS protocol (SCI-B)** | `fn_3E1020` (frame builder), `fn_3E0942`, `fn_3E2905` (dispatcher keyed on `base+0x134`, command bytes `0xAA..0xBD`), `fn_3E2F44` (SCI-B) | Builder writes `'~'` (`0x7E`), `'2'`, `'0'` and hex nibbles through the table `"0123456789ABCDEF"` @ `0x3E7F04`; SCI-B (`0x7750..`) is touched only in `V6.64`/`V6.66` | **Confirmed** code; **Inferred** Pylontech-style "~20…" RS485 BMS protocol |
| **BMS data handling** | `fn_3E0A7E` (1260 w), `fn_3E11F3` (1033 w): long bit-mask sequences; `fn_3E2206` (calls `fn_3E57D9`, `fn_3E2905`); `fn_3E25D3`, `fn_3E24C2` | Alarm/flag packing and BMS-online logic | **Inferred** |
| **Model 26 / extended power table** | `fn_3DA3B6` (6500 / 7000 / 6000 / 5500 / 4500 / 4000 with `0xE209` / `0xE20B`), `fn_3DB219` | Successor of `V6.33 fn_3DA0E6`'s frequency window, without the `TBPRD` writes | **Confirmed** |
| **Battery / charge logic** | `fn_3DF12E` (≈ `V6.33 fn_3E02D7`: 2400 / 2280 / 1100 / 5500), `fn_3DF2EB` + `fn_3DED11` (EPWM5 CMP, float 2453 / 4096 constants) | Charger PWM (EPWM5) control rewritten | **Inferred** |
| **Model auto-configuration** | `fn_3D9A38` (533 w; model switch @ `0x3D9C06..0x3D9C1A`) | Sets per-model limits, and `EPWM4.TBPRD = 2250` for models 20/22/24/26 (section 5.2) | **Confirmed** |
| **Misc. GPIO helper** | `fn_3E49F8` | `GPASET` bit 14 / `GPADAT` bit 14, an existing GPIO14 output | **Confirmed** |

### 4.2 CAN profiles (Confirmed values; Inferred meaning)

Profile setup is in `fn_3E5786`. The descriptor word holds BRP in bits 7..14, TSEG2 in bits 0..2, TSEG1 in bits 3..6, and an extended-ID flag in bit 15. It is copied into CANBTC at `0x3E1C4E..0x3E1C64`.

| | Profile A (`0xE216 == 0x10`) | Profile B (otherwise; code `0x11`) |
|---|---|---|
| Code | `0x3E579A..0x3E57B4` | `0x3E57B8..0x3E57D2` |
| BRPREG / TSEG1REG / TSEG2REG | 7 / 10 / 2 → 15 TQ/bit | 4 / 7 / 2 → 12 TQ/bit |
| Identifier type | extended 29-bit (bit 15 set) | standard 11-bit |
| Mailbox count | 4 | 7 |
| ID table | `0x3E7F61`: `0x0004, 0x0201, 0x0202, 0x0203` | `0x3E7F42`: **`0x305, 0x359, 0x351, 0x355, 0x356, 0x35C, 0x305`** |

- **Inferred:** profile B is the widely used Pylontech-compatible low-voltage CAN BMS protocol:
  - `0x351` charge/discharge limits;
  - `0x355` SOC/SOH;
  - `0x356` voltage/current/temperature;
  - `0x359` alarms;
  - `0x35C` request flags;
  - `0x305` inverter heartbeat.
- **Open:** profile A is an unidentified extended-ID protocol.
- **Open (bit rate):** with SYSCLK = 90 MHz and the eCAN clock at SYSCLK/2, these settings give 750 kbit/s (B) and 375 kbit/s (A).
  - That conflicts with the 500 kbit/s expected for the Pylontech IDs.
  - The 2:1 ratio between profiles is confirmed. The absolute rate needs a bus capture.
- **Confirmed:** SYSCLK = 90 MHz is what the firmware assumes. `ConfigCpuTimer` is called with `90.0f` (`#0x42b4` @ `0x3E4D94` / `0x3E4D9C`). The PLL is set to ×9/2 (`0x3E5606..0x3E5608`), with the external crystal oscillator selected in `fn_3E574D`.

### 4.3 What the extra code is NOT

| Possible explanation | Finding | Status |
|---|---|---|
| A different LCD/display protocol | SCI-A remains the only other UART | **Confirmed** |
| Parallel-operation control | No parallel-operation strings or extra PWM-sync peripherals were found. eCAN is used with BMS-style IDs | **Inferred** |
| A new MPPT/PFC power stage | ePWM module count and allocation are unchanged (section 5.2) | **Confirmed** |
| Different ADC channels | ADC SOC/channel configuration is identical (section 5.3) | **Confirmed** |
| Different GPIO mux | The mux is identical to `V6.33`, including GPIO8 = EPWM5A (section 5.1) | **Confirmed** |

---

## 5. Hardware-Facing Configuration Comparison

### 5.1 GPIO

**GPIO init functions:** `V6.17 fn_3E283D`, `V6.33 fn_3E26F7`, `V6.64 fn_3E4CBF`, `V6.66 fn_3E4E43`. They are called right after the CLA/RAM-function copy, for example `V6.17 0x3E2781`.

| Pin | `V6.17` | `V6.33` | `V6.64` / `V6.66` | Status |
|---|---|---|---|---|
| GPIO0..7 (EPWM1A..4B) | ePWM, pull-up on | same | same | **Confirmed** |
| **GPIO8** | **GPIO input, pull-up off** | **EPWM5A** | **EPWM5A** | **Confirmed** |
| GPIO9 (EPWM5B), GPIO10/11 (EPWM6) and all other mux/dir/pull-up bits | identical | identical | identical | **Confirmed** |
| Runtime flash `GPxSET`/`GPxCLEAR`/`GPxDAT` bit set | baseline | identical to `V6.17` | lacks `GPBSET` bits 4/6 (GPIO36/38) | **Confirmed** |
| RAM-resident GPIO use (ADC ISR `GPBSET`/`GPBCLEAR`, control `GPBDAT.H`) | identical | identical | identical | **Confirmed** |

eCAN and SCI-B pins are muxed **identically in all four versions**, even though only `V6.6x` uses those peripherals (**Confirmed**: GPIO mux identical apart from GPIO8). **Inferred:** all four images target the same control-board pinout, and the CAN/RS485-2 hardware is physically present on every board.

### 5.2 ePWM

**ePWM init functions:** `V6.17 fn_3E0670`, `V6.33 fn_3E0548`, `V6.64 fn_3E36DD`, `V6.66 fn_3E3861`. Each contains 194 immediate register writes.

| Setting | `V6.17` | `V6.33` | `V6.64` / `V6.66` | Status |
|---|---|---|---|---|
| Count mode / clock prescale | up-down, TBCLK = SYSCLK | same | same | **Confirmed** |
| EPWM1/2/7 TBPRD (init) | 2250 | 2250 | 2250 | **Confirmed** |
| EPWM3/5/6 TBPRD | 1125 | 1125 | 1125 | **Confirmed** |
| **EPWM4 TBPRD (init)** | **2250** (`0x3E07D1`) | **2250** (`0x3E06A9`) | **1125** (`V6.64 0x3E383E`, `V6.66 0x3E39C2`) | **Confirmed** |
| EPWM4 TBPRD (runtime) | written by the CLA (value **Open**) | not written | CPU writes **2250** @ `0x3D9A88` only for models 20/22/24/26; models 21/23 keep 1125 | **Confirmed** |
| Dead-band RED/FED, EPWM1/2/4 | `0x87` = 135 cycles (1.5 µs) | same | same | **Confirmed** |
| EPWM1/2/8 TBPRD runtime modulation | yes, [1500, 2813] (`fn_3DAF73`) | yes, [2074, 2813] (`fn_3DA0E6`) | **none** (no direct CPU/RAM/CLA write after init) | **Confirmed** for direct addressing |
| CLA action-qualifier writes | none on `EPWM1.AQCTLA` / `EPWM2.AQSFRC` | 8 / 4 | 12 / 4 | **Confirmed** |
| Trip-zone / AQCSFRC handling (RAM `0xA963`, `0xA9C2`, `0xAA06`, `0xAA4B`, `0xAB7F` and equivalents) | same register sets | same | same | **Confirmed** |

**Inferred:** for the live model code 20, `V6.6x` ends up with the same EPWM4 period as `V6.17` (2250) once `fn_3D9A38` has run. The 1125 init value applies only before model detection and to models 21/23.

**Inferred:** the main inverter bridge (EPWM1/2) moves from a grid-frequency-locked variable switching period (6.1x/6.3x) to a fixed 20 kHz carrier (6.6x). Grid synchronisation in 6.6x presumably uses a software PLL. That is a control-algorithm change, not a hardware change.

### 5.3 ADC, clocks, CLA, communication peripherals

| Item | All four versions | Status |
|---|---|---|
| ADC configuration (SOC/channel/trigger/ACQPS) | identical | **Confirmed** |
| RAM ADC ISR (`0xA568` / `0xA656` / `0xA662` / `0xA66C`) | 28 `ADCRESULT` reads each | **Confirmed** |
| ADC offset in the ISR | constant −2046 in `V6.17`/`V6.33`/`V6.64`; calibrated variable in `V6.66` | **Confirmed** |
| PLL / SYSCLK | ×9/2, crystal, firmware timer base 90 MHz | **Confirmed** |
| Peripheral clock enables (PCLKCR0/1) | identical: HRPWM, ADC, I2C, SPI-A/B, SCI-A/B, McBSP, eCAN-A, ePWM1–8 | **Confirmed** |
| SCI-A use | `V6.17` `fn_3DA2F0` / `0x3E1117` / `0x3E113B`; `V6.33` `fn_3DB1F1` / `0x3E0C0E` / `0x3E0C32`; `V6.66` `fn_3E2EE9` / `fn_3E2F0D` | **Confirmed** |
| SCI-B / eCAN-A use | only `V6.64` / `V6.66` | **Confirmed** |

---

## 6. Compatibility Matrix & Flash-Safety Verdict

### 6.1 Hardware-level compatibility (assuming the live unit runs `V6.17` on its native board)

The live unit reports App 617, Boot 201, Control 200, model 20, so it runs `V6.17` (**Confirmed** from repository live readings).

| Aspect | `V6.33` on `V6.17` hardware | `V6.64` / `V6.66` on `V6.17` hardware |
|---|---|---|
| MCU, clock, flash layout, bootloader header (`0x1234 0x5678` @ `0x3D8000`, entry `0x3D9000`) | same | same |
| Modbus map / EW11 bridge | identical | identical |
| GPIO pinout | **differs on GPIO8**: drives EPWM5A where `V6.17` keeps a non-pulled input | **differs on GPIO8** (same as `V6.33`) |
| ePWM frequencies | same init; different bridge-period tracking range (1500 → 2074 lower clamp) | EPWM4 1125 until model detection; EPWM1/2 fixed 20 kHz (no line-locked period) |
| Dead-band / trip-zone | same | same |
| ADC channel map and scaling | same | same (`V6.66` adds offset calibration) |
| Power ceiling, model 20 | 6000 W if `0xE118==56`, else 5500 | **5500 W fixed**; `V6.66` raises internal regulator limits 5000 → 6000 |
| Battery / charge logic | new threshold tables (36–45 V) | new tables + BMS comms (inactive unless configured) |
| CLA program | rewritten (0.45 similarity) | rewritten (0.38 similarity) |
| RAM layout / NV defaults | different mirror base; **EEPROM-stored settings layout Open** | same as `V6.33` |
| **Risk level** | **Medium**; GPIO8 hardware role **Open** | **Medium-High**: control law, PWM scheme and limits differ; BMS comms unused |

### 6.2 Verdict

1. **Confirmed:** no version changes the ADC channel map, dead-band, PWM module allocation, clock tree or the GPIO mux of any power-switch pin except GPIO8.
   - **Inferred:** all four images target the **same DSP control-board family**. None was built for a fundamentally different board.
2. **Inferred:** the main differences lie in the *power-stage control law*:
   - line-locked vs fixed carrier;
   - the CLA switching scheme;
   - limits;
   - model tables.

   These can still stress or trip the power stage if the firmware's model/rating assumptions do not match the actual stage.
3. **Open, highest-priority hardware question:** GPIO8 / EPWM5A.
   - `V6.17` (the most recently built image, and the one installed at the factory on this unit) deliberately does **not** route EPWM5A to the pin.
   - If the `V6.17` board uses GPIO8 for something else, or EPWM5A drives a switch that is absent or reworked on this board revision, then `V6.33`/`V6.6x` would drive that net with a 40 kHz PWM.
4. **Recommendation:**
   - **Do not cross-flash** `V6.33`, `V6.64` or `V6.66` onto the live unit.
   - Re-flashing `V6.17` itself (same image) is the only low-risk option.
   - Any DSP re-flash is outside the EW11 firmware scope. Repository guardrails forbid unverified flashing and live-power disruption.
5. **Before even considering a change:**
   - Read (Modbus FC03, read-only): `0xE116`, `0xE117`, `0xE118` (model / sub-variant / rating), `0xE209`, `0xE20B`, `0xE216`, `0xDF60`, `0xDF61`.
   - Back up the full DSP image and its external EEPROM.
   - Obtain SRNE's statement of which firmware line is valid for this hardware revision.

---

## 7. Open Questions

| # | Question | How to close it |
|---|---|---|
| 1 | Live values of `0xE116`/`0xE117`/`0xE118`: is the unit 5.6 kW-coded (`56`)? | Read-only FC03 via the EW11 diagnostic endpoint |
| 2 | Hardware function of GPIO8 on the `V6.17` board | Board inspection or schematic; never probe a live power stage |
| 3 | Physical meaning of the `0xDF02` write added in `V6.66` | Live read of `0xDF00..0xDF0D`; further trace of `fn_3E16F8` |
| 4 | Actual eCAN bit rate (750/375 vs 500/250 kbit/s) and the identity of profile A | CAN bus capture with a BMS attached |
| 5 | Input quantity of `fn_3DE717` (thermal vs PV/power derating) | Trace the source variables back to the ADC ISR channel |
| 6 | Value written by the `V6.17` CLA to `EPWM4.TBPRD` / `EPWM5.TBPRD` | Full CLA disassembly of the `V6.17` region `0x3D8002..0x3D8FBA` |
| 7 | Whether EEPROM-stored settings are layout-compatible across branches | Diff the EEPROM read/write descriptor tables |

---

## 8. Address Cross-Reference (key functions)

| Role | `V6.17` | `V6.33` | `V6.64` | `V6.66` |
|---|---|---|---|---|
| Info / version init | `fn_3DFAF6` (store @ `0x3DFC41`) | `fn_3DEF49` (store @ `0x3DF094`) | `fn_3E15B4` | `fn_3E1713` |
| Model → power table | `fn_3D946E` | `fn_3D9482` | `fn_3D955D` | `fn_3D955D` |
| Output-voltage validation | `0x3DFD1F` | `0x3DF172` | `0x3E17E9` | `0x3E1964` |
| ePWM init | `fn_3E0670` | `fn_3E0548` | `fn_3E36DD` | `fn_3E3861` |
| GPIO init | `fn_3E283D` | `fn_3E26F7` | `fn_3E4CBF` | `fn_3E4E43` |
| Bridge period / frequency window | `fn_3DAF73` | `fn_3DA0E6` | `fn_3DA3B2` | `fn_3DA3B6` |
| Battery thresholds | — | `fn_3E01EA` | `fn_3DE763` | `fn_3DEFA6` |
| RAM control (EPWM1/2) | `0xA0BB` | `0xA0BB` | `0xA0B6` | `0xA0B6` |
| RAM ADC ISR | `0xA568` | `0xA656` | `0xA662` | `0xA66C` |
| eCAN init | — | — | `fn_3E1AA9` | `fn_3E1C24` |
| Model auto-config / EPWM4 period | — | — | `fn_3D9A38` | `fn_3D9A38` |
| Modbus block dispatch | `fn_3DAE32` | `fn_3DBD36` | `fn_3DBFAA` | `fn_3DBFF1` |

---

## 9. Cross-Document Synchronization Notes

- The `V6.17` (`0x3E2766..0x3E277D`) and `V6.66` (`0x3E4D67..0x3E4D7E`) boot loaders copy:
  - `0x3D8002..0x3D8FB9` (`V6.17`) / `0x3D8002..0x3D8EB7` (`V6.66`) → **`0x9000`** (**CLA1 program**);
  - `0x3E5AB4..0x3E6946` (`V6.17`) / `0x3E7F98..0x3E9083` (`V6.66`) → **`0xA000`** (**`.ramfuncs`**).

  `v617-architecture.md`, `v617-symbols.tsv`, `v666-architecture.md`, and `v666-symbols.tsv` have been updated to match this assembly-verified layout (**Confirmed**).
- `v666-architecture.md` identifies `*0xE54A & 0x180` as the BMS port mode selector (`0x80` = `SCIB` RS485-2, `0x100` = `eCAN-A` CAN) and `0xE216` (`base+0x134`) as the protocol selector (`0..11` RS485-2, `0x10..0x11` CAN). Both mechanisms work together (**Confirmed**).
