# Hardware Quirks, Pitfalls & Live Wire Transcripts

This document records real-world hardware quirks, edge cases, and annotated wire transcripts discovered while reverse-engineering, dumping, patching, and live-flashing an **SRNE HF4850S80-H (`V6.17`, `TMS320F28069`)**. Reading this before touching a live inverter will save hours of debugging and prevent avoidable failures.

---

## 1. RS485 Comms Board Optocoupler Limit: Use `9600 bps` (Not `38400 bps`)

- **What static disassembly suggests:** Sector A's `0x0438` handler accepts `baud_code` up to `0x0500` (`128,000 bps`), and `38,400 bps` (`0x0180`) has only `+0.33%` DSP SCI divisor error (`docs/bootloader-analysis.md`).
- **What actually happens on live hardware:** The galvanic isolation optocouplers on the inverter's RS485 comms board **smear bit edges at `38,400 bps`**, causing framing/CRC errors and XMODEM NAK retries.
- **Verified reliable speed:** **`9600 bps` (`baud_code = 0x0000`) is bit-perfect** across the comms board (`224/224` XMODEM-1K blocks, **`0` retries**, **`~262 s`** total wall-clock time including 7-sector Flash erase and post-flash reboot).
- **Rule:** Keep `tools/srne_flash.py --baud 9600` as default. Only experiment with `19200` or `38400` if you have a short, low-capacitance direct connection and verified clean eye diagrams.
- **RS485 vs. RS232 vs. USB-B on ODM Rebrands:** Some SRNE variants and third-party ODM rebrands expose `SCIA` via **RS232** (RJ45/DB9) or an onboard **USB Type-B** bridge instead of RS485. Because the `TMS320F28069` speaks the exact same `SCIA` `9600 8N1` protocol behind all three transceivers, **firmware images and `tools/srne_{dump,flash}.py` work identically** — and the same galvanic isolation optocoupler speed caveat applies, so keep `9600 bps` as the default.

---

## 2. Live Wire Transcript: `DF20`/`DF21` Diagnostic Flash Readout

All frames below are **Modbus RTU @ `9600 8N1`**, Slave ID `1`, half-duplex RS485 (CRC-16/Modbus appended little-endian `[CRC_LO, CRC_HI]`).

### Step A — Ensure Sampler Disabled (`cmd 0x02, enable = 0`)
```text
TX (19 B): 01 10 DF 20 00 05 0A  02 00 00 00 00 00 00 00 00 00  <CRC_LO> <CRC_HI>
RX  (8 B): 01 10 DF 20 00 05                                     <CRC_LO> <CRC_HI>
```

### Step B — Select Physical C28x Word-Address Mode (`cmd 0x00, mode = 0`)
```text
TX (19 B): 01 10 DF 20 00 05 0A  00 00 00 00 00 00 00 00 00 00  <CRC_LO> <CRC_HI>
RX (11 B): 01 03 04  00 00 00 01 00 01                           <CRC_LO> <CRC_HI>
```
> **Firmware Quirk #1 (Non-Standard 11-Byte Reply):** The DSP's `DF20 cmd 0x00` handler writes `FC = 0x03` and **`byte_count = 0x04`**, yet appends **6 payload bytes** (`00 00 00 01 00 01`) followed by a 2-byte Modbus CRC-16 computed over all **9** preceding bytes (`11` bytes total). Off-the-shelf Modbus libraries reject this frame as malformed; `tools/srne_proto.py:validate_df20_mode_rx()` handles it explicitly.

### Step C — Bind 8 Read Slots (`cmd 0x03`, slots `0..7` → `0x3D8000..0x3D8007`)
```text
TX (slot 0, 19 B): 01 10 DF 20 00 05 0A  03 00 00 3D 80 00 00 00 00 00  <CRC_LO> <CRC_HI>
RX  (8 B):         01 10 DF 20 00 05                                     <CRC_LO> <CRC_HI>
... (repeat for slots 1..7 with addresses 0x3D8001..0x3D8007)
```
> **Firmware Quirk #2 (Custom 8-Byte Exception Frame):** If the DSP rejects a `DF20` command, it returns an **8-byte** frame `01 90 DF 20 00 05 <CRC_LO> <CRC_HI>` instead of a standard 5-byte Modbus exception.

### Step D — Enable Sampler (`cmd 0x02, enable = 1`), Wait Settle, Read `DF21`
```text
TX (enable, 19 B): 01 10 DF 20 00 05 0A  02 01 00 00 00 00 00 00 00 00  <CRC_LO> <CRC_HI>
RX  (8 B):         01 10 DF 20 00 05                                     <CRC_LO> <CRC_HI>

[wait >= 25 ms settle time for DSP sampler tick]

TX (DF21,   8 B):  01 03 DF 21 00 08                                     <CRC_LO> <CRC_HI>
RX (21 B):         01 03 10  12 34 56 78 00 00 7F A0 00 00 7F A0 00 00 7F A0  <CRC_LO> <CRC_HI>
                             ^^^^^ ^^^^^  <- 0x3D8000=0x1234, 0x3D8001=0x5678 (app magic)
```

