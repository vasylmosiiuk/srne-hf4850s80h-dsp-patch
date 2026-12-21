# SRNE HF4850S80-H DSP Bootloader — Reverse-Engineering Notes

Subject: the TI TMS320F28069 bootloader that occupies Flash Sector A
(`0x3F4000..0x3F7FFF`, 16 Ki words = 32 KiB) on the SRNE HF4850S80-H control
board, as read out live from the device.

| Item | Value |
|---|---|
| Dump file | `srne_boot_v617.bin` (user-dumped Sector A image, not distributed) |
| Size | 32,768 bytes = 16,384 little-endian 16-bit words, word `i` = address `0x3F4000 + i` |
| SHA-256 | `affb257a93f5110b00e3dbedc60829f13f426908526be90577eddd779efb8352` |
| Dump metadata | `verified_on_device: false` (the dump was not read back twice and compared) |
| Symbols | [`bootloader-symbols.tsv`](bootloader-symbols.tsv) — all 82 Ghidra functions plus 9 extra RTS/ramfunc entry points |

## 0. Method and evidence rules

- Disassembly comes from Ghidra (TMS320C28x language). Each function was also
  disassembled with a linear sweep, and the analysis added notes on `DP`
  pages, peripheral registers and RAM variables.
- **Ghidra pseudo-C for C28x is not trusted.** Every behaviour below was
  checked against the instruction listing. Where the pseudo-C and the
  assembly disagree, the assembly wins.
- Each claim is labelled:
  - **Confirmed**: read directly from instructions or data words, with the
    address given.
  - **Inferred**: a consistent interpretation that relies on TI
    documentation, conventions or arithmetic not visible in the dump.
  - **Open**: not resolved.
- Observation, source address and interpretation are kept in separate
  columns or paragraphs.
- Variables are named by RAM address (for example `CC51` means the word at
  `0x0000CC51`). All RAM is 16-bit word addressed.

---

## a. Silicon, clocks, CSM and Sector A memory map

### a.1 Silicon

| Observation | Source | Interpretation | Status |
|---|---|---|---|
| Uses PIE, eCAN-A at `0x6000`, SCI-A at `0x7050`, GPIO ports A and B, `Device_cal` at OTP `0x3D7C80`, ROM entries `0x3FFEBD` and `0x3FFEBB`, and Flash `0x3D8000..0x3F7FFF` (8 sectors of 16 Ki words) | many; see below | TMS320F2806x family with 128 Ki words of Flash, which is the F28069 (same as the application dump) | **Confirmed** (family), **Inferred** (exact part from Flash size) |
| `LCR 0x3D7C80` between ADC clock enable and disable | `0x3F60F2` InitSysCtrl | TI `Device_cal()` in TI OTP: loads ADC and oscillator trims | **Confirmed** |

### a.2 Clock tree

| Observation | Source | Interpretation | Status |
|---|---|---|---|
| `XtalOscSel` is the only clock-source routine called. `IntOsc1Sel`, `IntOsc2Sel` and `ExtOscSel` are never called. | `0x3F624C`; callgraph | OSCCLK comes from the external crystal | **Confirmed** |
| `InitPll(PLLCR=9, DIVSEL=2)`; the `MCLKSTS` (missing clock) check ends in `ESTOP0` | `0x3F611E` | SYSCLKOUT = OSCCLK × 9 / 2 | **Confirmed** |
| Constant `0x055D4A80` = 90,000,000 in the dead SCI baud helper | `0x3F5D25` | Design SYSCLKOUT = **90 MHz**, so the crystal is 20 MHz | **Confirmed** (90 MHz constant), **Inferred** (20 MHz crystal) |
| Timer0 counts are divided by `0x15F90` = 90,000 per ms | `0x3F65F6` | 90 MHz Timer0 clock, prescaler 0 | **Confirmed** |
| `LOSPCP = 2`; SCI baud uses constant `0x015752A0` = 22,500,000 | `0x3F61A1`, `0x3F5CBA` | LSPCLK = SYSCLKOUT / 4 = **22.5 MHz** | **Confirmed** |
| `Flash_CPUScaleFactor` (`0x0D04`) = `0x012000BC`; `Flash_CallbackPtr` (`0x0D02`) = `0xA000` | `0x3F5BD1..0x3F5BDB` | TI ROM Flash API variables. The value is 1048576 × 200 / 11.111 ns, so CPU_RATE = 11.111 ns (90 MHz). | **Confirmed** (writes), **Inferred** (API meaning) |
| Timer0: `PRD = 0x50775D7F`, `TPR = 0`, `TSS` pulse with `TRB`, free running, no interrupt | `0x3F5BE0..0x3F5BEF` | Period 1,350,000,000 counts = 15.0 s; elapsed-time helpers correct one wrap | **Confirmed** |
| Watchdog: `DisableDog` (`WDCR = 0x68`) at reset; re-enabled with `WDCR = 0x28` only at the end of an upgrade | `0x3F6116`, `0x3F66C3`, `0x3F5CB6` | WDT is off for the whole bootloader session and is used as a deliberate reset. With INTOSC1 at 10 MHz and WDPS = /1, the reset fires about 13 ms later. | **Confirmed** (writes), **Inferred** (timing) |
| `FBANKWAIT` / `FOPT` / `FlashRegs` are never written | whole image | Code runs from Flash with the reset-default (slowest) wait states, so `busy_delay` is not calibrated | **Confirmed** (no writes), **Inferred** (effect) |
| `InitPll` takes a `DIVSEL == 3` branch that calls RAM `DSP28x_usDelay` at `0xA008` | `0x3F611E` | That path would run before the ramfuncs are copied, so it would execute uninitialised RAM. It is latent and not taken, because `DIVSEL = 2`. | **Confirmed** |

### a.3 Boot ROM API and OTP

| Address | Use | Status |
|---|---|---|
| `0x3D7C80` | `Device_cal` (TI OTP), called from `InitSysCtrl` | **Confirmed** call, **Inferred** name |
| `0x3FFEBD` | Called with `AL = 0x00FE` and `XAR4 = &status (0xCC5E)`; `AL` is the return code. This matches ROM `Flash_Erase(SectorMask, &FLASH_ST)`. | **Confirmed** call, **Inferred** identity |
| `0x3FFEBB` | Called with `XAR4 = flash address`, `XAR5 = &word (0xCDC2)`, `ACC = 1`, and `&status (0xCC5E)` on the stack; `AL` is the return code. This matches ROM `Flash_Program(Addr, Buf, Len, &FLASH_ST)`. | **Confirmed** call, **Inferred** identity |
| OTP / user OTP | No other OTP reads or writes | **Confirmed** |

### a.4 Code Security Module

| Observation | Source | Interpretation | Status |
|---|---|---|---|
| `csm_unlock_ffff` writes `KEY0..7` from table `0x3F66D5..0x3F66DC` (all eight words are `0xFFFF`) and dummy-reads PWL `0x3F7FF8..0x3F7FFF` | `0x3F5A57` | TI unlock sequence with an all-`0xFFFF` password | **Confirmed** |
| PWL words in the dump at `0x3F7FF8..0x3F7FFF` are all `0xFFFF` | dump | The CSM is **unsecured** (blank password), so JTAG and the Flash API are unrestricted. A secured part would also read back as zeros. | **Confirmed** |
| Return value is `0x000A` if `CSMSCR.SECURE` stays set; the caller executes `ESTOP0` | `0x3F5C5E..0x3F5C63` | A secured device would halt rather than upgrade | **Confirmed** |
| `CSM_RSVD` `0x3F7F80..0x3F7FF5` is all `0x0000` | dump | Required TI fill; the part is not locked out | **Confirmed** |

