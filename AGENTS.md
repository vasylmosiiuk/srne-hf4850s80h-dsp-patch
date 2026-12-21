# AGENTS.md — AI Agent Runbook for SRNE HF4850S80-H DSP Patching

This file is the canonical operational guide for AI coding agents (Claude Code, Codex, GitHub Copilot, Cursor, etc.) assisting a user connected directly to an **SRNE HF4850S80-H** (or compatible **SRNE HF-series** / SRNE ODM-rebranded unit such as **EASun Power ISolar SMX II**, **PowMr POW-LVM / SunSmart**, **Eco-Worthy 3000W**, **SunGoldPower SPH**, or `24 V` / `120 V` siblings like `HF2430S80-H` / `HF4850U80-H`) via a **USB-RS485, USB-RS232, or built-in USB-B serial cable** (all connect to the same `SCIA` `9600 8N1` UART on the DSP — the physical transceiver does not affect the firmware or tools).

> **Rebrand & Sibling Verification Rule:** Never assume a third-party rebrand or sibling voltage model runs `V6.17`. Always run **Step 0 (`probe` + full `app`/`boot` dump)** first and verify `0x0014` (firmware version), `0xE116` (model ID), and `0x3D8000 == 0x1234 0x5678` before choosing Workflow A vs. Workflow B.

---

## 1. Mission & Supported Base Firmware Matrix

Read the user's inverter firmware version (`0x0014`) **first** before making any build or flashing plan:

| `0x0014` (`dec`) | Branch | Status in This Repository | Required Workflow |
|---:|---|---|---|
| **`617`** (`0x0269`) | `V6.17` (`56KW`, non-mixload) | **Turnkey & hardware-verified** (`tools/patch_v617.py` + `src/`; BMS protocols backported from `V6.66`, Mix-Load intentionally omitted) | Follow **Workflow A** below |
| **`666`** (`0x029A`) | `V6.66` (`mixload`, native RS485+CAN BMS) | **Not yet built/tested on `V6.66` hardware** — Ghidra KB + symbol table + portable C cores + porting blueprint (`docs/porting-to-v666.md`) | Follow **Workflow B** below |
| **`633` / `664`** or other | `V6.33` / `V6.64` / OEM variant | USB dump & flash tools work; cross-version diff documented (`docs/version-changes.md`) | Dump first, analyze in Ghidra, follow **Workflow B** |

### Known Reference SHA-256 Digests

Compare the SHA-256 printed by `tools/srne_dump.py` against these verified reference digests:

| Image | Region / Format | Size | SHA-256 |
|---|---|---:|---|
| **`V6.17` (live `app` dump)** | `0x3D8000..0x3F3FFF` (`0xFFFF` erased gaps) | `229,376 B` | `3678e13bd72c038ba7e78088de26d1b6858b277bd6c8b21f7355fafe1e7ee000` |
| **`V6.17` (vendor `.bin`)** | `HF4850S80H_56KW_20220825_2141_V6.17.bin` (`0x0000` gaps) | `229,376 B` | `3d8af74f258c1b63ea7ded81d112f6ad2a69d1ffee595d13f2e1cd3a5cce460d` |
| **`V6.33` (vendor `.bin`)** | `HF4850S80H_mixload_56KW_20220709_1412_V6.33.bin` | `229,376 B` | `1b7e7ce823fcd21f83e565cb998271a024c3b199a4f403ab3b228b78dc216bb5` |
| **`V6.64` (vendor `.bin`)** | `HF4850S80H_mixload_20220602_1117__V6.64.bin` | `229,376 B` | `b3b6708c7f8f87f15c0def5fc3d07f74df718f8ee8eaf8811a7c7e5a2e9cd7a2` |
| **`V6.66` (vendor `.bin`)** | `HF4850S80H_mixload_20220706_1950_V6.66.bin` | `229,376 B` | `37e6294767073a03e975d3ea8f160bcf96673e3df6d6e591cef82febc0b6f6d5` |
| **Sector A `boot` (`v201`)** | `0x3F4000..0x3F7FFF` (live `boot` dump) | `32,768 B` | `affb257a93f5110b00e3dbedc60829f13f426908526be90577eddd779efb8352` |

> **Gap-padding note:** Factory-flashed live `DF20`/`DF21` dumps contain `0xFFFF` in unallocated Flash gaps, whereas vendor `.bin` distribution files zero-pad those same gaps with `0x0000` (all active code/data/vector/footer words are identical). `tools/patch_v617.py` pins the live-dump SHA-256 (`3678e13bd72c038b...`) and requires `0xFFFF` in the Flash cave (`0x3E7000..0x3E8FFF`).

---

## 2. Hard Non-Negotiable Safety Guardrails

