# SRNE HF4850S80-H DSP (`TMS320F28069`) Research & `V6.17` Firmware Patch

[![CI](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/actions/workflows/ci.yml)
[![CodeQL](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/actions/workflows/codeql.yml/badge.svg?branch=main)](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/actions/workflows/codeql.yml)
[![Latest release](https://img.shields.io/github/v/release/vasylmosiiuk/srne-hf4850s80h-dsp-patch)](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/releases/latest)
[![License: MIT](https://img.shields.io/github/license/vasylmosiiuk/srne-hf4850s80h-dsp-patch)](LICENSE)
[![Hardware verified: HF4850S80-H V6.17](https://img.shields.io/badge/hardware%20verified-HF4850S80--H%20%C2%B7%20V6.17-2ea44f)](#live-hardware-verification-summary)

Reverse-engineering knowledge base, USB dump/flash tools, AI-agent runbook, and hardware-verified C/Assembly binary patch for the **SRNE HF4850S80-H** hybrid solar inverter DSP (`TI TMS320F28069`, 90 MHz C28x + FPU32 + CLA1, 256 KiB Flash), targeting factory firmware **`V6.17` (`56KW`, non-mixload)**.

<p align="center">
  <img src="docs/assets/srne-hf4850s80h.jpg" alt="SRNE HF4850S80-H hybrid solar inverter enclosure (HF-series / ODM form factor)" width="420">
  <br>
  <em>Clean-room illustration of the SRNE HF4850S80-H / HF-series chassis (also sold under multiple ODM rebrands). Bottom communication ports (USB-B, RS485-1, RS485-2/CAN, Dry-Contact) sit behind/along the lower terminal bay — see <a href="docs/connectors-and-pinouts.md">pinouts &amp; wiring</a>.</em>
</p>

Following the instructions in this repository lets you safely unlock and add:
- **RS485-2 BMS communication** (`Pylontech` ASCII protocols + **native `9600 bps` JK BMS RS485 Modbus**, Protocol `013` / Menu 33 = `JKB`) — [`docs/bms-protocols.md`](docs/bms-protocols.md),
- **Selectable cooling fan control** (`Menu 43`: `STD`, quiet bypass `BYP`, `TMP`, `ECO`, `MAX`) — [`docs/cooling-fan-modes.md`](docs/cooling-fan-modes.md), and
- **Programmable 8-mode dry-contact relay control** (`Menus 39..42`: `STD`, `CUR`, `PWR`, `SOC`, `PV`, `GRD`, `MAN`/remote, `TMP`) — [`docs/dry-contact-relay.md`](docs/dry-contact-relay.md), without touching any power-stage / `CLA1` code.

> **Hardware Safety & Legal Notice**
> - **High Voltage / Power Equipment:** Modifying inverter firmware carries inherent risk to power electronics, batteries, and connected loads. Always verify builds against the exact `V6.17` base image, back up your unit's Flash before flashing, disconnect AC load/PV when updating, and use at your own risk.
> - **No Vendor Binaries Included:** This repository contains **only original research, clean-room documentation, C/Assembly patch sources, host tests, and the offline patcher**. No proprietary SRNE firmware dumps or patched binaries are distributed here — you supply your own dumped `V6.17` image locally.
> - **Zero Power-Stage Changes:** The patch **never touches** `CLA1`, `ePWM`, `ADCINT1`, `.ramfuncs`, `GPIO8`, or PIE interrupt vectors. All power conversion, grid synchronization, and hardware protections remain 100% factory `V6.17`.

---

## Using This Repository With an AI Coding Agent

This repository is designed to serve both as a standalone engineering toolkit and as a **ready-to-use instruction set for your AI coding agent** (Claude Code, Codex, GitHub Copilot, Cursor, etc.). Connect a USB serial cable (USB-RS485, USB-RS232, or onboard USB-B) between your computer and the inverter, open this repository in your agent, and point it to [`AGENTS.md`](AGENTS.md):

| Your Inverter Firmware (`0x0014`) | Supported Path |
|---|---|
| **`V6.17`** (`617`, `56KW` non-mixload) | **Turnkey & hardware-verified:** dump stock Flash via USB, compile & word-for-word verify the patched image offline (`tools/patch_v617.py`), and flash safely over USB (`tools/srne_flash.py`). *(Backports RS485-2 BMS protocols + adds `JKB`, custom relay, and cooling fan modes; **Mix-Load from `V6.66` is intentionally NOT ported** to keep power-stage/`CLA1` 100% factory `V6.17`.)* |
| **`V6.66`** (`666`, `mixload`) | **Not yet built/tested — porting blueprint provided:** dump stock Flash via USB (`tools/srne_dump.py` works out of the box), then use the portable C99 cores (`src/relay_core.c`, `src/fan_core.c`, `src/bms_core.c`) + `V6.66` Ghidra symbol table (`docs/v666-symbols.tsv`) following [`docs/porting-to-v666.md`](docs/porting-to-v666.md). |
| **`V6.33` / `V6.64` / other** | Dump stock Flash via USB, compare against [`docs/version-changes.md`](docs/version-changes.md), and port using the same verified offline build & safety checklist in [`AGENTS.md`](AGENTS.md). |

> **Never Cross-Flash Branches:** Never flash a `V6.17` binary onto a `V6.33`/`V6.6x` inverter (or vice versa) — see [`docs/version-changes.md`](docs/version-changes.md) §6.

---

## Features Added to `V6.17` (Hardware-Verified)

All three subsystems run inside the erased Flash cave (`0x3E7000..0x3E8FFF`, pure C28x integer COFF ABI, zero FPU register usage) and unused SARAM (`0x00E800..0x00E9FF`):

### 1. Autonomous RS485-2 (`SCIB`, `9600 8N1`) BMS Stack — Pylontech + Native JK BMS (`JKB`)
> **Full documentation:** [`docs/bms-protocols.md`](docs/bms-protocols.md) · **Wiring & pinouts:** [`docs/connectors-and-pinouts.md`](docs/connectors-and-pinouts.md) · **Symbol provenance:** [`docs/v617-bms-port-design.md`](docs/v617-bms-port-design.md)

- **Zero-ISR polled `SCIB` driver** in `Timer 1` 1 ms ISR (`GPIO18/19` UART + `GPIO27` DE/RE), completely dormant unless **Menu 32** (`0xE11D & 0x180 == 0x80`, RS485 BMS) is enabled.
- **Supported protocols (Menu 33 / `0xE21B`):**
  - **Pylontech ASCII (`0..8`, `PAC..PYL`):** supports standard `0x42`/`0x44`/`0x63` and extended `ADR=0x02`/`0x12` `0x61`/`0x62`/`0x63` dialects (`0xE21B = 2, 3, 8, 11`).
  - **Native JK BMS RS485 Modbus V1.0 / V1.1 (`9` = `JKB`):** polls Slave `0x01`, FC `0x03` @ `9600 8N1` (JK BMS protocol `013`) — tested directly with non-inverter black **JK-B\*** BMS (`JK-B1A24S15P`) via the official **JK BMS RS485 adapter** (as well as JK PB series), no external proxy required:
    - `0x1290` (`qty=25`): pack voltage, current, SOC, alarms;
    - `0x1004` (`qty=28`): cell OVP/RVP/UVP, max charge/discharge current;
    - `0x106C` (`qty=6`): cell count, charge/discharge MOSFET enable states.
- **Safe Inverter Integration:**
  - Dynamically updates `SOC` (`0x0100`), `CCL` (`0xE20A`, 0.5 A floor quantization), `CVL` (`0xE007..0xE009`, floor per-12V unit), low-SOC faults (`0xE6A9` bits 13..15 with 5-frame debounce), BMS alarms (`0xE6AB`), and LCD BMS-online icon (`0xE6B8` bit 7).
  - **Zero EEPROM wear:** dynamic CVL/CCL updates happen in RAM only; user's EEPROM battery settings are snapshotted before override and cleanly restored on >10 s BMS timeout or Menu 32 disable.

### 2. Programmable Dry-Contact Relay (`Menus 39..42`, `0xE216..0xE21A`)
> **Full documentation:** [`docs/dry-contact-relay.md`](docs/dry-contact-relay.md) · **Terminal ratings & wiring:** [`docs/connectors-and-pinouts.md`](docs/connectors-and-pinouts.md) · **Hook map:** [`docs/patch-architecture.md`](docs/patch-architecture.md)

Replaces the fixed low-voltage dry-contact logic with 8 selectable modes, dual-direction hysteresis, independent `T_on`/`T_off` debounce delays (`0..60 s`), and a **RAM-only** remote-control register (`0xE218`, skips 24C64 EEPROM writes and clears fail-safe on every boot):

| `0xE217` | Mode | Trigger Variable | Threshold Unit | Valid Range | Default (`th_on` / `th_off`) |
|---:|---|---|---|---|---|
| `0` | `STD` | Stock battery-voltage dry-contact logic | — | — | Factory behavior |
| `1` | `CUR` | AC load current | `0.1 A` | `10..300` (`1.0..30.0 A`) | `150` / `110` (`15.0` / `11.0 A`) |
| `2` | `PWR` | AC load active power | `1 W` | `100..5500 W` | `3000` / `2200 W` |
| `3` | `SOC` | Battery State of Charge | `1 %` | `5..100 %` | `80` / `60 %` |
| `4` | `PV` | PV charging power | `1 W` | `100..6000 W` | `1000` / `500 W` |
| `5` | `GRD` | AC grid presence (`>= 100.0 V`) | sub-mode | `0=LOS`, `1=OK` | `0` (`LOS`) |
| `6` | `MAN` | Manual / Network remote | sub-mode | `0=OFF`, `1=ON`, `2=REM` (`0xE218`) | `0` (`OFF`) |
| `7` | `TMP` | `max(T_DC-DC, T_DC-AC)` heatsink NTC | `0.1 °C` | `10..900` (`1.0..90.0 °C`) | `500` / `420` (`50.0` / `42.0 °C`) |

- **Dual-direction hysteresis:** `th_on >= th_off` = high-trigger (e.g., cooling fan / load shedding), `th_on < th_off` = low-trigger (e.g., winter heater / generator start).
- **Fail-safe:** out-of-bounds thresholds (such as leftover `GRD`/`MAN` `0..2` after a remote mode switch) force the relay OFF; `0xE218` bits `[8]` = live relay state, `[9]` = debounce pending, `[0]` = volatile remote command.

### 3. Selectable Cooling Fan Algorithms (`Menu 43`, `0xE215`)
> **Full documentation:** [`docs/cooling-fan-modes.md`](docs/cooling-fan-modes.md) · **Hook map:** [`docs/patch-architecture.md`](docs/patch-architecture.md) · **Open-NTC quirk:** [`docs/hardware-quirks-and-transcripts.md`](docs/hardware-quirks-and-transcripts.md)

Hooks `fn_3E161A()` while preserving factory tachometer fault detection, 80 °C/95 °C hardware thermal overrides, and open-NTC fail-safe (`<= -30.0 °C` automatically falls back verbatim to `STD`):

| `0xE215` | Mode | Behavior |
|---:|---|---|
| `0` | `STD` | Stock `V6.17` `fn_3E161A()` verbatim |
| `1` | `BYP` | In grid bypass (`0xE6B5 == 0`), ignores pass-through AC load current for fan PWM while keeping AC-charger, PV, and heatsink temperature curves active |
| `2` | `TMP` | Thermal-driven linear curve (`45.0..68.0 °C` semiconductor / `70.0..93.0 °C` transformer; silent below `45.0 °C`, turns off `<= 40.0 °C`) |
| `3` | `ECO` | Quiet thermal-biased hybrid curve (`60 %` load/PV/charge slope + full thermal safety floor, bypass load ignored) |
| `4` | `MAX` | Continuous 100% fan speed (diagnostics / extreme ambient) |

---

## LCD Menu Extensions (`00..43`)

| Menu | Register | Label / Meaning |
|---:|---|---|
| `32` | `0xE11D` (`& 0x180`) | RS485-2 mode (`SLA` / `BMS`) — unlocked on `V6.17` LCD |
| `33` | `0xE21B` | BMS protocol (`PAC..PYL`, plus **`JKB`** = `9`) |
| `39` | `0xE217` | Dry-contact relay mode (`STD`, `CUR`, `PWR`, `SOC`, `PV`, `GRD`, `MAN`, `TMP`) |
| `40` | `0xE219` | Relay ON threshold / sub-mode (`LOSS`/`GRD`, `OFF`/`ON`/`REM`) |
| `41` | `0xE21A` | Relay OFF threshold |
| `42` | `0xE216` (low byte) | Relay `T_off` debounce delay (`0..60 s`, step `5 s`; high byte = `T_on` via Modbus) |
| `43` | `0xE215` | Cooling fan algorithm (`STD`, `BYP`, `TMP`, `ECO`, `MAX`) |

---

## Repository Layout

```text
├── AGENTS.md                 # Canonical AI-agent runbook (turnkey V6.17 + V6.66 porting + guardrails)
├── CLAUDE.md                 # Pointer to AGENTS.md for Claude Code
├── CONTRIBUTING.md           # Ground rules, local checks, and pull request guidelines
├── CODE_OF_CONDUCT.md        # Contributor Covenant 2.1
├── SECURITY.md               # Private reporting of safety/security issues
├── .github/
│   ├── copilot-instructions.md
│   ├── workflows/ci.yml      # C (GCC/Clang + ASan/UBSan) & Python 3.10-3.14 tests, TI CGT C28x cross-compile, ruff, cppcheck, links, hygiene
│   ├── workflows/codeql.yml  # CodeQL analysis (Python, C, GitHub Actions)
│   ├── scripts/check_repo_hygiene.py # Blocks binaries, Cyrillic text, personal paths & emails
│   ├── ISSUE_TEMPLATE/       # Hardware report & bug report forms
│   ├── PULL_REQUEST_TEMPLATE.md
│   └── dependabot.yml        # Monthly GitHub Actions & pip updates
├── src/                      # C28x firmware patch sources (C99 + C28x ASM + linker script)
│   ├── bms_entry.asm         # 10 fixed-address LB trampolines at 0x3E7000..0x3E7013
│   ├── bms_patch.cmd         # Linker layout (Flash 0x3E7000..0x3E8FFF, RAM 0x00E800..0x00E9FF)
│   ├── bms_c28x.c            # TMS320F28069 SCIB, Timer1, LCD, EEPROM, Relay & Fan hooks
│   ├── bms_core.{h,c}        # Portable Pylontech ASCII + JK BMS Modbus RTU protocol core
│   ├── relay_core.{h,c}      # Portable 8-mode dry-contact relay state machine & menu logic
│   └── fan_core.{h,c}        # Portable 5-mode cooling fan controller with open-NTC fail-safe
├── tools/
│   ├── patch_v617.py         # Offline TI C2000 CGT compiler, binary patcher & word-for-word verifier
│   ├── srne_proto.py         # Shared Modbus RTU, DF20/DF21, and Sector A XMODEM-1K protocol helpers
│   ├── srne_dump.py          # Direct USB-RS485 Flash dumper (probe, dump, resume, verify)
│   └── srne_flash.py         # Direct USB-RS485 XMODEM-1K DSP flasher (safety interlock + recovery)
├── tests/
│   ├── test_dsp_bms.c        # 18 comprehensive host C unit tests (GCC/Clang + ASan/UBSan)
│   ├── test_usb_tools.py     # End-to-end mock serial tests for USB dumper & flasher
│   └── test_patcher.py       # Base-image-independent patcher checks (cave, RAM budget, hook targets)
├── docs/                     # Complete Ghidra reverse-engineering knowledge base & patch spec
│   ├── README.md             # Document index
│   ├── bms-protocols.md      # RS485-2 BMS guide: Pylontech ASCII & native 9600 bps JK BMS (JKB)
│   ├── dry-contact-relay.md  # Programmable 8-mode dry-contact relay guide (Menus 39..42, 0xE216..0xE21A)
│   ├── cooling-fan-modes.md  # Selectable 5-mode cooling fan guide (Menu 43, 0xE215)
│   ├── patch-architecture.md # Full 27-site hook map, memory budget, and live verification log
│   ├── connectors-and-pinouts.md # Bottom-panel layout, RS485-1/RS485-2/CAN/USB-B/Dry-Node pinouts
│   ├── hardware-quirks-and-transcripts.md # Live hex transcripts, 9600 bps opto limit & field quirks
│   ├── bootloader-analysis.md & bootloader-symbols.tsv
│   ├── v617-architecture.md   & v617-symbols.tsv
│   ├── v666-architecture.md   & v666-symbols.tsv
│   ├── version-changes.md    # V6.17 <-> V6.33 <-> V6.64 <-> V6.66 diff & cross-flash warning
│   ├── cla1-analysis.md      # 100%-coverage CLA1 coprocessor decompilation
│   ├── porting-to-v666.md    # Blueprint for porting portable C99 cores onto V6.66 (mixload)
│   └── v617-bms-port-design.md
├── requirements.txt          # Python dependency (`pyserial`) for USB-RS485 tools
├── ruff.toml                 # Python lint rules (`make lint`)
└── Makefile                  # Host C + Python tests, ASan/UBSan, lint, hygiene, offline patch build
```

---

## End-to-End USB Cable Workflow (Dump → Patch → Flash)

All steps run directly from a laptop/PC connected to the inverter's serial port exposed as `/dev/ttyUSB0`, `/dev/cu.usbserial-*`, or `COMx`.

> **Physical Interface Note (`RS485` / `RS232` / built-in `USB-B`):** Depending on the SRNE model or ODM rebrand, the host comms port may use **RS485**, **RS232** (e.g., RJ45-to-RS232 / DB9 cable), or an onboard **USB Type-B** USB-UART bridge. Internally all three connect to the exact same `TMS320F28069` **`SCIA` UART (`9600 8N1`)**, so the physical transceiver type has **zero effect on the DSP firmware, `tools/srne_dump.py`, or `tools/srne_flash.py`** (just use the matching USB-RS485, USB-RS232, or USB-B cable).

### Prerequisites
- Python 3.10+ with `pyserial`:
  ```sh
  pip install -r requirements.txt
  ```
- **TI C2000 Code Generation Tools** (`cl2000`, `hex2000`, `dis2000` — tested with `ti-cgt-c2000_25.11.1.LTS`) for compiling the C28x patch:
  ```sh
  export TI_CGT_C2000=/path/to/ti-cgt-c2000_25.11.1.LTS
  ```

### Step 1: Probe Connectivity & Dump Your Stock `V6.17` Flash
Verify serial communication (`9600 8N1`, Slave `1`) and dump your inverter's 224 KiB (`229,376` B) application Flash (`0x3D8000..0x3F3FFF`) with full read-back verification:

```sh
# 1) Quick read-only connectivity & DF20 header check
python3 tools/srne_dump.py --port /dev/ttyUSB0 probe

# 2) Dump stock 224 KiB application Flash (recommended: keep a permanent backup!)
#    Supports --resume if interrupted; always sends DF20 disable on exit or Ctrl-C.
python3 tools/srne_dump.py --port /dev/ttyUSB0 dump \
  --region app --out backups/v617_stock_app.bin --verify

# Optional: also archive the 32 KiB Sector A bootloader (0x3F4000..0x3F7FFF)
python3 tools/srne_dump.py --port /dev/ttyUSB0 dump \
  --region boot --out backups/v617_stock_boot.bin --verify
```

### Step 2: Run Tests & Build the Patched Image Offline
```sh
# Run all C and Python unit tests (+ ASan/UBSan)
make test test-asan check-py

# Optional: cross-compile & verify the C28x patch only (no base image needed; same check as CI)
make check-c28x

# Compile the C28x patch and apply it to your dumped V6.17 image
make patch BASE=backups/v617_stock_app.bin OUT=build/V6.17_patched.bin
```

`tools/patch_v617.py` automatically verifies:
- exact `229,376`-byte size, base image SHA-256, and `0x3F3FF8` bootloader footer magic;
- zero compiler warnings (`--emit_warnings_as_errors`) and **zero FPU instructions/registers** in disassembly;
- all **27 original hook/menu/descriptor sites** match expected `V6.17` words before modification;
- every cave word lands strictly inside erased `0x3E7000..0x3E8FFF` (`5,318` words / `10,636 B` used; `2,874` words free);
- RAM `.bss` fits inside unreferenced `0x00E800..0x00E9FF` (`320` words / `640 B` used);
- word-for-word post-patch diff confirms **no unintended bytes were touched**.

### Step 3: Flash Over USB-RS485 (Sector A XMODEM-1K Bootloader)
Before flashing, **disconnect AC loads and stop battery charging** (PV/grid charger off). The flasher enforces a live zero-load (`0x021B == 0`) and zero-charge (`0x010E == 0`) interlock automatically:

```sh
# 1) Safe preflight check (validates image + live inverter telemetry, does NOT flash)
python3 tools/srne_flash.py --port /dev/ttyUSB0 \
  --image build/V6.17_patched.bin --dry-run

# 2) Perform the actual flash at 9600 bps (default, ~4.5 min)
python3 tools/srne_flash.py --port /dev/ttyUSB0 \
  --image build/V6.17_patched.bin --baud 9600 --confirm FLASH_DSP
```

> **Always flash at `9600 bps`.** This is the only rate verified on live hardware (`224/224` blocks, `0` retries). The PC817-class optocouplers on the comms ports smear bit edges at `38400 bps`, causing framing/CRC errors and XMODEM NAK retries. `--baud 19200` / `38400` are accepted by the bootloader but are **experimental and not recommended** — see [`docs/hardware-quirks-and-transcripts.md`](docs/hardware-quirks-and-transcripts.md#1-rs485-comms-board-optocoupler-limit-use-9600-bps-not-38400-bps).

### Recovery If Flashing Is Interrupted
Sector A (`0x3F4000..0x3F7FFF`) is **never erased**. If power or USB disconnects mid-flash, the inverter stays in the Sector A bootloader on next power-up. Start recovery mode and power-cycle the inverter:

```sh
python3 tools/srne_flash.py --port /dev/ttyUSB0 \
  --image backups/v617_stock_app.bin --mode boot --baud 9600 --confirm FLASH_DSP
```

See [`docs/bootloader-analysis.md`](docs/bootloader-analysis.md) for full details on Sector A erase timing, big-endian XMODEM-1K framing, and the `255 -> 1` sequence wrap.

---

## Live Hardware Verification Summary

Verified on a live **SRNE HF4850S80-H (`V6.17`)** unit:
- **Flashing:** 224/224 XMODEM-1K blocks at `9600 bps`, 0 retries, `post_fw_ver = 617`, `fault_code_1/2 = 0`.
- **BMS Pylontech (`Menu 33 = 3`):** >132,000 frames exchanged, live `SOC`, `CVL` (`56.0 V`), and `CCL` (`60.0 A`) applied in RAM with clean 10 s timeout fallback.
- **BMS Native JK Modbus (`Menu 33 = 9` / `JKB`):** verified live 3-step Modbus RTU polling (`0x1290` / `0x1004` / `0x106C` @ `9600 8N1`), real-time `SOC` tracking (`52% -> 51%`), dynamic `CVL`/`CCL` enforcement, zero timeouts/faults.
- **Dry-Contact Relay (`Menus 39..42`):** verified safe `STD` boot normalization, `MAN/REM` remote ON/OFF via volatile `0xE218` (`0x0101`/`0x0000`) with zero EEPROM writes, and clean restore to `STD`.
- **Cooling Fan (`Menu 43` / `0xE215`):** verified live mode switching (`STD` ↔ `BYP`) and EEPROM persistence.

---

## Research Documentation

Start with [`docs/README.md`](docs/README.md) for the complete reverse-engineering index covering:
- **Sector A Bootloader** (`docs/bootloader-analysis.md`, `docs/bootloader-symbols.tsv`)
- **`V6.17` & `V6.66` Architectures** (`docs/v617-architecture.md`, `docs/v666-architecture.md`, `*.tsv`)
- **Cross-Version Diff (`V6.17` / `V6.33` / `V6.64` / `V6.66`)** (`docs/version-changes.md`) — including why you must **never cross-flash `V6.33`/`V6.6x` onto `V6.17` hardware**
- **100%-Coverage `CLA1` Coprocessor Decompilation** (`docs/cla1-analysis.md`)
- **Complete Patch Architecture & Hook Map** (`docs/patch-architecture.md`)
- **Communication Ports, Connector Locations & Pinouts** (`docs/connectors-and-pinouts.md`) — `RS485-1`, `RS485-2`/`CAN`, `USB-B`, JK BMS cable wiring, Dry-Contact relay, and official SRNE manual link
- **Live Hardware Quirks & Annotated Wire Transcripts** (`docs/hardware-quirks-and-transcripts.md`) — 9600 bps optocoupler ceiling, `DF20`/`DF21` & `0x0438` XMODEM-1K hex transcripts, EEPROM `0x7FFF` sentinels, and open-NTC fail-safe
- **Porting Blueprint for `V6.66`** (`docs/porting-to-v666.md`)

---

## Compatible & Potentially Compatible Models (SRNE HF Family & ODM Rebrands)

> **Important:** Direct hardware verification of the turnkey `V6.17` patch has been performed on an **SRNE HF4850S80-H (`V6.17`, `0xE116 = 0x14`)**. For **any** sibling model or third-party ODM rebrand, **always run read-only `probe` and dump your stock Flash first** (`python3 tools/srne_dump.py --port <PORT> probe`) to verify `0x0014` (firmware version), `0xE116` (hardware model ID), and `0x3D8000 = 0x1234 0x5678` before patching. Never cross-flash firmware branches.

### 1. Models Built Into the Disassembled `V6.17` / `V6.66` Firmware Table (`0xE116`)

Both `V6.17` (`fn_3D9847`) and `V6.66` (`fn_3D9A38`) auto-detect these hardware boards at boot via an ADC resistor divider (`docs/v617-architecture.md`, `docs/v666-architecture.md`):

| Model ID (`0xE116`) | SRNE Model | Battery | AC Output | Rated Power / Charge | Status |
|---:|---|---|---|---|---|
| **`0x14`** (`20`) | **HF4850S80-H** (`SR-HF4850S80-H`) | 48 V | 230 V | 5.0–5.6 kW / 80 A | **Hardware-verified (`V6.17`)** |
| **`0x15`** (`21`) | **HF2430S80-H** (`SR-HF2430S80-H`) | 24 V | 230 V | 3.0–3.6 kW / 80 A | Same firmware model table (verify via `probe` + dump) |
| **`0x18`** (`24`) | **HF4850U80-H** (`SR-HF4850U80-H`) | 48 V | 120 V | 5.0 kW / 80 A | Same firmware model table (verify via `probe` + dump) |
| **`0x1A`** (`26`) | 48 V 100 A `6.6x` variant | 48 V | 230 V | 5.0–6.5 kW / 100 A | Present in `V6.64`/`V6.66` (`docs/porting-to-v666.md`) |

### 2. Other SRNE HF-Series Siblings (Different Voltage / MPPT Ratings)

Other members of the SRNE **HF** all-in-one hybrid family share the SRNE Modbus RTU protocol and often use the same or closely related `TMS320F28069` DSP control board (verify via `probe` + Flash dump):

- **24 V / 230 V (`S`-series):** `HF2430S40-75`, `HF2430S60-100`, `HF2430S80-H` (`SR-HF2430S80-H`, also sold as `HF2433S80-H` 3.3 kW)
- **24 V / 120 V (`U`-series):** `HF2430U60-100`, `HF2430U80-H` (`SR-HF2430U80-H`)
- **48 V / 230 V (`S`-series):** `HF4830S60-H`, `HF4830S80-H`, `HF4830S80-145`, `HF4840S80-145`, `HF4850S80-145`, `HF4850S80-H` (`SR-HF4850S80-H`)
- **48 V / 120 V (`U`-series):** `HF4825U80-145`, `HF4830U80-145`, `HF4835U80-145`, `HF4835U80-H`, `HF4850U80-H` (`SR-HF4850U80-H`)

> **Distinct SRNE Families (Not Interchangeable):** Newer SRNE product lines (`HYP`, `ASP`, `ASF`, `HES`/`HESP`, `ABP`, `HFP`) are distinct hardware platforms even when they share the SRNE Modbus RTU register map.

### 3. Third-Party ODM Rebrands Built on the SRNE Platform

SRNE acts as an ODM manufacturer for several solar brands. The following models are documented in community integrations as SRNE-built hardware (many run SRNE `6.6x` or HF-series DSP firmware — always check `0x0014` and dump first):

- **EASun Power:** `ISolar SMX II` (3.6 kW / 5.6 kW — confirmed running SRNE `6.6x` firmware such as `V6.63`), `ISolar MLV 3KW-U` (24 V / 120 V `SR-...` serial, SRNE `HF2430U60-100` class)
- **PowMr:** `POW-LVM3K-24V-H`, `POW-LVM3.5K-48V`, `POW-SunSmart` series *(SRNE platform)*
- **Eco-Worthy:** `3000W 24V` all-in-one hybrid inverter *(rebranded SRNE HF-series with WFBLE.DTU.PlugPro)*
- **SunGoldPower:** `SPH302460A-80A`, `SPH5048P` *(SRNE platform — verify exact DSP/firmware family via `probe`)*
- **MidNite Solar:** DIY-series hybrid inverters *(SRNE Modbus RTU platform)*
- **Regional SRNE `HSI` ODM rebrands:** **LogicPower** (`LP HSI 3500` / `LP HSI` series), **Agent** (`Agent HSI 3500`), **GTMT** (`GTMT HSI 3500`) *(SRNE OEM platform sharing Menu `08`/`32`/`33` and RJ45 RS485 Pin `7`/`8` — verify exact DSP/firmware via `probe` + dump)*

> **Commonly Confused Non-SRNE Inverters (NOT Compatible):** Do not confuse SRNE ODM units with Voltronic/Axpert, Luxpower, or Sumry models sold under similar brand names — for example **PowMr `POW-HVM5.5K-48V-P`** (Voltronic), **EG4 `6500EX-48`** (Voltronic), **EG4 `6000XP`** (Luxpower), and **EG4 `3000EHV-48`** (Sumry).

### 4. Keywords & Search Topics

`SRNE` · `HF4850S80-H` · `HF4850U80-H` · `HF2430S80-H` · `HF2433S80-H` · `HF2430U80-H` · `HF2430S60-100` · `HF2430U60-100` · `HF4850S80-145` · `HF4830S80-H` · `HF4835U80-H` · `EASun ISolar SMX II` · `ISolar MLV` · `PowMr POW-LVM` · `PowMr SunSmart` · `Eco-Worthy 3000W` · `SunGoldPower SPH` · `MidNite DIY` · `LogicPower LP HSI` · `Agent HSI` · `GTMT HSI` · `TMS320F28069` · `C28x` · `CLA1` · `Modbus RTU` · `XMODEM-1K` · `JK BMS` · `Pylontech BMS` · `solar inverter firmware`

---

## Contributing & Support

- **Questions, setup help, compatibility:** [Discussions](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/discussions)
- **Results from your inverter** (any model or ODM rebrand, success or failure): [Hardware report](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/issues/new?template=hardware_report.yml)
- **Bugs:** [Bug report](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/issues/new?template=bug_report.yml)
- **Safety or security issues** (anything that could damage hardware or bypass safety checks): report privately, see [`SECURITY.md`](SECURITY.md)
- **Code & docs:** see [`CONTRIBUTING.md`](CONTRIBUTING.md). All participants follow the [Code of Conduct](CODE_OF_CONDUCT.md).

---

## License

MIT License — see [`LICENSE`](LICENSE).