### a.5 Sector A memory map

| Range | Content | Status |
|---|---|---|
| `0x3F4000..0x3F4001` | `LB 0x3F5BC4` — **warm entry** straight into `boot_main` | **Confirmed** |
| `0x3F4002..0x3F400D` | `ramfuncs` load image (12 words) → copied to RAM `0xA000..0xA00B` by `boot_main` | **Confirmed** |
| `0xA000` (RAM) | Flash API callback: `INC 0xCC4D`; `GPATOGGLE` GPIO26 | **Confirmed** |
| `0xA008` (RAM) | TI `DSP28x_usDelay` (`(5n + 9)` cycles) | **Confirmed** |
| `0x3F400E..0x3F4EFF` | `0xFFFF` (erased) | **Confirmed** |
| `0x3F4F00` | `0x00C9` (decimal 201), never referenced by code | **Open** (a bootloader version or build ID is plausible) |
| `0x3F4F01` | `0xFFFF` | **Confirmed** |
| `0x3F4F02..0x3F5F25` | Application-level `.text` (Modbus, eCAN, XMODEM, I²C, EEPROM, boot logic) | **Confirmed** |
| `0x3F5F26..0x3F60F1` | 92 PIE default ISR stubs × 5 words; 91 are `ASP; CLRC #0x42; CLRC AMODE; ESTOP0; SB $`, and the one at `0x3F60E3` is `EMPTY_ISR` (`NASP; IRET`). They are never installed in the PIE. | **Confirmed** |
| `0x3F60F2..0x3F6284` | TI `F2806x_SysCtrl.c` template (`InitSysCtrl`, `InitPll`, oscillator selects, `CsmUnlock`, `DisableDog`, `ServiceDog`) | **Confirmed** |
| `0x3F6285..0x3F64CF` | FIFO, EEPROM address map, I²C EEPROM driver | **Confirmed** |
| `0x3F64D0..0x3F6537` | eCAN1 and eCAN0 ISRs (never vectored) | **Confirmed** |
| `0x3F6538..0x3F6591` | RTS `FS$$MPY` (linked, unreferenced) | **Inferred** |
| `0x3F6592..0x3F65E5` | `_c_int00` (`SP = 0x0060`) | **Confirmed** |
| `0x3F65E6..0x3F6616` | `busy_delay`, `timer0_elapsed_ge_ms` | **Confirmed** |
| `0x3F6617..0x3F66AA+` | RTS `abort`, `C$$EXIT`, `exit`, `FS$$TOL` (`0x3F6640`), `copy_in`, `memcpy`, `_args_main` | **Confirmed** / **Inferred** (`FS$$TOL`) |
| `0x3F66C3..0x3F66CB` | `wd_disable` → `LB _c_int00` | **Confirmed** |
| `0x3F66CC..0x3F66D4` | `_register_unlock`, `_register_lock`, `_nop` | **Confirmed** |
| `0x3F66D5..0x3F66DC` | CSM key table (8 × `0xFFFF`) | **Confirmed** |
| `0x3F66DD..0x3F66E9` | Interrupt intrinsics, `_system_pre_init` (returns 1), `_system_post_cinit` | **Confirmed** |
| `0x3F66EA..0x3F67E9` | Modbus CRC-16 table (256 words; byte-swapped `0xA001` table: `0x0000, 0xC1C0, 0x81C1, 0x4001, …`) | **Confirmed** |
| `0x3F67EA..0x3F6897` | COFF `.cinit` records (size word: negative = word count; 32-bit address; data). See a.6. | **Confirmed** |
| `0x3F6898..0x3F7F7F` | `0xFFFF` | **Confirmed** |
| `0x3F7F80..0x3F7FF5` | `CSM_RSVD`, all `0x0000` | **Confirmed** |
| `0x3F7FF6..0x3F7FF7` | `codestart`: `LB 0x3F66C3` (Boot-to-Flash entry) | **Confirmed** |
| `0x3F7FF8..0x3F7FFF` | CSM password locations, all `0xFFFF` | **Confirmed** |

### a.6 `.cinit` and RAM layout

| Observation | Source | Status |
|---|---|---|
| `.cinit` initialises the following. Values that are not listed are 0. `CC48`–`CC51` (with `CC4B = 1` and `CC50 = 200`), `CC52`, `CC54`, `CC56` (32-bit), `CC5A = 0x3F3FF8`, `CC5C`, `CDC0`–`CDC4`, `CDC6`, `CDC8`, `CDCA = 0x03F8`, `CDCC`, `CC80`–`CC84`, `CC86`, `C800`, `C801`, `C804`, `C806`, `CC7A = 1`, `CC7C`, `CC7E`, and `CDBC = CDBE = 0x3F66D4` (`_nop`). | `0x3F67EA..0x3F6897` | **Confirmed** |
| `main` zero-fills `0x1480..0x157F` and `0xC000..0xCFFF` **after** cinit | `0x3F5B7D..0x3F5B89` | **Confirmed** |

Interpretation:
- Every `.cinit` value in `0xC000..0xCFFF` is wiped immediately. This
  includes the RTS lock hooks `CDBC`/`CDBE`, which become null; that is
  harmless only because `exit()` is unreachable.
- `boot_vars_init_and_mailbox` (`0x3F5ADB`) re-creates the values the
  bootloader actually needs.
- `0x1480..0x157F` is the F2806x CLA↔CPU message RAM; clearing it is
  **Inferred** to be a template leftover.

Overall status: **Confirmed** (behaviour), **Inferred** (intent).

| RAM | Meaning | Status |
|---|---|---|
| `0x0000..0x004F` | Untouched by the bootloader (Boot ROM / M0) | **Inferred** |
| `0x0050..0x0058` | Application → bootloader handoff mailbox (section c) | **Confirmed** |
| `0x0060..` | C stack (`SP = 0x0060`) | **Confirmed** |
| `0x03F8..0x07FF` | XMODEM packet buffer, `0x408` words (1 word per byte) | **Confirmed** |
| `0xA000..0xA00B` | ramfuncs | **Confirmed** |
| `0xC800..0xC809` | CAN counters/bitmaps: `C800` bus-off counter, `C801` FIFO overflow count, `C802` own CAN/Modbus address, `C804`/`C806` ISR counters, `C808` TX bitmap | **Confirmed** |
| `0xC810..0xC81A` | FIFO control: +0 write ptr, +2 read ptr, +4 start, +6 end, +8 count, +9 capacity, +0xA element size | **Confirmed** |
| `0xC840..0xCC47` | FIFO storage, `0x408` words — exactly 129 CAN frames × 8 bytes, i.e. one `STX` packet plus padding | **Confirmed** (size), **Inferred** (sizing intent) |
| `0xCC48` | Mailbox mode (1 = SCI, 2 = CAN) | **Confirmed** |
| `0xCC49` | Application signature valid | **Confirmed** |
| `0xCC4C` | Upgrade transport: 0 = SCI/RS485, 1 = CAN | **Confirmed** |
| `0xCC4D` | Flash API callback counter | **Confirmed** |
| `0xCC4F` | Erase-failed flag | **Confirmed** |
| `0xCC51` | Upgrade requested | **Confirmed** |
| `0xCC54` | Erase-failure timestamp | **Confirmed** |
| `0xCC56` | Boot timestamp for the 5 s autostart | **Confirmed** |
| `0xCC58` | Next Flash write address (32-bit) | **Confirmed** |
| `0xCC5E` | `FLASH_ST` status block | **Confirmed** |
| `0xCC80` | Requested mode (from Modbus or mailbox) | **Confirmed** |
| `0xCC82` | "Start SCI upgrade after the reply is sent" | **Confirmed** |
| `0xCC86` | Requested baud / 100 (32-bit) | **Confirmed** |
| `0xCCC0 + r` | Modbus FC 0x03 register image (r = `0x0A..0x49`) | **Confirmed** |
| `0xCCDA` | Own slave address (register `0x001A`) | **Confirmed** |
| `0xCD40..0xCDB7` | Modbus context (layout in e.3) | **Confirmed** |
| `0xCDC0..0xCDCC` | XMODEM state: `CDC0` block-wrap count, `CDC1` last status, `CDC2` word being programmed, `CDC3` consecutive bad packets, `CDC4` Flash API return, `CDC6` getbyte timestamp, `CDC8` words programmed, `CDCA` buffer pointer (`0x03F8`), `CDCC` program-error count | **Confirmed** |

