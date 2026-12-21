# Porting the Patch to `V6.66` (`mixload`) & Other Firmware Branches

This guide gives a developer or AI coding agent everything needed to port the portable C99 subsystems from [`src/`](../src/) (`relay_core`, `fan_core`, and optionally native JK BMS `JKB` from `bms_core`) onto an **SRNE HF4850S80-H running `V6.66`** (`0x0014 == 666`, `HF4850S80H_mixload_20220706_1950_V6.66.bin`) — or onto closely related `V6.33`/`V6.64` units — **without ever cross-flashing incompatible branches**.

> **Status — Untested Porting Blueprint:** No `V6.66` patch script or binary has been built or tested on live `V6.66` hardware yet. In our own hardware-verified `V6.17` work, we disassembled `V6.66` only to extract its RS485-2 (`SCIB`) BMS protocols and **intentionally ignored `V6.66`'s Mix-Load (`CLA1 Task 2` / `fn_3D910F`) functionality** so that `V6.17`'s power stage stayed 100% factory. This document is a starting blueprint for users whose inverter already ships with stock `V6.66` and who want to port our portable C99 cores onto their own `V6.66` dump.
>
> **Prerequisite:** First dump and `--verify` your unit's stock `app` (`224 KiB`) and `boot` (`32 KiB`) Flash images using `tools/srne_dump.py` (the `DF20`/`DF21` reader and `0x0438` Sector A bootloader are confirmed identical across `V6.17`, `V6.33`, `V6.64`, and `V6.66`; Sector A `boot` `v201` SHA-256: `affb257a93f5110b00e3dbedc60829f13f426908526be90577eddd779efb8352`). Reference vendor `V6.66` `.bin` SHA-256 is `37e6294767073a03e975d3ea8f160bcf96673e3df6d6e591cef82febc0b6f6d5` (a live `DF20`/`DF21` dump will differ only in `0xFFFF` erased vs. `0x0000` padded unallocated Flash gaps; see [`docs/version-changes.md`](./version-changes.md) for all known digests).

---

## 1. What `V6.66` Already Has vs. What Needs Porting

| Subsystem | `V6.17` (`56KW`) | `V6.66` (`mixload`) | Porting Action for `V6.66` |
|---|---|---|---|
| **USB Dump (`DF20`/`DF21`)** | Supported | Supported (identical) | Works out of the box with `tools/srne_dump.py` |
| **USB Flash (`0x0438` + XMODEM-1K)** | `fn_3DA7A3` → `fn_3E3971` | `fn_3DB903` → `fn_3E6228` | Works out of the box with `tools/srne_flash.py` |
| **RS485-2 (`SCIB`) + CAN (`eCAN-A`) BMS** | Absent (added by `V6.17` patch) | **Built-in** (`fn_3E2206`, `fn_3E2905`, `fn_3E0A7E`, `fn_3E11F3`, `fn_3E1FA1`) | Keep native BMS stack intact; only hook an extra protocol ID if adding native JK BMS Modbus (`JKB`) |
| **8-Mode Dry-Contact Relay (`relay_core`)** | Added by patch (`Menus 39..42`) | Factory fixed voltage comparator | **Port `src/relay_core.{h,c}`** |
| **5-Mode Cooling Fan (`fan_core`)** | Added by patch (`Menu 43`) | Factory fixed fan curve | **Port `src/fan_core.{h,c}`** |

---

## 2. Critical Memory & Register Differences (`V6.17` vs. `V6.66`)

Do **NOT** reuse `V6.17` linker addresses, hook addresses, or `0xE2xx` register assignments blindly on `V6.66`:

### 2.1 Flash Cave Origin
- In `V6.17`, `.cinit` ends at `0x3E6F7D` → cave starts at `0x3E7000`.
- In `V6.66`, active code/data + `.cinit` (`0x3E9084..0x3E986B`) ends at **`0x3E986B`**, leaving **`42,900` erased words (`0x3E986C..0x3F3FF7`)**!
- **Recommended `V6.66` cave:** `0x3EA000..0x3EBFFF` (`8,192` words / `16 KiB`), leaving `32+ KiB` free before the `0x3F3FF8` bootloader footer.