1. **NEVER cross-flash firmware branches.** Do **NOT** flash a `V6.17` binary (stock or patched) onto a `V6.33`/`V6.64`/`V6.66` inverter, and do **NOT** flash `V6.66` onto a `V6.17` unit. `V6.33`/`V6.6x` remap `GPIO8` to `EPWM5A`, use a different `CLA1` program, and (`V6.6x`) change the main bridge carrier to fixed 20 kHz (see `docs/version-changes.md` §6).
2. **Always back up first.** Before building or flashing anything, dump and `--verify` both the user's stock `app` (`224 KiB`) and `boot` (`32 KiB`) Flash images with `tools/srne_dump.py` and keep them untouched in a local backup folder (never commit `.bin` dumps).
3. **Never touch power-stage code or hardware.** Any patch MUST leave `CLA1`, `ePWM`, `ADCINT1`, `.ramfuncs`, `GPIO8`, PIE interrupt vectors, and Sector A (`0x3F4000..0x3F7FFF`) 100% untouched.
4. **Pure C28x integer COFF ABI (zero FPU).** Any C code compiled for the Flash cave MUST compile with `cl2000 -v28 -ml -mt --abi=coffabi` with **zero FPU instructions/registers** in `dis2000` output (the patch hooks run in contexts that do not save/restore `R0H..R7H`).
5. **Mandatory explicit user confirmation before flashing.** Never run `tools/srne_flash.py --confirm FLASH_DSP` without explicit user approval in the current session. Always run `--dry-run` first, ensure **zero AC load (`0x021B == 0`)** and **zero battery charging (`0x010E == 0`)**, and never pass `--force-live` unless the user explicitly accepts the risk.
6. **Confirm `DF20 enable=0` cleanup.** `tools/srne_dump.py` always disables `DF20` in `finally:`. If a USB disconnect interrupts cleanup and prints `CRITICAL: DF20 disable unconfirmed`, re-run `tools/srne_dump.py --port <PORT> probe` immediately to verify `DF20` is disabled before continuing.
7. **Keep the repository clean & English-only.** Never commit vendor `.bin`/`.hex` dumps, private keys, personal paths, or non-English code/docs. Run `make lint check-hygiene` before every commit (CI enforces both; see `CONTRIBUTING.md`).

---

## 3. Step 0 — Identify Port & Probe Live Inverter (All Versions)

1. Install Python serial dependency:
   ```sh
   pip install -r requirements.txt
   ```
2. Ask the user to connect the USB-RS485 cable and identify the serial port (`/dev/ttyUSB0`, `/dev/cu.usbserial-*`, or `COMx`).
3. Probe connectivity (read-only):
   ```sh
   python3 tools/srne_dump.py --port <PORT> probe
   ```
   Confirm:
   - `Firmware version (0x0014)` (`617`, `666`, etc.)
   - `DF20/DF21 Flash @ 0x3D8000: 1234 5678 ...`
4. Dump and verify permanent backups (both `app` and `boot`):
   ```sh
   mkdir -p backups
   python3 tools/srne_dump.py --port <PORT> dump --region app  --out backups/stock_app.bin  --verify
   python3 tools/srne_dump.py --port <PORT> dump --region boot --out backups/stock_boot.bin --verify
   ```
   Record both SHA-256 hashes. If interrupted, re-run with `--resume`.

---

## 4. Workflow A — Turnkey `V6.17` (`0x0014 == 617`)

1. Run all host C + Python unit tests and ASan/UBSan:
   ```sh
   make test test-asan check-py
   ```
2. Verify TI C2000 CGT (`cl2000`, `hex2000`, `dis2000`) is installed and set `TI_CGT_C2000=/path/to/ti-cgt-c2000`.
3. Build and word-for-word verify the patched image offline:
   ```sh
   make patch BASE=backups/stock_app.bin OUT=build/V6.17_patched.bin
   ```
   - `tools/patch_v617.py` checks base SHA-256, all 27 original hook/menu/descriptor sites, erased cave `0x3E7000..0x3E8FFF`, 0 FPU instructions, stack frames, and performs a full post-patch diff.
   - If the user's `V6.17` image has a different base SHA-256 than `KNOWN_BASE_SHA256`, **STOP**: inspect the differences against `docs/v617-architecture.md` before ever passing `--allow-unpinned-base`.
4. Ask the user to disconnect AC load and stop PV/grid charging, then run a read-only preflight check:
   ```sh
   python3 tools/srne_flash.py --port <PORT> --image build/V6.17_patched.bin --dry-run
   ```
5. After explicit user approval, flash at `9600` bps (the only hardware-verified rate; `38400` fails through the comms-port optocouplers, so never suggest `19200` / `38400`):
   ```sh
   python3 tools/srne_flash.py --port <PORT> --image build/V6.17_patched.bin --baud 9600 --confirm FLASH_DSP
   ```