---

## b. Call trees

### b.1 Cold boot (`codestart`)

All edges are **Confirmed** from `LCR`/`LB` targets.

```
Boot ROM (Boot-to-Flash)
└─ 0x3F7FF6 codestart: LB 0x3F66C3
   └─ 0x3F66C3 wd_disable: SETC INTM; WDCR=0x68; LB 0x3F6592
      └─ 0x3F6592 _c_int00: SP=0x60, OBJMODE, M0M1MAP
         ├─ 0x3F66E7 _system_pre_init → 1
         ├─ .cinit loop (table 0x3F67EA)       binit/pinit = -1 → skipped
         ├─ 0x3F66E9 _system_post_cinit
         ├─ 0x3F66AA _args_main
         │  └─ 0x3F5B7B main
         │     ├─ 0x3F5AA6 board_init
         │     │  ├─ 0x3F60F2 InitSysCtrl
         │     │  │  ├─ 0x3F6116 DisableDog
         │     │  │  ├─ LCR 0x3D7C80 Device_cal (OTP)
         │     │  │  ├─ 0x3F624C XtalOscSel
         │     │  │  ├─ 0x3F611E InitPll(9, 2) [─ 0x3F6116 DisableDog]
         │     │  │  └─ 0x3F61A1 InitPeripheralClocks
         │     │  ├─ GPIO mux / GPIO30-31 CAN / GPIO56-57 I²C
         │     │  ├─ 0x3F5CBA sci_a_init_rs485(9600)
         │     │  └─ 0x3F54B2 can_init → 0x3F52EB ecan_a_init
         │     ├─ 0x3F5A43 memzero(0x1480, 0x100); memzero(0xC000, 0x1000)
         │     ├─ signature check 0x3F3FF8..0x3F3FFD → CC49
         │     └─ 0x3F5BC4 boot_main   (never returns; see b.3)
         └─ 0x3F6619 exit → 0x3F6617 abort → 0x3F6618 SB $   (unreachable)
```

### b.2 Warm entry (`0x3F4000`)

| Observation | Source | Interpretation | Status |
|---|---|---|---|
| `0x3F4000: LB 0x3F5BC4` | dump | The application jumps here to enter the bootloader | **Confirmed** |
| `c_int00`, `InitSysCtrl`, `board_init`, `sci_a_init` and the `main` RAM wipes are all skipped | call tree | The clock, PLL, GPIO mux, SCI and eCAN configuration made by the application stay in effect. `SP`, `INTM` and `0xCCC0..` RAM are inherited as well. | **Confirmed** (skips), **Inferred** (dependency on application state) |
| `boot_main` re-runs `boot_vars_init_and_mailbox` (Modbus context, slave address from EEPROM, mailbox) | `0x3F5BFB` | A valid mailbox moves straight to the upgrade phase | **Confirmed** |
| SCI is reprogrammed only if `CC4C == 0` and `CC86 != 0` | `0x3F5C84..0x3F5C97` | With mailbox baud = 0 the bootloader talks at the application's baud rate, and the GPIO12 DE pin must already be an output | **Confirmed** |

### b.3 `boot_main` (`0x3F5BC4`)

```
boot_main
├─ 0x3F5A30 memcopy_words(0x3F4002..0x3F400D → 0xA000)      ramfuncs
├─ EALLOW: [0x0D04]=0x012000BC, [0x0D02]=0xA000            Flash API vars
├─ Timer0: PRD=0x50775D7F, TPR=0, reload+start
├─ 0x3F6285 fifo_init(0xC810, 0xC840, 0x408, 1)
├─ 0x3F5ADB boot_vars_init_and_mailbox
│  ├─ 0x3F4F2B modbus_ctx_init(0xCD40)
│  ├─ 0x3F641D eeprom_read_reg(0xE200) → 0xCCDA, 0xC802     slave address
│  │  ├─ 0x3F63BD eeprom_reg_to_word_index
│  │  └─ 0x3F5D52/5DAB/5EB7/5D81 i2c_start/write_byte/read_word/stop
│  └─ 0x3F5B69 sum16_not(0x50, 8)                           mailbox check
├─ CC56 = Timer0.TIM
├─ IDLE LOOP while CC51 == 0:
│  ├─ (CC48 == 1 | 2 branch: dead, since CC48 != 0 always implies CC51 = 1)
│  ├─ 0x3F4F7E modbus_poll(0xCD40)
│  │  ├─ 0x3F50D1 modbus_frame_validate → 0x3F4F02 modbus_crc16
│  │  ├─ 0x3F5186 modbus_fc10_upgrade_request → modbus_crc16
│  │  ├─ 0x3F5245 modbus_fc03_read_info_regs → modbus_crc16
│  │  ├─ 0x3F4F2B modbus_ctx_init, 0x3F5CBA sci_a_init_rs485(9600)
│  │  └─ 0x3F65F6 timer0_elapsed_ge_ms
│  ├─ 0x3F5679 can_poll_rx
│  │  └─ 0x3F54DC can_rx_mailbox_handler
│  │     ├─ 0x3F55ED can_make_ext_id, 0x3F5581 can_tx_mailbox  (echo)
│  │     └─ 0x3F62AA fifo_put                                   (during upgrade)
│  ├─ if CC49 == 1 and elapsed(CC56) ≥ 5000 ms → LCR 0x3D9000   APPLICATION
│  └─ GPATOGGLE GPIO26
└─ UPGRADE (CC51 != 0):
   ├─ SETC INTM; 0x3F5A57 csm_unlock_ffff → ESTOP0 if secured
   ├─ LCR 0x3FFEBD Flash_Erase(0x00FE, &0xCC5E)              sectors B..H
   │  └─ fail: CC51=0; sci_a_init_rs485(9600); CC4F=1; xm_putbyte(0x18, 1, CC60, CC61)
   ├─ ok: if CC4C == 0 and CC86 != 0 → sci_a_init_rs485(CC86 × 100)
   │      0x3F5A13 xmodem_session
   │      ├─ 0x3F579C xm_flush_input
   │      ├─ 0x3F57AF xmodem_receive_to_flash
   │      │  ├─ 0x3F56F4 xm_getbyte → 0x3F569B sci_rx_byte | 0x3F56AE can_rx_byte
   │      │  ├─ 0x3F5727 xm_putbyte → 0x3F56BE sci_tx_byte_rs485 | 0x3F56D8 can_tx_status_frame
   │      │  ├─ 0x3F5763 xm_check_block → 0x3F5739 crc16_xmodem
   │      │  ├─ 0x3F579C xm_flush_input, 0x3F65E6 busy_delay
   │      │  └─ LCR 0x3FFEBB Flash_Program(addr, &CDC2, 1, &CC5E)
   │      └─ on rc < 0: xm_putbyte(0x18, rc, CC58, CDC8)
   │      memzero(0x0050, 0x10)                                clears mailbox
   └─ CC51=CC48=CC49=0; EALLOW; WDCR=0x28 (WDT on); SB $  → watchdog reset
```

