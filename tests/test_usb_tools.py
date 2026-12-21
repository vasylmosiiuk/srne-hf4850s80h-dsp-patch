#!/usr/bin/env python3
"""Unit tests for standalone USB-RS485 protocol, dumper, and flasher tools."""

from __future__ import annotations

import pathlib
import struct
import sys
import tempfile
import unittest

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tools"))

import srne_dump  # noqa: E402
import srne_flash  # noqa: E402
import srne_proto as proto  # noqa: E402


def make_synthetic_dsp_image() -> bytes:
    buf = bytearray(b"\xFF" * proto.DSP_IMAGE_BYTES)
    struct.pack_into("<2H", buf, 0, *proto.DSP_HEADER_WORDS)
    entry_off = (0x3D9000 - proto.FLASH_START) * 2
    struct.pack_into("<H", buf, entry_off, 0x0040)
    foot_off = (0x3F3FF8 - proto.FLASH_START) * 2
    struct.pack_into("<8H", buf, foot_off, *proto.DSP_FOOTER_WORDS)
    return bytes(buf)


def fc03_reply(slave: int, words: list[int]) -> bytes:
    body = struct.pack(">BBB", slave, 0x03, len(words) * 2) + struct.pack(f">{len(words)}H", *words)
    return body + struct.pack("<H", proto.crc16_modbus(body))


class FakeBootloaderSerial:
    """In-memory mock of SRNE app + Sector A XMODEM-1K bootloader."""

    def __init__(self, fw_ver: int = 617, load_w: int = 0, chg_w: int = 0, mode: str = "app"):
        self.baudrate = 9600
        self.fw_ver = fw_ver
        self.load_w = load_w
        self.chg_w = chg_w
        self.in_boot = (mode == "boot")
        self.in_xmodem = False
        self.rx_queue = bytearray()
        self.received_image = bytearray()
        self.expected_seq = 1
        self.nak_once_on_blk = 2  # exercise retry path on block #2

    def reset_input_buffer(self) -> None:
        self.rx_queue.clear()

    def flush(self) -> None:
        pass

    def read(self, n: int = 1) -> bytes:
        if not self.rx_queue and self.in_xmodem and not self.received_image:
            # Real Sector A bootloader emits 'C' periodically after flash erase completes
            self.rx_queue.append(proto.XMODEM_CRC_C)
        if not self.rx_queue:
            return b""
        out = bytes(self.rx_queue[:n])
        del self.rx_queue[:n]
        return out

    def write(self, data: bytes) -> int:
        if self.in_xmodem:
            if len(data) == 1 and data[0] == proto.XMODEM_EOT:
                self.rx_queue.append(proto.XMODEM_ACK)
                self.in_xmodem = False
                self.in_boot = False
                return len(data)
            assert len(data) == proto.DSP_XMODEM_PKT
            assert data[0] == proto.XMODEM_STX
            seq = data[1]
            assert data[2] == 0xFF - seq
            payload = data[3 : 3 + proto.DSP_XMODEM_DATA]
            (got_crc,) = struct.unpack(">H", data[-2:])
            assert got_crc == proto.crc16_xmodem(payload)
            if self.nak_once_on_blk == seq:
                self.nak_once_on_blk = -1
                self.rx_queue.append(proto.XMODEM_NAK)
                return len(data)
            assert seq == self.expected_seq
            # Convert big-endian wire order back to LE C28x words
            le = bytearray(proto.DSP_XMODEM_DATA)
            le[0::2] = payload[1::2]
            le[1::2] = payload[0::2]
            self.received_image.extend(le)
            self.expected_seq = proto.xmodem_next_seq(self.expected_seq)
            self.rx_queue.append(proto.XMODEM_ACK)
            return len(data)

        # Modbus RTU at 9600 bps
        if len(data) == 8 and data[1] == 0x03 and not self.in_boot:
            reg = (data[2] << 8) | data[3]
            if reg == proto.REG_FW_VERSION:
                self.rx_queue.extend(fc03_reply(data[0], [self.fw_ver]))
            elif reg == proto.REG_LOAD_POWER:
                self.rx_queue.extend(fc03_reply(data[0], [self.load_w]))
            elif reg == proto.REG_CHARGE_POWER:
                self.rx_queue.extend(fc03_reply(data[0], [self.chg_w]))
        elif len(data) == 13 and data[1] == 0x10 and ((data[2] << 8) | data[3]) == proto.REG_ENTER_BOOT:
            assert proto.check_modbus_crc(data)
            echo_body = data[:6]
            self.rx_queue.extend(echo_body + struct.pack("<H", proto.crc16_modbus(echo_body)))
            self.in_boot = True
            self.in_xmodem = True
        return len(data)


