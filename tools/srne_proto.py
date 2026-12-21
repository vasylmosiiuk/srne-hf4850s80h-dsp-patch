#!/usr/bin/env python3
"""Pure-Python wire protocol helpers for SRNE HF4850S80-H DSP over RS485/USB-serial.

Implements:
  - Modbus RTU CRC-16 and FC 0x03 read holding registers
  - Scoped DF20/DF21 read-only diagnostic Flash dumper (TMS320C28x Flash
    0x3D8000..0x3F7FFF strictly enforced)
  - Sector A bootloader 0x0438 FC 0x10 handoff, structural 224 KiB image
    validator, big-endian XMODEM-1K packet framing (CRC-16/XMODEM), and
    zero-load/charge safety interlock.

No external dependencies; safe to import in CI and offline unit tests.
"""

from __future__ import annotations

import struct

# TMS320F28069 Flash word-address bounds (16-bit words)
FLASH_START = 0x3D8000
APP_END = 0x3F4000
BOOT_START = 0x3F4000
FLASH_END = 0x3F8000

REG_FW_VERSION = 0x0014
REG_CHARGE_POWER = 0x010E
REG_LOAD_POWER = 0x021B
REG_ENTER_BOOT = 0x0438
REG_DF20_CTRL = 0xDF20
REG_DF21_RESULT = 0xDF21

DF20_BLOCK_WORDS = 8
DF20_TX_LEN = 19
DF20_ACK_RX_LEN = 8
DF20_MODE_RX_LEN = 11
DF21_RESULT_RX_LEN = 5 + 2 * DF20_BLOCK_WORDS  # 21 bytes

DSP_IMAGE_BYTES = 229376  # 224 KiB = 114,688 words
DSP_XMODEM_DATA = 1024
DSP_XMODEM_BLOCKS = DSP_IMAGE_BYTES // DSP_XMODEM_DATA  # 224
DSP_XMODEM_PKT = 3 + DSP_XMODEM_DATA + 2  # 1029 bytes

XMODEM_STX = 0x02
XMODEM_EOT = 0x04
XMODEM_ACK = 0x06
XMODEM_NAK = 0x15
XMODEM_CAN = 0x18
XMODEM_CRC_C = ord("C")
XMODEM_ABORT = ord("a")

DSP_HEADER_WORDS = (0x1234, 0x5678)
DSP_FOOTER_WORDS = (0x1234, 0x5678, 0x9ABC, 0xDEF0, 0xFEDC, 0xBA98, 0x7654, 0x3210)

BAUD_CODES = {
    9600: 0x0000,   # stay at 9600 bps (+0.33% DSP error)
    19200: 0x00C0,  # 192 * 100 bps (+0.33% DSP error)
    38400: 0x0180,  # 384 * 100 bps (+0.33% DSP error)
}

REGIONS = {
    "app": (FLASH_START, APP_END),
    "boot": (BOOT_START, FLASH_END),
    "full": (FLASH_START, FLASH_END),
}