### Step E — Streaming & Mandatory Cleanup
- **In-place slot updates:** Each `cmd 0x03` slot write executes a single atomic 32-bit `MOVL` into the DSP's slot table. During a sequential dump, slots `0..7` can be overwritten while enabled (saving 2 transactions per 8-word block), provided every slot always holds a valid Flash address (`0x3D8000..0x3F7FFF`).
- **Always disable on exit:** Always send `cmd 0x02, enable = 0` in `finally:` (with retries) so the inverter's internal debug sampler is never left active after a dump, error, or Ctrl-C.

---

## 3. Live Wire Transcript: `0x0438` Bootloader Handoff & XMODEM-1K Flash

Annotated sequence from a verified live `V6.17` flash (`224/224` blocks @ `9600 bps`, `0` retries, `262 s`):

### Step 1 — Preflight Probes (`9600 8N1`)
```text
TX (0x0014 FW ver):  01 03 00 14 00 01 <CRC>  ->  RX: 01 03 02 02 69 <CRC>   (617 = V6.17)
TX (0x021B AC load): 01 03 02 1B 00 01 <CRC>  ->  RX: 01 03 02 00 00 <CRC>   (0 W — safe)
TX (0x010E Chg pwr): 01 03 01 0E 00 01 <CRC>  ->  RX: 01 03 02 00 00 <CRC>   (0 W — safe)
```
> **Safety Pitfall:** Neither `V6.17` (`fn_3DA7A3`) nor `V6.66` (`fn_3DB903`) checks standby status or load before accepting `0x0438`. Sending `0x0438` under load immediately shuts down ePWM outputs (`power_stage_safe_shutdown`) and erases Flash! Always enforce the zero-load/charge interlock on the host.

### Step 2 — Enter Sector A Bootloader (`FC 0x10`, `0x0438`, `mode=0`, `baud_code=0x0000`)
```text
TX (13 B): 01 10 04 38 00 02 04  00 00  00 00  <CRC_LO> <CRC_HI>
RX  (8 B): 01 10 04 38 00 02                   <CRC_LO> <CRC_HI>
```
> **Quirk #3 (Lost-Echo Ambiguity):** If the 8-byte echo is dropped on RS485, the DSP may already have jumped into Sector A and begun erasing Flash. Before retrying `0x0438`, probe `0x0014`: if `0x0014` no longer answers, assume the DSP entered Sector A and proceed directly to waiting for `'C'`.

### Step 3 — Sector B–H Erase & XMODEM Sync (`'C'`)
```text
[DSP shuts down PWM, writes RAM mailbox 0x0050..0x0058, jumps to 0x3F7FF6]
[Sector A runs Flash2806x_Erase(0xFE) across Sectors B..H: ~14 s typical, up to ~84 s worst-case]
RX (1 B):  43  ('C' — bootloader ready for XMODEM-1K CRC-16)
```
> **Quirk #4 (Silent Erase Window):** Do **not** transmit abort bytes or extra Modbus polls while waiting for `'C'`; wait up to **`120 s`**. Sector A erases Sectors B–H **before** sending `'C'`.

### Step 4 — 224 × Big-Endian XMODEM-1K Blocks (`0x3D8000..0x3F3FFF`)
```text
Block 1 (1029 B):
  [0]        = 0x02 (STX)
  [1]        = 0x01 (seq = 1)
  [2]        = 0xFE (0xFF - seq)
  [3..1026]  = 512 C28x 16-bit words in BIG-ENDIAN [hi, lo] wire order
               (e.g. LE dump bytes `34 12 78 56` -> wire bytes `12 34 56 78`)
  [1027..1028] = CRC-16/XMODEM (poly 0x1021, init 0x0000) over [3..1026], big-endian

TX (1029 B): 02 01 FE  12 34 56 78 00 00 7F A0 ...  <CRC_HI> <CRC_LO>
RX    (1 B): 06  (ACK)
...
Block 224 (seq = 0xE0):
TX (1029 B): 02 E0 1F  ... 12 34 56 78 9A BC DE F0 FE DC BA 98 76 54 32 10  <CRC_HI> <CRC_LO>
RX    (1 B): 06  (ACK)
```
> **Quirk #5 (10 s Bootloader Byte Timeout):** Sector A waits `10 s` before timing out an incomplete block and sending `NAK` (`0x15`). The host ACK timeout **must exceed `10 s`** (`12.5 s` in `tools/srne_flash.py`), plus `>= 250 ms` line-silence settle before any retransmission.
>
> **Quirk #6 (Sequence Wrap `255 -> 1`):** Sector A wraps block numbers `255 -> 1` (not `0`). A 224 KiB image (`224` blocks) stays below the wrap, but `tools/srne_proto.py` implements the exact `255 -> 1` wrap.