class FakeDumpSerial:
    """In-memory mock of SRNE DF20/DF21 Flash reader."""

    def __init__(self, flash_bytes: bytes, start_word: int):
        self.flash_bytes = flash_bytes
        self.start_word = start_word
        self.rx_queue = bytearray()
        self.slots = [start_word] * 8
        self.enabled = False
        self.disable_count = 0

    def reset_input_buffer(self) -> None:
        self.rx_queue.clear()

    def flush(self) -> None:
        pass

    def read(self, n: int = 1) -> bytes:
        out = bytes(self.rx_queue[:n])
        del self.rx_queue[:n]
        return out

    def write(self, data: bytes) -> int:
        assert proto.check_modbus_crc(data)
        slave, fc = data[0], data[1]
        reg = (data[2] << 8) | data[3]
        if fc == 0x03 and reg == proto.REG_FW_VERSION:
            self.rx_queue.extend(fc03_reply(slave, [617]))
        elif fc == 0x03 and reg == proto.REG_DF21_RESULT:
            assert self.enabled
            words = []
            for addr in self.slots:
                off = (addr - self.start_word) * 2
                (w,) = struct.unpack_from("<H", self.flash_bytes, off)
                words.append(w)
            self.rx_queue.extend(fc03_reply(slave, words))
        elif fc == 0x10 and reg == proto.REG_DF20_CTRL:
            sub = data[7]
            if sub == 0x00:
                body = bytes([slave, 0x03, 0x04, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01])
                self.rx_queue.extend(body + struct.pack("<H", proto.crc16_modbus(body)))
            elif sub == 0x02:
                self.enabled = bool(data[8])
                if not self.enabled:
                    self.disable_count += 1
                ack = data[:6]
                self.rx_queue.extend(ack + struct.pack("<H", proto.crc16_modbus(ack)))
            elif sub == 0x03:
                slot = data[8]
                (addr,) = struct.unpack_from(">I", data, 9)
                self.slots[slot] = addr
                ack = data[:6]
                self.rx_queue.extend(ack + struct.pack("<H", proto.crc16_modbus(ack)))
        return len(data)