def crc16_modbus(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            if crc & 1:
                crc = (crc >> 1) ^ 0xA001
            else:
                crc >>= 1
    return crc & 0xFFFF


def check_modbus_crc(frame: bytes) -> bool:
    if len(frame) < 4:
        return False
    got = frame[-2] | (frame[-1] << 8)
    return got == crc16_modbus(frame[:-2])


def build_fc03(slave: int, reg_addr: int, qty: int) -> bytes:
    if not (1 <= slave <= 247) or not (1 <= qty <= 125):
        raise ValueError("Invalid Modbus slave or register quantity")
    body = struct.pack(">BBHH", slave, 0x03, reg_addr & 0xFFFF, qty)
    crc = crc16_modbus(body)
    return body + struct.pack("<H", crc)


def validate_fc03_rx(rx: bytes, slave: int, qty: int) -> list[int]:
    if len(rx) < 5:
        raise ValueError(f"Short FC03 response ({len(rx)} B)")
    if rx[0] != slave:
        raise ValueError(f"Unexpected slave 0x{rx[0]:02X} (expected 0x{slave:02X})")
    if rx[1] == 0x83:
        if not check_modbus_crc(rx[:5]):
            raise ValueError("Bad CRC on FC03 exception")
        raise ValueError(f"Modbus exception 0x{rx[2]:02X}")
    expected_len = 5 + 2 * qty
    if len(rx) < expected_len:
        raise ValueError(f"Truncated FC03 response ({len(rx)} < {expected_len} B)")
    frame = rx[:expected_len]
    if frame[1] != 0x03 or frame[2] != 2 * qty:
        raise ValueError(f"Bad FC03 header: fc=0x{frame[1]:02X} bc={frame[2]}")
    if not check_modbus_crc(frame):
        raise ValueError("Bad CRC on FC03 response")
    return list(struct.unpack(f">{qty}H", frame[3 : 3 + 2 * qty]))


# ---------------------------------------------------------------------------
# Scoped DF20/DF21 Flash-only diagnostic reader (0x3D8000..0x3F7FFF)
# ---------------------------------------------------------------------------

def flash_range_allowed(start_word: int, word_count: int) -> bool:
    if word_count <= 0:
        return False
    if start_word < FLASH_START or start_word >= FLASH_END:
        return False
    return word_count <= (FLASH_END - start_word)


def _build_df20_frame(slave: int, payload: bytes) -> bytes:
    if len(payload) != 10:
        raise ValueError("DF20 payload must be 10 bytes")
    hdr = struct.pack(">BBHHB", slave, 0x10, REG_DF20_CTRL, 5, 10)
    body = hdr + payload
    return body + struct.pack("<H", crc16_modbus(body))


def build_df20_mode_select(slave: int) -> bytes:
    """Subcommand 0x00, mode 0x00 (physical C28x word address mode)."""
    return _build_df20_frame(slave, bytes(10))


def build_df20_enable(slave: int, on: bool) -> bytes:
    """Subcommand 0x02: enable (1) or disable (0) debug sampler."""
    payload = bytes([0x02, 0x01 if on else 0x00, 0x00]) + bytes(7)
    return _build_df20_frame(slave, payload)


def build_df20_set_slot(slave: int, slot: int, word_addr: int) -> bytes:
    """Subcommand 0x03: bind slot 0..7 to a strictly whitelisted Flash word address."""
    if not (0 <= slot < DF20_BLOCK_WORDS):
        raise ValueError(f"Invalid DF20 slot {slot}")
    if not flash_range_allowed(word_addr, 1):
        raise ValueError(
            f"Address 0x{word_addr:06X} outside allowed Flash range 0x{FLASH_START:06X}..0x{FLASH_END - 1:06X}"
        )
    payload = struct.pack(">BBI", 0x03, slot, word_addr) + bytes(4)
    return _build_df20_frame(slave, payload)


def build_df21_read(slave: int) -> bytes:
    return build_fc03(slave, REG_DF21_RESULT, DF20_BLOCK_WORDS)


def _check_df20_exception(rx: bytes) -> None:
    # SRNE DF20 custom 8-byte error frame: <slave> 0x90 0xDF 0x20 0x00 0x05 <CRC>
    if len(rx) >= 8 and rx[2] == (REG_DF20_CTRL >> 8):
        if not check_modbus_crc(rx[:8]):
            raise ValueError("Bad CRC on DF20 custom exception")
        raise ValueError("DSP rejected DF20 command (0x90 DF20)")
    if len(rx) >= 5 and check_modbus_crc(rx[:5]):
        raise ValueError(f"Modbus exception 0x{rx[2]:02X}")
    raise ValueError(f"Malformed DF20 exception frame: {rx.hex()}")


def validate_df20_mode_rx(rx: bytes, slave: int) -> None:
    """Validate DSP response to DF20 cmd 0x00 (11-byte quirk verified in V6.17..V6.66)."""
    if len(rx) < 5:
        raise ValueError(f"Short DF20 mode response ({len(rx)} B)")
    if rx[0] == slave and rx[1] in (0x90, 0x83):
        _check_df20_exception(rx)
    if len(rx) < DF20_MODE_RX_LEN:
        raise ValueError(f"Truncated DF20 mode response ({len(rx)} < {DF20_MODE_RX_LEN} B)")
    frame = rx[:DF20_MODE_RX_LEN]
    if frame[0] != slave or frame[1] != 0x03 or frame[2] != 0x04:
        raise ValueError(f"Unexpected DF20 mode header: {frame[:3].hex()}")
    if not check_modbus_crc(frame):
        raise ValueError("Bad CRC on DF20 mode response")
    if frame[3:9] != b"\x00\x00\x00\x01\x00\x01":
        raise ValueError(f"Unexpected DF20 mode payload: {frame[3:9].hex()}")


def validate_df20_ack_rx(rx: bytes, slave: int) -> None:
    if len(rx) < 5:
        raise ValueError(f"Short DF20 ack ({len(rx)} B)")
    if rx[0] == slave and rx[1] == 0x90:
        _check_df20_exception(rx)
    if len(rx) < DF20_ACK_RX_LEN:
        raise ValueError(f"Truncated DF20 ack ({len(rx)} < {DF20_ACK_RX_LEN} B)")
    frame = rx[:DF20_ACK_RX_LEN]
    expected_prefix = struct.pack(">BBHH", slave, 0x10, REG_DF20_CTRL, 5)
    if frame[:6] != expected_prefix:
        raise ValueError(f"Bad DF20 ack prefix: {frame[:6].hex()}")
    if not check_modbus_crc(frame):
        raise ValueError("Bad CRC on DF20 ack")


def validate_df21_rx(rx: bytes, slave: int) -> list[int]:
    return validate_fc03_rx(rx, slave, DF20_BLOCK_WORDS)


# ---------------------------------------------------------------------------
# Sector A Bootloader 0x0438 + Big-Endian XMODEM-1K Flasher Protocol
# ---------------------------------------------------------------------------

def baud_to_code(baud: int) -> int:
    if baud not in BAUD_CODES:
        allowed = ", ".join(str(b) for b in sorted(BAUD_CODES))
        raise ValueError(f"Unsupported XMODEM baud {baud} (allowed: {allowed})")
    return BAUD_CODES[baud]


def build_enter_boot_frame(slave: int, baud: int) -> bytes:
    """Build FC 0x10 write to 0x0438 (qty=2: [mode=0, baud_code])."""
    if not (1 <= slave <= 247):
        raise ValueError("Invalid Modbus slave")
    code = baud_to_code(baud)
    body = struct.pack(">BBHHBHH", slave, 0x10, REG_ENTER_BOOT, 2, 4, 0x0000, code)
    return body + struct.pack("<H", crc16_modbus(body))


def validate_enter_boot_echo(rx: bytes, slave: int) -> bool:
    if len(rx) != 8:
        return False
    expected = struct.pack(">BBHH", slave, 0x10, REG_ENTER_BOOT, 2)
    return rx[:6] == expected and check_modbus_crc(rx)


def crc16_xmodem(data: bytes) -> int:
    crc = 0x0000
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def build_xmodem_1k_block(block_num: int, le_words_1024: bytes) -> bytes:
    """Build 1029-byte XMODEM-1K packet with LE->BE word swap for Sector A bootloader."""
    if len(le_words_1024) != DSP_XMODEM_DATA:
        raise ValueError(f"XMODEM block must be {DSP_XMODEM_DATA} bytes")
    seq = block_num & 0xFF
    be_payload = bytearray(DSP_XMODEM_DATA)
    be_payload[0::2] = le_words_1024[1::2]
    be_payload[1::2] = le_words_1024[0::2]
    crc = crc16_xmodem(be_payload)
    return bytes([XMODEM_STX, seq, 0xFF - seq]) + bytes(be_payload) + struct.pack(">H", crc)


def xmodem_next_seq(seq: int) -> int:
    """Sector A bootloader wraps XMODEM sequence 255 -> 1 (not 0)."""
    s = seq & 0xFF
    return 1 if s == 0xFF else (s + 1)


def validate_dsp_image(data: bytes) -> tuple[int, int]:
    """Validate 224 KiB C28x application image structure. Returns (word_3d8000, word_3d9000)."""
    if len(data) != DSP_IMAGE_BYTES:
        raise ValueError(
            f"DSP image must be exactly {DSP_IMAGE_BYTES} bytes (224 KiB), got {len(data)}"
        )
    w0, w1 = struct.unpack_from("<HH", data, 0)
    if (w0, w1) != DSP_HEADER_WORDS:
        raise ValueError(
            f"Bad 0x3D8000 header: 0x{w0:04X} 0x{w1:04X} (expected 0x1234 0x5678)"
        )
    entry_off = (0x3D9000 - FLASH_START) * 2
    (entry_word,) = struct.unpack_from("<H", data, entry_off)
    if entry_word in (0x0000, 0xFFFF):
        raise ValueError(f"Blank 0x3D9000 application entry point: 0x{entry_word:04X}")
    foot_off = (0x3F3FF8 - FLASH_START) * 2
    footer = struct.unpack_from("<8H", data, foot_off)
    if footer != DSP_FOOTER_WORDS:
        raise ValueError(
            f"Bad 0x3F3FF8 bootloader footer: {[f'0x{w:04X}' for w in footer]}"
        )
    return w0, entry_word


def check_flash_interlock(
    app_running: bool,
    telemetry_ok: bool,
    load_w: int,
    chg_w: int,
    force_live: bool,
) -> tuple[bool, str]:
    if not app_running:
        return True, ""
    if not telemetry_ok:
        return False, "inverter app is running, but failed to read load/charge telemetry"
    if (load_w > 0 or chg_w > 0) and not force_live:
        return (
            False,
            f"active AC load ({load_w} W) or charging power ({chg_w} W) detected "
            "(disconnect load/charging or pass --force-live to override)",
        )
    return True, ""