### b.4 Code that is never reached (**Confirmed** by the callgraph and the absence of PIE/IER writes)

| Category | Functions |
|---|---|
| Dead TI templates | `ServiceDog 0x3F610C`, `InitPll2 0x3F6173`, `CsmUnlock 0x3F61F7`, `IntOsc1Sel 0x3F6228`, `IntOsc2Sel 0x3F6238`, `ExtOscSel 0x3F626F`, `sci_a_set_baud_from_lospcp 0x3F5D25` |
| Dead CAN TX queue | `0x3F5617`, `0x3F5638`, `0x3F5647`, `0x3F5658` (and `0x3F5668`, which only the unused ISR calls) |
| Dead EEPROM bulk API | `eeprom_read_block 0x3F64A4`, `eeprom_write_block 0x3F64B7`. As a consequence, `eeprom_write_reg 0x3F6466` is unreachable too: **the bootloader never writes the EEPROM**. |
| Dead FIFO helper | `fifo_put_n 0x3F6347` |
| Unused ISRs | `ecan1inta_isr 0x3F64D0` and `ecan0inta_isr 0x3F6518` (PIE group 9 ACK). The only PIE-RAM writes are the Flash API variables at `0x0D02`/`0x0D04`. `IER`/`PIEIER` are never written, and `INTM` is set in `board_init`. |
| Unused RTS | 91 `ESTOP0` stubs, `FS$$MPY`, `FS$$TOL`, `exit` |

---

## c. RAM handoff mailbox (`0x0050..0x0058`)

| Observation | Source | Status |
|---|---|---|
| `boot_vars_init_and_mailbox` computes `sum16_not(0x0050, 8)` = `~(w50 + w51 + … + w57) & 0xFFFF` and compares it, zero-extended, with `w58` | `0x3F5AFF..0x3F5B09` | **Confirmed** |
| `w50 == 0xA1A2 && w51 == 0xA3A4` → `CC48 = 1`, `CC51 = 1`, `CC80 = w54`, `CC86 = w55`, `CC49 = 0`, `CC4C = 0` | `0x3F5B0A..0x3F5B2C` | **Confirmed** |
| `w50 == 0xC1C2 && w51 == 0xC3C4` → same, except `CC48 = 2` and `CC4C = 1` | `0x3F5B2D..0x3F5B50` | **Confirmed** |
| Bad checksum or unknown magic → `CC48 = CC51 = 0`, `CC80 = 0`, `CC86 = 0` | `0x3F5B51..0x3F5B67` | **Confirmed** |
| `boot_main` clears `0x0050..0x005F` before the watchdog reset | `0x3F5CA7..0x3F5CAA` | **Confirmed** |
| `SP` starts at `0x0060`, so the mailbox sits just below the stack and is not overwritten by `c_int00` | `0x3F6592` | **Confirmed** |

| Word | Meaning | Status |
|---|---|---|
| `0x0050` | Magic 1: `0xA1A2` (RS485/SCI upgrade) or `0xC1C2` (CAN upgrade) | **Confirmed** |
| `0x0051` | Magic 2: `0xA3A4` (SCI) or `0xC3C4` (CAN) | **Confirmed** |
| `0x0052` | Not read; included in the checksum | **Open** |
| `0x0053` | Not read; included in the checksum | **Open** |
| `0x0054` | Mode copied to `CC80`. Only stored, it does not change behaviour. Same field as Modbus `0x0438` word 0. | **Confirmed** (stored), **Open** (semantics) |
| `0x0055` | Baud / 100 copied to `CC86`. For SCI, nonzero → SCI re-init at `w55 × 100` after erase. Same field as Modbus `0x0438` word 1. | **Confirmed** |
| `0x0056` | Not read; included in the checksum | **Open** |
| `0x0057` | Not read; included in the checksum | **Open** |
| `0x0058` | Checksum = `~(Σ w50..w57) mod 2^16` | **Confirmed** |

Interpretation (**Inferred**):
- The application implements the same Modbus register `0x0438`.
- On a write it fills this mailbox, then jumps to `0x3F4000`.
- With a valid mailbox the bootloader erases and starts XMODEM immediately,
  with no 5 s window. It reuses the application's SCI setup when
  `w55 == 0`.
- Whether the application really does this is **Open**, until the
  application dump is decoded.

Example of a valid SCI mailbox at 38,400 bit/s (arithmetic, **Inferred**):
`A1A2 A3A4 0000 0000 0000 0180 0000 0000` → sum = `0x46C6` (mod 2¹⁶), so `w58 = 0xB939`.

---

## d. External I²C EEPROM and device-information registers

### d.1 Pins and electrical behaviour

| Observation | Source | Interpretation | Status |
|---|---|---|---|
| `board_init` clears `GPBMUX2` (GPIO48–63 = GPIO), sets `GPBDIR_H` bits 8 and 9, clears `GPBPUD_H` bits 8 and 9, writes `GPBCLEAR_H` bits 8 and 9 | `0x3F5AAE..0x3F5ACE` | **SDA = GPIO56**, **SCL = GPIO57**, both outputs initially low, internal pull-ups on | **Confirmed** |
| SDA is released for reads and ACK by clearing `GPBDIR_H` bit 8 and sampled from `GPBDAT_H` bit 8 | `0x3F5DFD`, `0x3F5E0F` | Open-drain emulation by direction switching | **Confirmed** |
| Delays come from RAM `usDelay` with counts `0x22`, `0x34`, `0xD6`, `0x10C`, i.e. 2, 3, 12 and 15 µs at 11.111 ns/cycle | `0x3F5D52..0x3F5EB7` | Bit period about 30 µs, so SCL ≈ 33 kHz (well within 100 kHz) | **Confirmed** (counts), **Inferred** (frequency) |
| `i2c_stop` ends with SCL driven low | `0x3F5D81` | The bus idles with SCL low, which is harmless for a single master | **Confirmed** |
| `INTM` is set; nothing services the watchdog | — | Bit-banging is not disturbed by interrupts | **Confirmed** |

### d.2 Protocol (`eeprom_read_reg`, `0x3F641D`)

The following sequence is **Confirmed** from `0x3F641D..0x3F6465`:

```
idx = eeprom_reg_to_word_index(reg)
if idx is invalid (0xFFFF)  → return 0
repeat up to 20 times:
    START; ack = write(0xA0)                 # device 0x50, A2..A0 = 000, write
    if ack: write(idx >> 7); write((idx << 1) & 0xFE)    # 16-bit byte address = idx*2
            START; write(0xA1); w = read_word(); STOP; return w
    STOP
# fall-through quirk: after 20 NACKs it sends the address bytes and reads
# without START/0xA0 and returns whatever is sampled (usually 0xFFFF)
```