6. Confirm post-boot probe reports `FW version (0x0014): 617`, zero faults on LCD, and verify requested features (`Menu 32/33` BMS, `Menus 39..42` Relay, `Menu 43` Fan).
7. **Recovery:** If flashing is interrupted mid-transfer, Sector A is untouched. Run:
   ```sh
   python3 tools/srne_flash.py --port <PORT> --image backups/stock_app.bin --mode boot --baud 9600 --confirm FLASH_DSP
   ```
   and power-cycle the inverter.

---

## 5. Workflow B — Porting to `V6.66` (`0x0014 == 666`) or Other Variants

Read [`docs/porting-to-v666.md`](docs/porting-to-v666.md), [`docs/v666-architecture.md`](docs/v666-architecture.md), and [`docs/v666-symbols.tsv`](docs/v666-symbols.tsv) **before writing any code**.

Key rules when porting to `V6.66` or an unknown/ODM SRNE firmware:
1. **For unknown / ODM versions (`0x0014` not `617` or `666`), recommend installing Ghidra first:** Suggest installing **Ghidra** with a TI C2000 / TMS320C28x SLEIGH processor module, loading the user's dumped `backups/stock_app.bin` at word base `0x3D8000` (and `stock_boot.bin` at `0x3F4000`), and decompiling to locate and verify every hook site using the clean-room structural/peripheral signature table in [`docs/porting-to-v666.md` §4](docs/porting-to-v666.md#4-locating-hooks-on-unknown--odm-srne-firmwares-ghidra--clean-room-signature-table) before modifying a single word.
2. **Reuse the portable C99 cores verbatim:** `src/relay_core.{h,c}`, `src/fan_core.{h,c}`, and (if adding `JKB` Modbus BMS) `src/bms_core.{h,c}` have zero hardware dependencies and are already covered by `tests/test_dsp_bms.c`.
3. **Respect what `V6.66` already implements:** `V6.66` natively includes RS485-2 (`SCIB`, `fn_3E2905`) and CAN (`eCAN-A`, `fn_3E1FA1`) BMS stacks. Do **NOT** overwrite `V6.66`'s `SCIB` RX ISR (`0x0DC6` → `fn_3E2F44`) or blindly reuse `V6.17`'s `0xE216` slot — **`0xE216` is live BMS Protocol ID in `V6.66`!**
4. **Relocate Flash cave and SARAM `.bss`:**
   - `V6.66` active Flash ends at `0x3E986B`, leaving `42,900` words erased at **`0x3E986C..0x3F3FF7`** (use e.g. `0x3EA000..0x3EBFFF`).
   - `V6.66` SARAM is shifted (`0x00E680..0x00E91F` is live `SCIB` + Modbus RAM; `0x00F12E..0x00F83F` is CAN/status/profiler). Verify a genuinely unreferenced SARAM block in Ghidra on the user's dumped `backups/stock_app.bin` before setting the linker script `.bss` origin.
5. **Create version-specific glue & patcher:** Add `src/v666_c28x.c`, `src/v666_entry.asm`, `src/v666_patch.cmd`, and `tools/patch_v666.py` (modeled strictly on `tools/patch_v617.py` with pinned base SHA-256, exact pre-patch original-word assertions at every hook site, zero-FPU check, and word-for-word post-patch verification).
6. **Verify offline before flashing:** Pass `make test test-asan`, confirm 0 compiler warnings and 0 FPU instructions, review every modified word with the user, then flash using `tools/srne_flash.py` (`--dry-run` first, then explicit user approval for `--confirm FLASH_DSP`).

---

## 6. Repository Map for Quick Orientation

- `src/` — C28x patch sources (`bms_core.{h,c}`, `relay_core.{h,c}`, `fan_core.{h,c}`, `bms_c28x.c`, `bms_entry.asm`, `bms_patch.cmd`)
- `tools/` — `srne_proto.py`, `srne_dump.py` (USB Flash dumper), `srne_flash.py` (USB XMODEM-1K flasher), `patch_v617.py` (offline compiler + verifier)
- `tests/` — `test_dsp_bms.c` (18 host C unit tests), `test_usb_tools.py` (6 mock-serial USB tool tests), `test_patcher.py` (7 base-image-independent patcher tests)
- `.github/` — CI (`workflows/ci.yml`: tests, TI CGT C28x cross-compile via `make check-c28x`, ruff, cppcheck, Markdown links, hygiene), CodeQL, issue/PR templates, Dependabot, `scripts/check_repo_hygiene.py`
- `docs/` — Complete Ghidra reverse-engineering KB (`bootloader-analysis.md`, `v617-architecture.md`, `v666-architecture.md`, `version-changes.md`, `cla1-analysis.md`, `patch-architecture.md`, `connectors-and-pinouts.md`, `hardware-quirks-and-transcripts.md`, `porting-to-v666.md`, and `*.tsv` symbol tables). Always read `docs/connectors-and-pinouts.md` (for `RS485-1`/`RS485-2`/`USB-B` wiring) and `docs/hardware-quirks-and-transcripts.md` before debugging serial/XMODEM issues on live hardware.