### Step 5 — End of Transmission (`EOT`) & Post-Boot Verification
```text
TX (1 B):  04  (EOT)
RX (1 B):  06  (ACK)

[Sector A clears RAM mailbox 0x0050..0x0058 and triggers WDT reset; wait ~6.5 s at 9600 8N1]

TX (0x0014 FW ver): 01 03 00 14 00 01 <CRC>  ->  RX: 01 03 02 02 69 <CRC>  (617 — booted cleanly!)
```

> **Quirk #7 (Recovery Timing After Failed Non-9600 Flash):** If an XMODEM session fails or aborts after switching baud rate, Sector A can remain at the target baud for `100..200 s` before WDT-resetting back to `9600 bps`. That is why `tools/srne_flash.py --mode boot` polls `0x0438` at `9600 bps` for up to **`240 s`** (or immediately recovers on a full inverter power cycle).

---

## 4. Factory `V6.17` Firmware & Peripheral Quirks Found During Patching

| Area | Verified Quirk / Pitfall | How the Patch Handles It |
|---|---|---|
| **Unused 24C64 EEPROM slots** | Unused parameter slots (`0xE215`, `0xE217`, `0xE218`) hold **`0x7FFF`** on a stock unit, which `table_desc_e200` clamps to descriptor `max` at boot. | `0xE215` uses `max = 5` and `0xE217` uses `max = 8` as boot sentinels; `bms_comms_hook()` normalizes both to `0` (`STD`) and clears `0xE218` on the very first tick before power stages start. |
| **Open heatsink NTC sensor** | Stock `V6.17:fn_3E15D4` saturates an open/disconnected NTC thermistor to **`-35.0 °C` (`-350`)**. A naive temperature-driven fan curve would see `-35.0 °C` as cold and stop the fans! | `src/fan_core.c` checks `T_DCDC <= -30.0 °C` or `T_DCAC <= -30.0 °C` and immediately falls back verbatim to stock `fn_3E161A()` (`use_stock = 1`). |
| **24C64 EEPROM wear on `FC 0x06`** | Factory `fn_3DA171` persists every Modbus `FC 0x06` write to the external 24C64 EEPROM (~100k–1M cycle limit). | Hook 9 (`modbus_persist_hook` @ `0x3DA175`) skips EEPROM writes for volatile remote-control register `0xE218` so external automation can toggle the relay indefinitely with zero EEPROM wear and guaranteed OFF state on reboot. |
| **`LSPCLK` difference (Boot vs App)** | Sector A bootloader runs `LOSPCP = 2` (`LSPCLK = 22.5 MHz`), whereas `V6.17` application runs **`LOSPCP = 3` (`LSPCLK = 15.0 MHz`, `9600 bps` → `BRR = 194 = 0x00C2`)**. | `bms_scib_init()` reads `SYS_LOSPCP` (`0x701B`) dynamically at runtime to compute `SCIB_HBAUD`/`SCIB_LBAUD` accurately. |
| **No FPU register save in hooked contexts** | `task_fpu_metering` uses FPU32 (`R0H..R7H`), but Timer 1 ISR and `task_comms` hooks do not save/restore FPU registers. | All patch C code compiles as pure C28x integer COFF ABI (`cl2000 -v28 -ml -mt --abi=coffabi`), and `tools/patch_v617.py` fails the build if `dis2000` finds a single FPU instruction or `R0H..R7H` reference. |
| **Cross-branch hardware difference (`GPIO8`)** | `V6.33`/`V6.64`/`V6.66` remap `GPIO8` to `EPWM5A`, replace the `CLA1` program, and (`V6.6x`) run a fixed 20 kHz carrier instead of `V6.17`'s line-locked carrier. | Never cross-flash `V6.17` ↔ `V6.33`/`V6.6x`. Always patch the exact dumped base branch (`docs/version-changes.md` §6, `docs/porting-to-v666.md`). |
| **`SCIB` (`RS485-2`) BMS live verification** | Both Pylontech ASCII (`Menu 33 = 3`, >132,000 frames) and native JK BMS RS485 Modbus V1.0/V1.1 (`Menu 33 = 9` / `JKB`, Slave `0x01`, `9600 8N1`, registers `0x1290`/`0x1004`/`0x106C`) interoperate cleanly at `9600 8N1`. | Note that native `JKB` polls at **`9600 8N1`** (JK BMS protocol `013`), matching the inverter's `SCIB` optocoupler bandwidth. |
