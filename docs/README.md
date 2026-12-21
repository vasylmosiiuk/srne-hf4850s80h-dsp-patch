# SRNE HF4850S80-H DSP (`TMS320F28069`) Firmware Knowledge Base

Complete Ghidra 12.2 (`TMS320C28x:LE:32:default`) reverse-engineering reference for the SRNE `HF4850S80-H` hybrid solar inverter DSP (`TMS320F28069`, 90 MHz C28x + FPU32 + CLA1, 256 KiB Flash), covering the live-dumped Sector A bootloader and four application firmware releases (`V6.17`, `V6.33`, `V6.64`, `V6.66`).

Every binary was fully disassembled and decompiled with zero decompiler failures:

| Image | Flash Range | Active Limit | Functions | Instructions | Decompile Status |
|---|---|---|---:|---:|---|
| Sector A Bootloader (`srne_boot_v617.bin`, live dump) | `0x3F4000..0x3F7FFF` | `0x3F7FFF` | `82` (+9 entry pts) | `4,438` | `71 ok / 11 warn / 0 fail` |
| `V6.17` (`HF4850S80H_56KW_20220825_2141_V6.17.bin`) | `0x3D8000..0x3F3FFF` | `0x3E6F7D` | `504` | `32,974` | `365 ok / 139 warn / 0 fail` |
| `V6.33` (`HF4850S80H_mixload_56KW_20220709_1412_V6.33.bin`) | `0x3D8000..0x3F3FFF` | `0x3E70CF` | `500` | `33,059` | `363 ok / 137 warn / 0 fail` |
| `V6.64` (`HF4850S80H_mixload_20220602_1117__V6.64.bin`) | `0x3D8000..0x3F3FFF` | `0x3E96CD` | `547` | `39,679` | `410 ok / 137 warn / 0 fail` |
| `V6.66` (`HF4850S80H_mixload_20220706_1950_V6.66.bin`) | `0x3D8000..0x3F3FFF` | `0x3E986B` | `549` | `39,952` | `411 ok / 138 warn / 0 fail` |

---

## Document Index