class TestUsbTools(unittest.TestCase):
    def test_df20_whitelist_and_frames(self) -> None:
        self.assertTrue(proto.flash_range_allowed(0x3D8000, 8))
        self.assertTrue(proto.flash_range_allowed(0x3F7FF8, 8))
        self.assertFalse(proto.flash_range_allowed(0x00E800, 1))
        self.assertFalse(proto.flash_range_allowed(0x3D7FFF, 1))
        self.assertFalse(proto.flash_range_allowed(0x3F8000, 1))
        with self.assertRaises(ValueError):
            proto.build_df20_set_slot(1, 0, 0x000000)

        mode_rx = bytes([1, 0x03, 0x04, 0, 0, 0, 1, 0, 1])
        mode_rx += struct.pack("<H", proto.crc16_modbus(mode_rx))
        proto.validate_df20_mode_rx(mode_rx, 1)

    def test_xmodem_block_byte_swap_and_seq_wrap(self) -> None:
        raw = struct.pack("<512H", *range(0x1000, 0x1200))
        pkt = proto.build_xmodem_1k_block(1, raw)
        self.assertEqual(len(pkt), 1029)
        self.assertEqual(pkt[:3], bytes([proto.XMODEM_STX, 1, 0xFE]))
        # Word 0x1000 LE [0x00, 0x10] -> wire BE [0x10, 0x00]
        self.assertEqual(pkt[3:5], b"\x10\x00")
        self.assertEqual(proto.xmodem_next_seq(254), 255)
        self.assertEqual(proto.xmodem_next_seq(255), 1)

    def test_image_validation_rejects_bad_header_or_footer(self) -> None:
        good = make_synthetic_dsp_image()
        self.assertEqual(proto.validate_dsp_image(good), (0x1234, 0x0040))

        bad_hdr = bytearray(good)
        bad_hdr[0] = 0x00
        with self.assertRaises(ValueError):
            proto.validate_dsp_image(bytes(bad_hdr))

        bad_foot = bytearray(good)
        bad_foot[-1] ^= 0xFF
        with self.assertRaises(ValueError):
            proto.validate_dsp_image(bytes(bad_foot))

    def test_interlock_blocks_active_load_or_charge(self) -> None:
        ok, _ = proto.check_flash_interlock(True, True, 0, 0, False)
        self.assertTrue(ok)
        ok, msg = proto.check_flash_interlock(True, True, 250, 0, False)
        self.assertFalse(ok)
        self.assertIn("250 W", msg)
        ok, _ = proto.check_flash_interlock(True, True, 250, 0, True)
        self.assertTrue(ok)
        ok, _ = proto.check_flash_interlock(False, False, 999, 999, False)
        self.assertTrue(ok)

    def test_end_to_end_mock_flash_app_and_boot_modes(self) -> None:
        img = make_synthetic_dsp_image()

        # Active load must be blocked in app mode
        busy_ser = FakeBootloaderSerial(fw_ver=617, load_w=120, chg_w=0)
        with self.assertRaises(RuntimeError):
            srne_flash.flash_dsp_image(busy_ser, img, baud=9600, mode="app", post_boot_wait_s=0.0)

        # Clean app-mode flash at 19200 bps (with simulated NAK retry on block 2)
        ser = FakeBootloaderSerial(fw_ver=617, load_w=0, chg_w=0, mode="app")
        rc = srne_flash.flash_dsp_image(ser, img, baud=19200, mode="app", post_boot_wait_s=0.0)
        self.assertEqual(rc, 0)
        self.assertEqual(ser.baudrate, 9600)
        self.assertEqual(bytes(ser.received_image), img)

        # Bootloader recovery mode
        boot_ser = FakeBootloaderSerial(fw_ver=617, mode="boot")
        rc = srne_flash.flash_dsp_image(boot_ser, img, baud=9600, mode="boot", post_boot_wait_s=0.0)
        self.assertEqual(rc, 0)
        self.assertEqual(bytes(boot_ser.received_image), img)

    def test_end_to_end_mock_dump_boot_region_with_verify_and_disable(self) -> None:
        # 32 KiB synthetic bootloader region (0x3F4000..0x3F7FFF)
        boot_bytes = bytes((i * 37) & 0xFF for i in range(32768))
        fake = FakeDumpSerial(boot_bytes, proto.BOOT_START)
        sess = srne_dump.SerialModbusSession(fake, slave=1, timeout_s=0.5, gap_s=0.0)
        with tempfile.TemporaryDirectory() as td:
            out = pathlib.Path(td) / "boot.bin"
            rc = srne_dump.run_dump_session(
                sess=sess,
                region="boot",
                out_path=out,
                resume=False,
                verify=True,
                settle_s=0.0,
                samples=1,
            )
            self.assertEqual(rc, 0)
            self.assertFalse(fake.enabled)
            self.assertGreaterEqual(fake.disable_count, 1)
            self.assertEqual(out.read_bytes(), boot_bytes)


if __name__ == "__main__":
    unittest.main()