Interpretation:
- Two address bytes and indices up to `0x0FFF` (byte address `0x1FFE`)
  mean a **24C32/24C64-class device** (8 KiB). The exact part is
  **Inferred**.
- Data words are stored big-endian (high byte at the lower EEPROM address).
  **Confirmed**.
- `eeprom_write_reg` (`0x3F6466`) does START, `0xA0`, the two address
  bytes, the two data bytes and STOP, with up to 20 attempts.
  - It does no ACK polling of the write cycle. After repeated failures it
    reads back and compares.
  - It is unreachable from live code.

  **Confirmed**.

### d.3 Register → EEPROM word map (`eeprom_reg_to_word_index`, `0x3F63BD`)

| Modbus register range | EEPROM word index | Byte address | Status |
|---|---|---|---|
| `0x000A` | `0x0018` | `0x0030` | **Confirmed** |
| `0x001E..0x001F` | `reg − 0x08` → `0x0016..0x0017` | `0x002C..0x002F` | **Confirmed** |
| `0x0035..0x0048` | `reg − 0x33` → `0x0002..0x0015` | `0x0004..0x002B` | **Confirmed** |
| `0xDF02` | `0x0000` | `0x0000` | **Confirmed** |
| `0x0100..0x010F` | `reg − 0xE0` → `0x0020..0x002F` | `0x0040..0x005F` | **Confirmed** |
| `0x0200..0x0225` | `reg − 0x180` → `0x0080..0x00A5` | `0x0100..0x014B` | **Confirmed** |
| `0xDF20..0xE213` | `reg + 0x22E0` (mod 2¹⁶) → `0x0200..0x04F3` | `0x0400..0x09E7` | **Confirmed** |
| `0xF000..0xF04D` | `reg + 0x1800` → `0x0800..0x084D` | `0x1000..0x109B` | **Confirmed** |
| `0xF800..0xFA01` | `reg + 0x1200` → `0x0A00..0x0C01` | `0x1400..0x1803` | **Confirmed** |
| `0xFFFE..0xFFFF` | `reg + 0x1000` → `0x0FFE..0x0FFF` | `0x1FFC..0x1FFF` | **Confirmed** |
| anything else | `0xFFFF` (invalid) | — | **Confirmed** |

- **`0xE200` → word `0x04E0` → byte address `0x09C0`.** This is the only
  live lookup. It returns the **Modbus/CAN slave address**, stored in
  `0xCCDA` (register `0x001A`) and `0xC802`. **Confirmed**.
- The ranges coincide with the public SRNE Modbus map:
  - `0x000A..0x0048`: product info and serial number.
  - `0x0100`/`0x0200`: live data.
  - `0xDF00`: commands.
  - `0xE000..0xE2xx`: settings, where `0xE200` is the RS485 address and
    `0xE204` is the output priority.
  - `0xF000`/`0xF800`: history and statistics.

  So the bootloader embeds the application's EEPROM layout, and the
  inverter persists settings and counters in this EEPROM. **Inferred**.

### d.4 What FC 0x03 actually returns in the bootloader

| Observation | Source | Status |
|---|---|---|
| FC 0x03 reads `word[0xCCC0 + reg]` for `reg ∈ [0x000A, 0x0049]`, with no EEPROM access | `0x3F5245`, `0x3F5298` | **Confirmed** |
| The only write into `0xCCCA..0xCD09` is `0xCCDA` (slave address) | full listing | **Confirmed** |
| On a cold boot, `0xC000..0xCFFF` is zero-filled by `main` | `0x3F5B84` | **Confirmed** |

Interpretation:
- **On a cold boot every register reads `0x0000`, except `0x001A`, which
  returns the slave address** read from EEPROM `0xE200`. **Confirmed**.
- On a warm entry the registers contain whatever the application left at
  `0xCCC0 + reg`. Whether the application uses the same RAM image for its
  product-info block is **Open**.
- Practical use: `01 03 00 1A 00 01 A5 CD` is a safe "is the bootloader
  alive and which address does it use?" probe.
  - Any reply within 5 s of power-up that has register `0x000A` = `0` comes
    from the bootloader. **Inferred**: the application would return the
    rated-voltage field there.

---

## e. RS485 / SCI-A Modbus RTU upgrade trigger

### e.1 Physical layer

| Observation | Source | Status |
|---|---|---|
| GPIO28 = `SCIRXDA`, GPIO29 = `SCITXDA` (GPAMUX2 = 1), pull-ups on | `0x3F5CCE..0x3F5CDB` | **Confirmed** |
| **GPIO12 = RS485 DE/RE**, push-pull output, high = transmit; driven low in `modbus_ctx_init`, `sci_rx_byte` and after each TX | `0x3F5CC4..0x3F5CCA`, `0x3F4F7A`, `0x3F569F`, `0x3F5061`, `0x3F56C2`, `0x3F56D4` | **Confirmed** |
| `SCIBRR = ((22,500,000 / baud) >> 3) − 1`, 8N1, FIFO enabled | `0x3F5CDD..0x3F5CEA` | **Confirmed** |
| Default 9600 bit/s (`0x2580`); the SCI re-inits at 9600 on `PE`/`FE`/`BRKDT` | `0x3F5AD2`, `0x3F4F7E` | **Confirmed** |

Baud error table (arithmetic, **Inferred**):

| Requested | `CC86` | BRR | Actual | Error |
|---:|---:|---:|---:|---:|
| 9,600 | 96 | 291 | 9,631.8 | +0.33 % |
| 19,200 | 192 | 145 | 19,263.7 | +0.33 % |
| 38,400 | 384 | 72 | 38,527.4 | +0.33 % |
| 57,600 | 576 | 47 | 58,593.8 | +1.73 % |
| 115,200 | 1152 | 23 | 117,187.5 | +1.73 % |
| 128,000 | 1280 (`0x500`, max) | 20 | 133,928.6 | **+4.63 %** (beyond typical UART tolerance) |

### e.2 Framing and validation (`modbus_poll`, `modbus_frame_validate`)

| Rule | Source | Status |
|---|---|---|
| A frame ends after **20 ms** of RX silence, and only once more than 7 bytes have been received | `0x3F4F7E` | **Confirmed** |
| RX buffer is 20 bytes; excess bytes keep overwriting the last slot | `0x3F4F7E` | **Confirmed** |
| The validator slides over the buffer (offsets `0..count−4`) looking for a frame start | `0x3F50D1` | **Confirmed** |
| Address byte must equal the full word `0xCCDA` exactly; broadcast address 0 is **not** accepted | `0x3F50E3` | **Confirmed** |
| FC 0x03 frame length is 8 bytes; FC 0x10 length is `qty_lo × 2 + 9` (the byte-count field is not used for framing) | `0x3F50D1` | **Confirmed** |
| CRC is Modbus CRC-16, transmitted low byte first | `0x3F4F02` | **Confirmed** |
| Any other function code → exception **1** | `0x3F50D1` | **Confirmed** |
| Exception reply: `[addr, FC | 0x80, code, CRClo, CRChi]` | `0x3F4F7E` | **Confirmed** |

### e.3 Modbus context (`0xCD40`)

The layout below is **Confirmed** from `0x3F4F2B`:

| Offset | Meaning |
|---|---|
| +0x00 (32-bit) | SCI base (`0x7050`) |
| +0x02 (32-bit) | Baud (9600) |
| +0x04..+0x17 | RX bytes (20) |
| +0x18..+0x67 | TX bytes (80) |
| +0x68 | RX count |
| +0x69 | TX index |
| +0x6A | TX length |
| +0x6B | State (0 = RX, 1 = TX, 2 = wait for TXEMPTY) |
| +0x6C | Frame valid |
| +0x6D | Exception code |
| +0x6E (32-bit) | Timestamp |
| +0x70 | Idle counter |
| +0x72 | Not identified |
| +0x73 | Frame done |
| +0x74 | Start register |
| +0x75 | Quantity |
| +0x76 | Byte count |
| +0x77 | End register |

### e.4 FC 0x10 handler — the upgrade trigger (`0x3F5186`)

| Check (in order) | Result | Status |
|---|---|---|
| `start != 0x0438` | exception **2** | **Confirmed** |
| `qty != 2` or `byte_count != 4` | exception **3** | **Confirmed** |
| `CC80 = word0` (mode), `CC86 = word1` (baud / 100), **stored even if later rejected** | — | **Confirmed** |
| `mode ∉ {0, 2}` | exception **7** | **Confirmed** |
| `CC86 > 0x0500` | exception **8** (overrides 7) | **Confirmed** |
| Otherwise | Reply is the first 6 request bytes + CRC (8 bytes); `CC82 = 1` | **Confirmed** |
| After the reply has fully left the shift register (`TXEMPTY`), `modbus_poll` sets `CC51 = 1`, `CC4C = 0` | SCI upgrade starts | **Confirmed** |

- Mode `0` and mode `2` behave identically: the transport is always
  SCI/RS485. The meaning of mode is **Open**.
- Exceptions 7 and 8 are non-standard uses of the Modbus codes.
  **Confirmed**.

Trigger frames for slave 1. The CRCs were computed (**Inferred**), and the
layout is **Confirmed**:

```
01 10 04 38 00 02 04 00 00 01 80 C3 ED   # switch to 38,400 after erase
01 10 04 38 00 02 04 00 00 00 C0 C3 8D   # switch to 19,200 after erase
01 10 04 38 00 02 04 00 00 00 00 C3 DD   # stay at 9,600
reply: 01 10 04 38 00 02 C1 35
```

### e.5 FC 0x03 handler (`0x3F5245`)

| Rule | Status |
|---|---|
| `start < 0x000A` or `start + qty − 1 > 0x0049` → exception 2 | **Confirmed** |
| Reply: `[addr, 03, 2·qty, data BE …, CRC]` taken from `0xCCC0 + reg` | **Confirmed** |
| **Bug:** the TX buffer holds 80 bytes, but `qty` may be up to 64 (133-byte reply). For `qty ≥ 38` the reply overruns the context (`+0x68..`) and RAM up to `0xCDDC`, including the XMODEM state `0xCDC0..0xCDCC` and the buffer pointer `0xCDCA`. | **Confirmed** (bounds), **Inferred** (exact symptom) |

Keep `qty ≤ 37`.

---

## f. eCAN-A upgrade trigger and CAN-to-XMODEM framing

### f.1 Controller setup (`ecan_a_init`, `0x3F52EB`)

| Observation | Status |
|---|---|
| GPIO30 = `CANRXA`, GPIO31 = `CANTXA`, pull-ups on (`board_init`) | **Confirmed** |
| `CANBTC`: `BRPREG = 4`, `TSEG2REG = 2`, `TSEG1REG = 13`, `SJW = 0`, `SAM = 0` → 45 MHz / 5 / 18 TQ = **500 kbit/s**, sample point 83.3 % | **Confirmed** (fields), **Inferred** (45 MHz CAN clock = SYSCLK/2) |
| `SCB = 1` (eCAN mode), `ABO = 1` (auto bus-on), `DBO = 0` (data byte order MSB first) | **Confirmed** |
| `CANMD = 0x7FFF0000` (mailboxes 16..30 receive), `CANME = 0xFFFF0001` (mailbox 0 and 16..31 enabled) | **Confirmed** |
| `MSGID`: MBOX0..15 = `0xD1000000 | addr << 4`; MBOX16..28 and 31 = `0x51000000`; MBOX29 = `0xD1000020`; MBOX30 = `0xD1000000 | addr << 10` | **Confirmed** |
| Local acceptance masks (`LAM`) are never written, so acceptance filtering depends on the reset state; filtering is done in software | **Confirmed** (no writes), **Open** (effective hardware filter) |
| Polling only; no CAN interrupt is enabled | **Confirmed** |

### f.2 29-bit identifier format

| Bits | Field | Status |
|---|---|---|
| 28 | Always 1 in the bootloader's IDs; not checked on RX | **Confirmed** |
| 27..24 | Frame type, must be `1` | **Confirmed** |
| 23..16 | 0 | **Confirmed** |
| 15..10 | Destination address (6 bits) | **Confirmed** |
| 9..4 | Source address (6 bits) | **Confirmed** |
| 3..0 | 0 | **Confirmed** |

- **RX filter** (`can_rx_mailbox_handler`, `0x3F54DC`): type == 1,
  source == 0 (host), destination == own address (or 0 for ping). DLC is
  not checked. **Confirmed**.
- **TX ID**: `0x11000000 | (addr << 4)`, i.e. destination 0 = host,
  source = own address, sent from MBOX0 with DLC = 8. **Confirmed**.
- The address field is only 6 bits, so slave addresses above 63 alias.
  **Inferred**.
- Data byte order: `b0 = MDL[31:24] … b3 = MDL[7:0]`,
  `b4 = MDH[31:24] … b7 = MDH[7:0]`. **Confirmed**.

### f.3 Frames

| Direction | ID | Data | Condition / effect | Status |
|---|---|---|---|---|
| Host → node | `0x11000000 | addr << 10` | `38 C4 00 C5 47 C1 58 C2` | Only when not upgrading: `CC51 = 1`, `CC4C = 1`; echoed unchanged | **Confirmed** |
| Host → all | `0x11000000` (destination 0) | `2C A0 2C A1 2C A2 2C A3` | Ping/discovery, only while idle; echoed with source = own address | **Confirmed** |
| Host → node during upgrade | `0x11000000 | addr << 10` | 8 bytes of the XMODEM stream | All 8 bytes are pushed to FIFO `0xC810`; overflow increments `C801` | **Confirmed** |
| Node → host | `0x11000000 | addr << 4` | `00 c a_hi a_lo b_hi b_lo d_hi d_lo` | Every XMODEM reply byte `c` (`'C'`, ACK, NAK, CAN), with diagnostic words `a`, `b`, `d` (e.g. error code, flash address, words programmed) | **Confirmed** |

Interpretation (**Inferred**): a host streams XMODEM bytes 8 per frame.
- Trailing padding in the last frame of a packet is harmless, because the
  receiver flushes the FIFO before each ACK/NAK.
- The FIFO (`0x408` words) holds exactly one 1029-byte `STX` packet padded
  to 129 frames.

Robustness notes (all **Confirmed**):
- `can_tx_mailbox` busy-waits on `CANTA` **without a timeout**. With no
  other node to acknowledge, the bootloader hangs, and the watchdog is
  off.
- `can_poll_rx` acknowledges `CANRMP` before copying the mailbox data, so a
  back-to-back overwrite could be read torn.

---

## g. XMODEM / XMODEM-1K receiver (`xmodem_receive_to_flash`, `0x3F57AF`)

### g.1 Byte I/O