| Document | Scope |
|---|---|
| [`bootloader-analysis.md`](./bootloader-analysis.md) | Sector A (`0x3F4000..0x3F7FFF`) bootloader architecture, CSM unlocked status (`0xFFFF`), RAM mailbox (`0x0050..0x0058`), RS485 (`SCIA`) & CAN (`eCAN-A`) upgrade protocols, XMODEM-1K CRC quirks (`255 -> 1` wrap, unmasked checksum bug, erase-before-first-byte), and recovery procedure |
| [`bootloader-symbols.tsv`](./bootloader-symbols.tsv) | Complete recovered symbol table for all 82 bootloader functions plus 9 runtime/RAM entry points |
| [`v617-architecture.md`](./v617-architecture.md) | Architecture of the factory `V6.17` (`56KW`, non-mixload, `SCIA`-only) application: Flash/CLA1/RAMfuncs layout, 90 MHz clocks, PIE vectors, 8-task cooperative RTOS, Modbus groups 0–9, bit-banged 24Cxx EEPROM, and `0x0438` bootloader handoff |
| [`v617-symbols.tsv`](./v617-symbols.tsv) | Recovered symbols for `V6.17` across startup, CLA1, RTOS tasks, ISRs, Modbus, EEPROM, and control loops |
| [`v666-architecture.md`](./v666-architecture.md) | Architecture of the latest `V6.66` (`mixload`) application: active mix-load hysteresis (`fn_3D910F`), dual-port BMS stack (`SCIB` RS485-2 + `eCAN-A` CAN), model `0x1A` (100 A), thermal/PV derating (`fn_3DE717`), and ISR profiling |
| [`v666-symbols.tsv`](./v666-symbols.tsv) | Recovered symbols for `V6.66` including all `SCIB` and `eCAN-A` BMS handlers |
| [`version-changes.md`](./version-changes.md) | Cross-version engineering diff (`V6.17` ↔ `V6.33` ↔ `V6.64` ↔ `V6.66`): lineage (`6.1x` / `6.3x` / `6.6x` parallel branches), carrier frequency & GPIO8/EPWM5A pinout delta, all 14 `V6.64 -> V6.66` changes, CAN/RS485 BMS profiles, and hardware compatibility verdict |
| [`cla1-analysis.md`](./cla1-analysis.md) | 100%-coverage `CLA1` coprocessor decompilation (`7,520 / 7,520` Type-0 CLA instructions) across `V6.17`/`V6.33`/`V6.64`/`V6.66`: unidirectional PFC vs 4-quadrant Mix-Load CSI (`Task 2`), `AQCTLA`/`AQSFRC` & DC-offset Repetitive Controller (`Task 3`), and `L3 SARAM` eviction of `Task 4/5` (`EPwm4`/`EPwm5`) |
| [`patch-architecture.md`](./patch-architecture.md) | **Implemented & hardware-verified `V6.17` patch specification:** all 27 hook/menu/descriptor sites, Flash/RAM budgets, Pylontech + JK BMS (`JKB`), 8-mode custom relay (`Menus 39..42`), 5-mode cooling fan (`Menu 43`), and safety mechanisms |
| [`bms-protocols.md`](./bms-protocols.md) | **RS485-2 BMS stack guide:** Pylontech ASCII dialects and native `9600 bps` JK BMS RS485 Modbus (`Protocol 013` / `Menu 33 = JKB`), polled register map (`0x1290`/`0x1004`/`0x106C`), CVL/CCL/alarm derivation, and 10 s timeout failsafe |
| [`dry-contact-relay.md`](./dry-contact-relay.md) | **Programmable dry-contact relay guide (`Menus 39..42`, `0xE216..0xE21A`):** all 8 modes (`STD`/`CUR`/`PWR`/`SOC`/`PV`/`GRD`/`MAN`/`TMP`), dual-direction hysteresis, `T_on`/`T_off` delays, volatile RAM-only remote control (`0xE218`), and fail-safe guards |
| [`cooling-fan-modes.md`](./cooling-fan-modes.md) | **Cooling fan control guide (`Menu 43`, `0xE215`):** all 5 algorithms (`STD`/`BYP`/`TMP`/`ECO`/`MAX`), `45..68 °C` semiconductor / `70..93 °C` transformer curves, open-NTC (`<= -30.0 °C`) fallback to `STD`, and Fault 21 preservation |
| [`connectors-and-pinouts.md`](./connectors-and-pinouts.md) | **Hardware wiring & connector pinouts:** bottom-panel port layout, `RS485-1` (`SCIA`), `RS485-2 / CAN` (`SCIB` BMS), `USB-B` (`CH340T`), JK BMS / Pylontech cable wiring, dry-contact relay (`NC`/`N`/`NO`), and official SRNE PDF manual link |
| [`hardware-quirks-and-transcripts.md`](./hardware-quirks-and-transcripts.md) | **Live hardware quirks & annotated hex wire transcripts:** `9600 bps` optocoupler ceiling vs `38400 bps`, 11-byte `DF20` mode quirk, custom 8-byte `DF20` exception, `0x0438` + XMODEM-1K transcript, `0x7FFF` EEPROM sentinels, `-35 °C` open-NTC fail-safe, and `LOSPCP` delta |
| [`porting-to-v666.md`](./porting-to-v666.md) | **Porting blueprint for `V6.66` (`mixload`) & other branches:** Flash cave (`0x3EA000+`), shifted SARAM warnings, `0xE216` BMS collision warning, `V6.66` anchor symbols, and verification checklist for reusing `src/{relay_core,fan_core,bms_core}.{h,c}` |
| [`v617-bms-port-design.md`](./v617-bms-port-design.md) | Original 3-hook design specification for porting RS485-2 (`SCIB`, `9600 8N1`) Pylontech ASCII BMS into `V6.17` (foundational symbol provenance for `V6.17` ↔ `V6.66`) |

---

## Cross-Document Highlights & Safety Rules

1. **Bootloader ↔ Application Handoff Closed:** `v617-architecture.md` §6 and `v666-architecture.md` §7 confirm that both `V6.17` (`fn_3DA7A3` → `fn_3E3971`) and `V6.66` (`fn_3DB903` → `fn_3E6228`) implement the exact `FC 0x10` `0x0438` RAM mailbox handoff (`0xA1A2`/`0xA3A4` at `0x0050..0x0058` → `0x3F7FF6`) expected by Sector A. Neither checks inverter standby status before shutting down power outputs and jumping.
2. **XMODEM Is Destructive / Write-Only:** Entering XMODEM immediately erases Flash Sectors B–H (`Flash2806x_Erase(0xFE)`) before receiving the first byte; Sector A (`0x3F4000..0x3F7FFF`) is always protected, and there is no XMODEM flash-readback command.
3. **Do Not Cross-Flash `V6.33` / `V6.64` / `V6.66` onto a `V6.17` Unit:** Although ADC, clocks, dead-band, and almost all pins match, `V6.33`/`V6.6x` remap `GPIO8` to `EPWM5A` (40 kHz PWM), rewrite the CLA1 program, and (`V6.6x`) switch the main bridge from line-locked variable carrier to fixed 20 kHz. See `version-changes.md` §6 before considering any DSP update.
4. **Always Dump & Verify First:** Before flashing any patched binary, dump your unit's stock `V6.17` Flash (`0x3D8000..0x3F3FFF`), verify it offline with `tools/patch_v617.py`, and remove AC loads and charging sources prior to triggering `0x0438`.