### 2.2 SARAM `.bss` Origin (Shifted in `V6.66`!)
- In `V6.17`, `0x00E800..0x00E9FF` is unreferenced SARAM.
- In `V6.66`, **`0x00E680..0x00E91F` is LIVE RAM** (`0x00E680..0x00E77F` = `SCIB` BMS buffer, `0x00E780..0x00E91F` = Modbus register store, `0x00F12E..0x00F83F` = CAN BMS / status / ADC profiler)!
- **Mandatory step:** Before creating `src/v666_patch.cmd`, scan all memory references in Ghidra on your dumped `V6.66` image (checking `L5/L6/L7/L8` SARAM `0x00C000..0x013FFF` and `.cinit` targets at `0x3E9084..0x3E986B`) to confirm a 100% unreferenced `.bss` region (and zero it explicitly inside your boot init trampoline).

### 2.3 `0xE200..0xE21B` Descriptor Table Collisions (`0x3E7BD8`)
In `V6.66`, `table_desc_e200` is located at **`0x3E7BD8`** (`28 × 4`-word descriptors `[is_unsigned, min, max, default]`):
- **`0xE216` is ALREADY in use as BMS Protocol ID** (`(0, 0, 100, 0)`) — unlike `V6.17` where `0xE216` was repurposed for packed relay delays!
- **Mandatory step:** Inspect all 28 entries of `table_desc_e200` (`0x3E7BD8..0x3E7C47`) and `modbus_map_register` (`fn_3DB561`) in Ghidra to pick genuinely unused parameter slots (or unused `0xE1xx`/`0xE2xx` slots whose stock descriptor is `(1, 0x7FFF, 0x7FFF, 0x7FFF)`) for:
  - Fan mode (`STD`/`BYP`/`TMP`/`ECO`/`MAX`)
  - Relay delays (`t_on_s`, `t_off_s`), mode (`0..7`), volatile remote command (`RAM-only`, skip EEPROM), `th_on`, `th_off`.

---

## 3. Exact `V6.66` Anchor Symbols to Start From

All addresses below are verified in [`v666-symbols.tsv`](./v666-symbols.tsv) and [`v666-architecture.md`](./v666-architecture.md):

| Target Role | `V6.17` Symbol (Reference) | `V6.66` Anchor Symbol | Notes for Ghidra Locating |
|---|---|---|---|
| **1 ms Timer1 ISR** | `fn_3E100A` | `isr_cpu_timer1_1ms` (`0x3E2DA4`) | Hook `relay_1ms_tick()` here (O(1), integer only) |
| **Battery Charger FSM (Dry-Contact)** | `battery_charger_fsm` (`0x3DCCCD`) | `battery_charger_fsm` (`0x3DCFB0`, `932w`) | Locate the dry-contact comparator branch inside `0x3DCFB0` |
| **Telemetry Sync & Cooling Fan** | `power_stage_telemetry_sync` → `fn_3E161A` | `power_stage_telemetry_sync` (`0x3E41BB`, `468w`) | Locate its fan PWM callee (equivalent of `V6.17:fn_3E161A`) |
| **Modbus Write & EEPROM Persist** | `fn_3DA171` (`0x3DA175`) | `modbus_exec_write` (`0x3DB903`, `885w`) | Locate the 24Cxx `eeprom_i2c_write_word` (`0x3E16A5`) call for FC `0x06` to skip EEPROM writes on the volatile relay-remote register |
| **LCD Menu Task & Navigation** | `fn_3DBBDB` / `fn_3DC348` / `fn_3DD39B` | `task_hmi_panel` (`0x3E53DD`, `66w`) | Follow callees from `0x3E53DD` to find menu ceiling, bitmask, read, step, save, and draw functions |
| **Parameter Descriptor Table (`0xE200+`)** | `0x3E56CA` | `table_desc_e200` (`0x3E7BD8`, `112w`) | 4-word descriptors for `0xE200..0xE21B` |
| **RS485-2 (`SCIB`) BMS FSM** | Added by patch | `bms_scib_fsm` (`0x3E2905`) + `bms_scib_parse_group_a/b` (`0x3E0A7E` / `0x3E11F3`) | Hook only if adding native JK BMS Modbus (`JKB`) alongside existing protocols |

---

## 4. Locating Hooks on Unknown / ODM SRNE Firmwares (Ghidra + Clean-Room Signature Table)

When `0x0014` is **neither `617` nor `666`** (e.g., `V6.33`, `V6.64`, `24 V` / `120 V` HF siblings, or SRNE ODM-rebranded units from EASun, PowMr, Eco-Worthy, SunGoldPower, etc.), **do NOT blindly reuse `V6.17` or `V6.66` addresses or patch by guessed offsets**.