| Observation | Source | Status |
|---|---|---|
| `xm_getbyte` ignores its timeout argument and always waits **5,000 ms** (`0x1388`) using Timer0 | `0x3F56F4` | **Confirmed** |
| SCI RX turns DE off on every poll; SCI TX does DE high → short delay → byte → wait `TXEMPTY` → delay → DE low | `0x3F569B`, `0x3F56BE` | **Confirmed** |
| `xm_flush_input`: SCI drains the RX FIFO; CAN resets the ring buffer | `0x3F579C` | **Confirmed** |

### g.2 State machine

Source: `0x3F57AF..0x3F5A12`. Constants: `SOH = 0x01`, `STX = 0x02`,
`EOT = 0x04`, `ACK = 0x06`, `NAK = 0x15`, `CAN = 0x18`, `'C' = 0x43`,
plus a custom abort byte `0x03`. All transitions below are **Confirmed**.

```
trychar = 'C'; packetno = 1; CDC0 = 0
SYNC:
  for pass in ('C', NAK):                  # 50 tries each = 2 × 50 × 5 s ≈ 500 s
      for retry in 0..49:
          if trychar: putbyte(trychar)
          c = getbyte(5 s)
          SOH → bufsz = 128,  goto PACKET
          STX → bufsz = 1024, goto PACKET
          EOT → flush; delay; putbyte(ACK); delay; return 0        # success
          0x03 → putbyte(ACK); return -4                           # host abort
          CAN → if getbyte(5 s) == CAN: putbyte(ACK); return -1    # remote cancel
          other/timeout → continue
      trychar = NAK
  flush; putbyte(CAN, status 3); return -2                          # no sync
PACKET:
  crc_mode = (trychar == 'C')
  read bufsz + 3 + crc_mode bytes (each 5 s)   # blk, ~blk, data, crc/cksum
  ok = (blk + ~blk == 0xFF) and xm_check_block(crc_mode) and blk ∈ {packetno, packetno-1}
  if ok and blk == packetno:
      program bufsz/2 words (see g.3); on API error → flush; putbyte(CAN, 0x400|err); return -3
      packetno = (packetno + 1); if packetno wraps 0xFF→… then packetno = 1 and CDC0++
  if ok: clear buffer; putbyte(ACK); CDC3 = 0; trychar = 0; goto SYNC(retry = 0)
  else:
      CDC3++; if CDC3 ≥ 50 → flush; putbyte(CAN, status 5); return -5
      drain until 5 s of silence; putbyte(NAK, status 6); goto SYNC
```

`xmodem_session` (`0x3F5A13`) does the following (**Confirmed**):
1. Flushes input.
2. Runs the receiver with buffer `0x03F8`.
3. On a negative return, sends one more status byte `0x18`; on CAN it also
   carries `rc`, `CC58` (next address) and `CDC8` (words written).
4. Returns `rc`, or 1 for success.

| Return code | Meaning | Status |
|---|---|---|
| `0` (→ 1) | EOT received; transfer complete | **Confirmed** |
| `−1` | Host sent `CAN CAN` | **Confirmed** |
| `−2` | No sync after 100 tries (about 500 s) | **Confirmed** |
| `−3` | `Flash_Program` returned an error (count in `CDCC`) | **Confirmed** |
| `−4` | Host sent `0x03` (custom abort) | **Confirmed** |
| `−5` | 50 consecutive bad packets | **Confirmed** |

### g.3 Integrity checks and Flash programming

| Observation | Source | Status |
|---|---|---|
| CRC mode uses CRC-16/XMODEM (poly `0x1021`, init 0, no reflection), trailer big-endian | `0x3F5739`, `0x3F5763` | **Confirmed** |
| **Checksum mode is broken:** the 8-bit checksum is summed in a 16-bit `char` and compared without `& 0xFF`, so every block whose byte sum is ≥ 256 is rejected | `0x3F5763` | **Confirmed** |
| Words are assembled big-endian: `w = data[2i] << 8 | data[2i+1]` | `0x3F5940..0x3F5955` | **Confirmed** |
| At address `0x3D8000`, if `w == 0x3412` a swap flag is set and the remaining words of the session are assembled little-endian (that first word becomes `0x1234`) | `0x3F595C..0x3F5963` | **Confirmed** |
| Target address = `0x3D8000 + (packetno − 1) · bufsz/2 + (CDC0 · 255 · bufsz/2 mod 2¹⁶)`; `CC58` tracks it | `0x3F5905..0x3F5932` | **Confirmed** |
| Every word must lie in `0x3D8000..0x3F3FFF`, otherwise the session ends with an error. **Sector A (`0x3F4000+`) can never be programmed.** | `0x3F5932..0x3F5939` | **Confirmed** |
| One `LCR 0x3FFEBB` per word with `Length = 1`; the status code is stored in `CDC4`; success increments `CDC8` and `CC58` | `0x3F598F` (`LCR 0x3FFEBB`), `0x3F5993..0x3F599B` | **Confirmed** |
| There is no separate verify pass and no skipping of `0xFFFF` words | `0x3F57AF` | **Confirmed** |

Pitfalls (**Confirmed** from the arithmetic in code):
- **Block-number wrap goes 255 → 1, not 0.** A standard sender's block 0
  after the wrap would be seen as a duplicate and dropped, shifting the
  image. This only matters beyond 255 blocks.
- **128-byte and 1 KiB blocks must not be mixed.** The address is computed
  from the current block size.
- A full application (`0x3D8000..0x3F3FFF` = `0x1C000` words = 229,376
  bytes) is exactly **224 STX blocks**, so with XMODEM-1K the wrap never
  happens.

### g.4 Erase and reset

| Observation | Source | Status |
|---|---|---|
| `Flash_Erase(0x00FE)` runs **before any XMODEM data is received** (immediately after the trigger) | `0x3F5C64..0x3F5C6C` | **Confirmed** |
| Mask `0xFE` = sectors B..H (`0x3D8000..0x3F3FFF`); bit 0 = Sector A is never set | `0x3F5C64` | **Confirmed** (mask), **Inferred** (TI sector-bit mapping) |
| Erase failure → SCI back to 9600, a single `0x18` (CAN) sent, then the watchdog reset | `0x3F5C6D..0x3F5C83` | **Confirmed** |
| Every outcome (success, error, abort) ends in `memzero(0x50, 0x10)`, `WDCR = 0x28`, `SB $`, i.e. a **watchdog reset** | `0x3F5CA7..0x3F5CB9` | **Confirmed** |
| On the next cold boot the new image starts only if the signature `0x3F3FF8..0x3F3FFD = 1234 5678 9ABC DEF0 FEDC BA98` is present, after a **5 s** listen window, via `LCR 0x3D9000` | `0x3F5B8B..0x3F5BB9`, `0x3F5C45..0x3F5C56` | **Confirmed** |

---

## h. Recovery / flashing specification for an RS485 host (e.g. EW11A)

> Safety: this section documents the bootloader so that the protocol is
> understood and recovery is possible. The EW11 firmware must not implement
> or trigger it without an explicit, separate decision. Repository guardrail
> 1 (Modbus write whitelist `0xE204` only) still applies to production
> firmware. Triggering it erases the inverter application.

### h.1 Preconditions

1. Have a known-good application image for `0x3D8000..0x3F3FFF`. It must be
   224 KiB of 16-bit words and contain the `0x3F3FF8` signature and the
   entry point at `0x3D9000`. **Confirmed** requirement.
2. Know the slave address. It is the EEPROM `0xE200` value; it is 1 on this
   installation, matching the application Modbus ID. **Inferred**.
   - If unknown, probe with `addr 03 00 1A 00 01 CRC` within 5 s after
     power-up.
3. Use RS485 half-duplex, 8N1. The host must turn its bus around within the
   20 ms inter-frame gap.

### h.2 Entry

- **Path A — cold-boot window.** **Confirmed**.
  1. Power-cycle the inverter's control board.
  2. Within **5 s**, at **9600 bit/s**, send:

     ```
     <addr> 10 04 38 00 02 04 00 00 <baud/100 hi> <baud/100 lo> <CRC lo> <CRC hi>
     ```

  3. Expect the 8-byte echo `<addr> 10 04 38 00 02 <CRC>`.
  - Without a valid application, the window is unlimited.
- **Path B — from the running application.** **Open**.
  - The application presumably accepts the same `0x0438` write, builds the
    `0x0050` mailbox and jumps to `0x3F4000`.
  - Not verified until the application is decoded.

### h.3 Transfer

1. After the echo the device erases sectors B..H (duration **Open**,
   typically seconds).
2. It then re-inits SCI at `baud/100 × 100` (if nonzero) and starts
   sending `'C'` every 5 s.
   - The host should switch baud right after the echo.
   - It should wait up to about 60 s for the first `'C'` (the erase plus
     the first 5 s poll).
3. Recommended baud: **9,600** (`0x0000`, +0.33 %) on live hardware — although **38,400** (`0x0180`, +0.33 %) has low DSP clock error, live testing showed the inverter comms-board optocouplers smear bits at 38,400 bps (see [`hardware-quirks-and-transcripts.md`](./hardware-quirks-and-transcripts.md) §1). Do **not** use
   128,000 (+4.6 %); 115,200 (+1.7 %) is marginal on RS485 transceivers.
4. Use **XMODEM-1K with CRC-16** only:
   - `STX`, block numbers `0x01..0xE0` (224 blocks), 1024 data bytes,
     CRC-16/XMODEM big-endian.
   - Never fall back to 128-byte blocks or to checksum mode.
5. Payload byte order: each Flash word is sent **big-endian** (high byte
   first), starting at `0x3D8000`.
   - If the first word arrives as `34 12` the device switches the whole
     session to little-endian. So an image whose first word is `0x1234`
     can be sent in either order, but consistently.
6. Wait for ACK (`0x06`) after each block.
   - Per-word `Flash_Program` makes each block take tens of ms (**Inferred**).
   - Use a host timeout of at least 5 s.
   - On NAK (`0x15`), resend the same block. 50 consecutive bad blocks abort.
7. Finish with `EOT` (`0x04`) and expect ACK. The device then resets
   through the watchdog (about 13 ms), boots, listens for 5 s and starts
   the new application.
8. To abort cleanly, send `0x03` or `CAN CAN`; the device ACKs. After the
   watchdog reset it stays in the bootloader because the application is
   erased.

### h.4 Failure modes and anti-brick properties

| Failure | Device behaviour | Recovery | Status |
|---|---|---|---|
| Power loss or reset during erase or transfer | Application region is partly or fully blank; no signature | Bootloader runs forever in the idle loop; repeat h.2 Path A (no time limit) | **Confirmed** |
| Host disappears mid-transfer | 50 × 5 s retries per stage, then −2/−5, then watchdog reset | Same as above | **Confirmed** |
| Flash program error | CAN byte `0x18`, −3, reset | Retry; persistent errors indicate failing Flash | **Confirmed** |
| Erase failure | `0x18` at 9600, reset | Retry | **Confirmed** |
| Image without signature | Never auto-starts | Re-flash correct image | **Confirmed** |
| Image with signature but faulty code | Starts after 5 s | Path A still works, because the bootloader always runs first and listens for 5 s before the application | **Confirmed** |
| Wrong slave address | No reply | Address = EEPROM `0xE200`. If the EEPROM is unreadable the fallback may yield an unusable address (Modbus path dead; CAN path uses the low 6 bits). | **Confirmed** (code), **Inferred** (outcome) |
| Read of more than 37 registers | RAM corruption in the bootloader | Power-cycle | **Inferred** |
| CAN upgrade with no CAN peer acknowledging | Hang in `can_tx_mailbox`, watchdog off | Power-cycle | **Confirmed** |

Guarantees (**Confirmed**):
- Sector A (bootloader, `codestart`, CSM area) is never erased (`0xFE`
  mask) and never programmed (range check stops at `0x3F3FFF`).
- The bootloader does not write the EEPROM, OTP or CSM passwords.
- Every session ends in a deterministic watchdog reset.

Residual risks (**Inferred**):
- A corrupted Sector A, or hardware damage, can only be recovered over
  JTAG. That is possible because the CSM is unsecured.
- Erase-before-receive means that any failed session leaves the inverter
  without firmware until a successful re-flash.

---

## i. Notable findings and surprises

| # | Finding | Status |
|---|---|---|
| 1 | The CSM is unsecured: the password is all `0xFFFF` and the key table is `0xFFFF` | **Confirmed** |
| 2 | `main` wipes `0xC000..0xCFFF` right after `.cinit`, which nulls the RTS lock hooks and makes most cinit data dead | **Confirmed** |
| 3 | Flash is erased **before** the first XMODEM byte arrives | **Confirmed** |
| 4 | Every session exits through a deliberate watchdog reset (`WDCR = 0x28`; `SB $`) | **Confirmed** |
| 5 | `xm_getbyte` ignores its timeout parameter (always 5 s) | **Confirmed** |
| 6 | XMODEM checksum mode can never pass for normal data (no `& 0xFF`) | **Confirmed** |
| 7 | The block counter wraps 255 → 1 (`CDC0` offset formula) | **Confirmed** |
| 8 | FC 0x03 allows 64 registers but has an 80-byte TX buffer, so RAM overflows from `qty ≥ 38` | **Confirmed** |
| 9 | The maximum accepted baud of 128,000 has a 4.6 % divisor error | **Confirmed** |
| 10 | CAN transmit waits for `CANTA` with no timeout | **Confirmed** |
| 11 | `InitPll` latent path calls `usDelay` in RAM before it is copied | **Confirmed** |
| 12 | GPIO26 is toggled every idle-loop pass and by the Flash callback, but the bootloader never sets GPIO26 as an output. It only becomes visible if the application configured it before a warm entry (external watchdog or LED). | **Confirmed** (no `GPADIR` bit 26 write), **Inferred** (purpose) |
| 13 | The I²C EEPROM is on GPIO56/57, and the bootloader carries the application's full register → EEPROM map; it only uses it for `0xE200` | **Confirmed** |
| 14 | Bootloader FC 0x03 returns zeros except register `0x001A` (address) on a cold boot | **Confirmed** |
| 15 | EEPROM read falls back to reading without START/`0xA0` after 20 NACKs | **Confirmed** |
| 16 | `0x3F4F00 = 0x00C9` is an unreferenced constant | **Open** |
| 17 | Flash wait states are never configured | **Confirmed** |

## j. Open items

- Meaning of mailbox words `0x0052`, `0x0053`, `0x0056` and `0x0057`, and of
  the Modbus `0x0438` mode values 0 and 2.
- Whether the application implements `0x0438` and the `0x0050` mailbox
  (needs decoding of `0x3D8000..0x3F3FFF`).
- Exact EEPROM part number and the `0xE200` content on this unit.
- Effective eCAN acceptance masks (LAM reset state) and whether any SRNE
  service tool uses the CAN path.
- Measured erase duration and per-block programming time.
- Purpose of GPIO26 (external watchdog or LED) on the control board.