### 4.1 Recommended Agent Workflow: Install Ghidra & Decompile the User's Dump
An AI agent assisting a user on an unmapped firmware should explicitly recommend installing **Ghidra** (with a TI C2000 / TMS320C28x SLEIGH processor module) and decompiling the user's own dumped `backups/stock_app.bin` (and `stock_boot.bin`):
1. Import `backups/stock_app.bin` as raw 16-bit little-endian TMS320C28x binary at word base address **`0x3D8000`** (length `0x1C000` words) and `backups/stock_boot.bin` at **`0x3F4000`** (length `0x4000` words).
2. Verify the application header (`0x3D8000 == 0x1234 0x5678`), entry point (`0x3D9000`), and Sector A footer (`0x3F3FF8`).
3. Use the **clean-room structural & peripheral signature table below** to locate and cross-verify every required hook, RAM variable, and unused SARAM/Flash region in the decompiler before writing version-specific glue.

### 4.2 Clean-Room Structural & Peripheral Signatures (TMS320F28069 SRNE HF-Series)

Every signature below is derived from TI `TMS320F28069` hardware peripheral registers, standard SRNE Modbus register semantics, and structural call-graph invariants (no vendor machine code required):

| Target / Hook Role | Hardware Register / Constant Signature | Structural Cross-Reference Heuristic in Ghidra |
|---|---|---|
| **Flash Cave (erased space)** | Trailing `0xFFFF` words immediately before footer `0x3F3FF8` | Locate `.cinit` table referenced by `_c_int00` (entry `0x3D9000`); confirm cave starts strictly *after* `.cinit` end and leaves headroom before `0x3F3FF8`. |
| **Unused SARAM (`.bss`)** | `L5..L8` SARAM (`0x00C000..0x013FFF`) | Walk all `.cinit` destination addresses + Ghidra data XREFs across `0x00C000..0x013FFF`; verify 0 reads/writes in the chosen 512-word block and zero it explicitly in your boot init trampoline. |
| **1 ms Timer1 ISR (`Hook 2`)** | PIE vector **`INT13` (`0x0D1A`)** / `CPU_TIMER1` (`0x0C08..0x0C0F`) | Follow the function pointer written to `0x0D1A` during PIE init; this ISR runs every `1.0 ms` and calls the RTOS software-timer tick helper (`LCR`). |
| **RS485-1 / RS485-2 Channel Init (`Hooks 1a/1b`, `SCIB`)** | `SCIA` (`0x7050..0x705F`), `SCIB` (`0x7750..0x775F`), `LOSPCP` (`0x701B`), `GPIO27` DE/RE (`0x6FC3`/`0x6FC5` bit `11` = `0x0800`) | Find writes to `0x7750` (`SCICCR = 0x0007`), `0x7752`/`0x7753` (`BRR = 0x00C2` @ `9600 bps`), or `0x775A`/`0x775B` (`SCIFFTX`/`SCIFFRX`). If stock firmware has no `SCIB` code (like `V6.17`), trace the channel init table next to `SCIA` (`0x7050`) that binds port ID + init callback pointer. |
| **Comms Task Poll (`Hook 3`)** | Main RTOS comms task polling UART channel structs | Trace callers of the Modbus RTU frame parser (`FC 0x03`/`0x06`/`0x10`) and the secondary channel poll stub called every ~5 ms. |
| **Modbus FC `0x06` Write & EEPROM Persist (`Hook 9`)** | Modbus `FC 0x06` handler, bootloader trigger **`0x0438`**, bit-banged 24Cxx I2C slave **`0xA0`/`0xA1`** | Locate the `switch` handling `0x03` / `0x06` / `0x10` (or search for constant `0x0438` / `0xDF20` / `0xDF21`). In the `FC 0x06` path, find the descriptor range validator followed by the 24Cxx EEPROM write helper (`0xA0`) — hook this persist call to keep volatile registers (like relay remote) RAM-only. |
| **Parameter Descriptor Table (`0xE200+`)** | 4-word stride `(is_unsigned, min, max, default)` | Trace the table pointer read by the `FC 0x06` range validator and boot EEPROM loader. Verify `0xE204` (`Output Source Priority`) has bounds `min=0, max=2`, and inspect every `0xE215..0xE21B` entry for `(1, 0x7FFF, 0x7FFF, 0x7FFF)` unused slots (never overwrite a live slot such as `0xE216` BMS Protocol ID on `V6.66`). |
| **Dry-Contact Relay Comparator (`Hook 6`)** | 74HC595 output shadow word (bit `6` = `0x0040`), `0..60` debounce counter | Inside `battery_charger_fsm`, search for comparisons of `Vbat` against Menu `04` (`0xE01B`) and Menu `05` (`0xE022`) updating a 60-step debounce counter and setting/clearing a single relay bit in the shift-register output shadow. |
| **Cooling Fan PWM Curve (`Hook 10`)** | **`EPWM7`** (`0x6980`, `CMPA = 0x6989`, `TZCTL = 0x6994`, `TZCLR = 0x6997`, `TZFRC = 0x6998`), NTC open-circuit `-350` (`-35.0 °C`), Fault `21` tach bit | Search for writes to `0x6989` (`EPWM7.CMPA`) or `0x6998` (`EPWM7.TZFRC`). The enclosing function is the stock cooling fan controller (called from `power_stage_telemetry_sync`), reading DC-AC/DC-DC/transformer NTCs, load %, charge current, and tach pulse input. |
| **LCD Menu Nav, Mask, Read, Step, Save & Draw (`Hooks 4, 5, 7, 8` + Nav)** | Menu count constant (e.g. `39` / `0x27`), menu visibility bitmask, 4-button HMI state (`browse=2`, `edit=3`) | Find the `switch(menu_id)` functions referencing `0xE204` (Menu `01`), `0xE01B`/`0xE022` (Menus `04`/`05`), and the 3-character LCD string table (`"SOL"`, `"UTI"`, `"SBU"`, `"PAC"`, `"PYL"`). From their callers in the HMI task, identify: (1) menu navigation ceiling/wrap, (2) visibility bitmask word, (3) value read, (4) UP/DOWN step, (5) EEPROM save, and (6) LCD draw. |
| **Single-Port Units (No `RS485-2` Hardware)** | `RS485-1` (`SCIA` `0x7050`) + `Hook 9` (`modbus_persist_hook`) | On cost-reduced boards lacking an `RS485-2` port, skip `SCIB` (`Hooks 1a/1b`) and instead expose RAM-only virtual BMS registers over `RS485-1` (e.g., `SOC`, `CVL`, `CCL`, `DVL`, alarms, heartbeat) routed into `bms_apply_to_inverter()` with the same 10-second failsafe timeout so an external gateway (Home Assistant / ESP32 / EW11) can drive BMS control safely. |

---

## 5. Recommended Implementation & Verification Checklist

1. **Keep portable logic untouched:** Do not duplicate `src/relay_core.c`, `src/fan_core.c`, or `src/bms_core.c`; include them directly from your new `src/v666_c28x.c`.
2. **Add version-specific files:**
   - `src/v666_entry.asm` — fixed `LB` trampoline table at `0x3EA000`
   - `src/v666_patch.cmd` — linker script for `V6.66` Flash cave (`0x3EA000..0x3EBFFF`) and Ghidra-verified unused SARAM `.bss`
   - `src/v666_c28x.c` — thin `V6.66` address/register glue calling `relay_eval_step()`, `fan_eval_step()`, etc.
   - `tools/patch_v666.py` — modeled on `tools/patch_v617.py` with:
     - pinned `V6.66` base SHA-256;
     - exact expected original-word check at every hook/descriptor site before patching;
     - zero-warning compilation (`--emit_warnings_as_errors`) and **zero FPU instructions** check on `dis2000` output;
     - word-for-word post-patch diff confirming zero unintended modifications.
3. **Verify before flashing:**
   - Run `make test test-asan` (C + Python suites) and confirm `tools/patch_v666.py` passes cleanly against your dumped `backups/stock_app.bin`.
   - Confirm `0x3D8000` header, `0x3D9000` entry point, and `0x3F3FF8` footer are unchanged.
   - Run `python3 tools/srne_flash.py --port <PORT> --image build/V6.66_patched.bin --dry-run` with zero AC load and zero charging before asking for `--confirm FLASH_DSP`.
4. **Live smoke test after boot:**
   - Confirm `0x0014 == 666`, zero LCD faults, intact mix-load/BMS operation, and verify relay (`STD` → `MAN/REM` → `STD`) and fan (`STD` ↔ `BYP`) modes.
