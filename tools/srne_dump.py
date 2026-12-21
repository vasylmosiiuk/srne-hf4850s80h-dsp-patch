#!/usr/bin/env python3
"""Direct USB-RS485 Flash dumper for SRNE HF4850S80-H (TMS320F28069).

Connects directly to the inverter's RS485/USB-serial port at 9600 8N1 and reads
TMS320F28069 Flash (strictly whitelisted to 0x3D8000..0x3F7FFF) via the factory
DF20/DF21 diagnostic registers.

Features:
  - `probe` mode: verifies connectivity, firmware version, and DF20 header words
  - `dump` mode: dumps `app` (224 KiB), `boot` (32 KiB), or `full` (256 KiB)
  - Checkpoint/resume support (`--resume`) for safe recovery on USB glitches
  - Optional full read-back verification (`--verify`)
  - Mandatory `DF20 enable=0` cleanup on exit, error, or Ctrl-C

Requires: pyserial (`pip install -r requirements.txt`)
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import pathlib
import struct
import sys
import time
from typing import Any

from srne_proto import (
    APP_END,
    DF20_ACK_RX_LEN,
    DF20_BLOCK_WORDS,
    DF20_MODE_RX_LEN,
    DF21_RESULT_RX_LEN,
    FLASH_START,
    REG_CHARGE_POWER,
    REG_FW_VERSION,
    REG_LOAD_POWER,
    REGIONS,
    build_df20_enable,
    build_df20_mode_select,
    build_df20_set_slot,
    build_df21_read,
    build_fc03,
    validate_df20_ack_rx,
    validate_df20_mode_rx,
    validate_df21_rx,
    validate_dsp_image,
    validate_fc03_rx,
)

CHECKPOINT_BLOCKS = 64  # persist progress every 64 blocks (1 KiB)


class SerialModbusSession:
    """Thin half-duplex RS485 Modbus RTU transport over pyserial."""

    def __init__(self, ser: Any, slave: int = 1, timeout_s: float = 0.8, gap_s: float = 0.015):
        self.ser = ser
        self.slave = slave
        self.timeout_s = timeout_s
        self.gap_s = gap_s
        self.session_open = False
        self.df20_enabled = False

    def transact(self, tx: bytes, expected_len: int, timeout_s: float | None = None) -> bytes:
        if self.gap_s > 0:
            time.sleep(self.gap_s)
        self.ser.reset_input_buffer()
        self.ser.write(tx)
        self.ser.flush()

        deadline = time.monotonic() + (timeout_s if timeout_s is not None else self.timeout_s)
        buf = bytearray()
        while len(buf) < expected_len and time.monotonic() < deadline:
            remaining = expected_len - len(buf)
            chunk = self.ser.read(remaining)
            if chunk:
                buf.extend(chunk)
                # Early exit if we already have a complete 5-byte standard exception
                if len(buf) >= 5 and buf[0] == self.slave and (buf[1] & 0x80) and buf[2] != 0xDF:
                    break
                # Early exit for 8-byte DF20 custom exception
                if len(buf) >= 8 and buf[0] == self.slave and buf[1] == 0x90 and buf[2] == 0xDF:
                    break
        return bytes(buf)

    def read_reg(self, reg_addr: int) -> int:
        tx = build_fc03(self.slave, reg_addr, 1)
        rx = self.transact(tx, 7)
        return validate_fc03_rx(rx, self.slave, 1)[0]

    def send_enable(self, on: bool) -> None:
        tx = build_df20_enable(self.slave, on)
        rx = self.transact(tx, DF20_ACK_RX_LEN)
        validate_df20_ack_rx(rx, self.slave)

    def force_disable(self, retries: int = 5) -> bool:
        for attempt in range(retries):
            try:
                self.send_enable(False)
                self.df20_enabled = False
                self.session_open = False
                return True
            except Exception as exc:
                if attempt + 1 == retries:
                    print(
                        f"\nCRITICAL: DF20 disable unconfirmed after {retries} attempts ({exc}). "
                        "Power-cycle or re-run `srne_dump.py probe` to confirm DF20 is disabled.",
                        file=sys.stderr,
                    )
                time.sleep(0.2)
        return False

    def open_df20(self) -> None:
        self.session_open = True
        self.df20_enabled = False
        try:
            self.send_enable(False)
            tx = build_df20_mode_select(self.slave)
            rx = self.transact(tx, DF20_MODE_RX_LEN)
            validate_df20_mode_rx(rx, self.slave)
        except Exception:
            self.force_disable()
            raise

    def read_flash_block(
        self,
        word_addr: int,
        count: int = DF20_BLOCK_WORDS,
        settle_s: float = 0.025,
        samples: int = 1,
        keep_enabled: bool = True,
        retries: int = 4,
    ) -> list[int]:
        last_exc: Exception | None = None
        for attempt in range(retries):
            try:
                if not self.session_open:
                    self.open_df20()
                for slot in range(DF20_BLOCK_WORDS):
                    addr = word_addr + slot if slot < count else (word_addr + count - 1)
                    tx = build_df20_set_slot(self.slave, slot, addr)
                    rx = self.transact(tx, DF20_ACK_RX_LEN)
                    validate_df20_ack_rx(rx, self.slave)
                if not self.df20_enabled:
                    self.send_enable(True)
                    self.df20_enabled = True

                time.sleep(settle_s)
                first = validate_df21_rx(
                    self.transact(build_df21_read(self.slave), DF21_RESULT_RX_LEN),
                    self.slave,
                )
                for _ in range(1, samples):
                    time.sleep(settle_s)
                    other = validate_df21_rx(
                        self.transact(build_df21_read(self.slave), DF21_RESULT_RX_LEN),
                        self.slave,
                    )
                    if other[:count] != first[:count]:
                        raise ValueError(f"Unstable read at 0x{word_addr:06X}")
                if not keep_enabled:
                    self.force_disable()
                return first[:count]
            except Exception as exc:
                last_exc = exc
                self.force_disable()
                if attempt + 1 < retries:
                    time.sleep(0.15)
        raise RuntimeError(f"Failed to read 0x{word_addr:06X} after {retries} attempts: {last_exc}")


def open_serial(port: str, baud: int = 9600) -> Any:
    try:
        import serial  # type: ignore
    except ImportError as exc:
        raise SystemExit(
            "ERROR: pyserial is required. Install with: pip install -r requirements.txt"
        ) from exc
    return serial.Serial(
        port=port,
        baudrate=baud,
        bytesize=serial.EIGHTBITS,
        parity=serial.PARITY_NONE,
        stopbits=serial.STOPBITS_ONE,
        timeout=0.05,
        write_timeout=2.0,
    )


def cmd_probe(args: argparse.Namespace) -> int:
    with open_serial(args.port, 9600) as ser:
        sess = SerialModbusSession(ser, slave=args.slave)
        try:
            fw = sess.read_reg(REG_FW_VERSION)
            load_w = sess.read_reg(REG_LOAD_POWER)
            chg_w = sess.read_reg(REG_CHARGE_POWER)
            print(f"Inverter responded on {args.port} (slave {args.slave}):")
            print(f"  Firmware version (0x0014): {fw} (0x{fw:04X})")
            print(f"  AC load power    (0x021B): {load_w} W")
            print(f"  Charge power     (0x010E): {chg_w} W")
            hdr = sess.read_flash_block(
                FLASH_START, DF20_BLOCK_WORDS, settle_s=args.settle_ms / 1000.0,
                samples=2, keep_enabled=False,
            )
            print(f"  DF20/DF21 Flash @ 0x3D8000: {' '.join(f'{w:04X}' for w in hdr)}")
            if (hdr[0], hdr[1]) == (0x1234, 0x5678):
                print("  DF20/DF21 Flash readback: OK (header 1234 5678 verified)")
            else:
                print("  WARNING: Unexpected header at 0x3D8000 (expected 1234 5678)")
        finally:
            if sess.session_open or sess.df20_enabled:
                sess.force_disable()
    return 0


def run_dump_session(
    sess: SerialModbusSession,
    region: str,
    out_path: pathlib.Path,
    resume: bool,
    verify: bool,
    settle_s: float,
    samples: int,
) -> int:
    start_word, end_word = REGIONS[region]
    total_words = end_word - start_word
    total_blocks = total_words // DF20_BLOCK_WORDS
    total_bytes = total_words * 2

    part_path = out_path.with_suffix(out_path.suffix + ".part")
    state_path = out_path.with_suffix(out_path.suffix + ".state.json")
    out_path.parent.mkdir(parents=True, exist_ok=True)

    start_block = 0
    if resume and part_path.is_file() and state_path.is_file():
        st = json.loads(state_path.read_text(encoding="utf-8"))
        if st.get("region") == region and st.get("total_blocks") == total_blocks:
            saved_blocks = int(st.get("blocks_done", 0))
            if part_path.stat().st_size >= saved_blocks * DF20_BLOCK_WORDS * 2:
                start_block = saved_blocks
                print(f"Resuming '{region}' dump at block {start_block}/{total_blocks} ({part_path})")

    if start_block == 0:
        data = bytearray(total_bytes)
        if part_path.exists():
            part_path.unlink()
        if state_path.exists():
            state_path.unlink()
    else:
        raw = part_path.read_bytes()
        data = bytearray(total_bytes)
        data[: len(raw)] = raw[:total_bytes]

    t0 = time.monotonic()
    try:
        fw = sess.read_reg(REG_FW_VERSION)
        print(
            f"Dumping region '{region}' (0x{start_word:06X}..0x{end_word - 1:06X}, "
            f"{total_bytes:,} B / {total_blocks:,} blocks) from FW {fw}..."
        )
        for blk in range(start_block, total_blocks):
            w_addr = start_word + blk * DF20_BLOCK_WORDS
            words = sess.read_flash_block(
                w_addr,
                DF20_BLOCK_WORDS,
                settle_s=settle_s,
                samples=samples,
                keep_enabled=True,
            )
            off = blk * DF20_BLOCK_WORDS * 2
            struct.pack_into("<8H", data, off, *words)

            done = blk + 1
            if (done % CHECKPOINT_BLOCKS == 0) or (done == total_blocks):
                part_path.write_bytes(data[: done * DF20_BLOCK_WORDS * 2])
                state_path.write_text(
                    json.dumps({"region": region, "total_blocks": total_blocks, "blocks_done": done}),
                    encoding="utf-8",
                )
                elapsed = max(time.monotonic() - t0, 1e-3)
                rate = (done - start_block) / elapsed
                eta = (total_blocks - done) / rate if rate > 0 else 0.0
                pct = 100.0 * done / total_blocks
                sys.stdout.write(
                    f"\r  Read: {done:,}/{total_blocks:,} blocks ({pct:5.1f}%) | "
                    f"{rate:5.1f} blk/s | ETA {int(eta // 60):02d}:{int(eta % 60):02d}   "
                )
                sys.stdout.flush()
        print()

        if verify:
            print("Verifying dump in reverse order...")
            t_ver = time.monotonic()
            for idx, blk in enumerate(range(total_blocks - 1, -1, -1), 1):
                w_addr = start_word + blk * DF20_BLOCK_WORDS
                words = sess.read_flash_block(
                    w_addr,
                    DF20_BLOCK_WORDS,
                    settle_s=settle_s,
                    samples=1,
                    keep_enabled=True,
                )
                off = blk * DF20_BLOCK_WORDS * 2
                expected = list(struct.unpack_from("<8H", data, off))
                if words != expected:
                    raise RuntimeError(
                        f"Verification mismatch at 0x{w_addr:06X}: "
                        f"dump={expected} vs verify={words}"
                    )
                if (idx % CHECKPOINT_BLOCKS == 0) or (idx == total_blocks):
                    elapsed = max(time.monotonic() - t_ver, 1e-3)
                    rate = idx / elapsed
                    eta = (total_blocks - idx) / rate if rate > 0 else 0.0
                    pct = 100.0 * idx / total_blocks
                    sys.stdout.write(
                        f"\r  Verify: {idx:,}/{total_blocks:,} blocks ({pct:5.1f}%) | "
                        f"{rate:5.1f} blk/s | ETA {int(eta // 60):02d}:{int(eta % 60):02d}   "
                    )
                    sys.stdout.flush()
            print()
    finally:
        if sess.session_open or sess.df20_enabled:
            sess.force_disable()

    if region == "app":
        w0, entry = validate_dsp_image(bytes(data))
        print(f"Structural check OK: 0x3D8000=0x{w0:04X}, 0x3D9000=0x{entry:04X}, footer verified.")
    elif region == "full":
        app_len = (APP_END - FLASH_START) * 2
        w0, entry = validate_dsp_image(bytes(data[:app_len]))
        print(f"App half structural check OK: 0x3D8000=0x{w0:04X}, 0x3D9000=0x{entry:04X}, footer verified.")

    tmp_final = out_path.with_suffix(out_path.suffix + ".tmp")
    tmp_final.write_bytes(data)
    os.replace(tmp_final, out_path)
    if part_path.exists():
        part_path.unlink()
    if state_path.exists():
        state_path.unlink()

    sha = hashlib.sha256(data).hexdigest()
    print(f"Saved {out_path} ({len(data):,} bytes)")
    print(f"SHA-256: {sha}")
    return 0


def cmd_dump(args: argparse.Namespace) -> int:
    with open_serial(args.port, 9600) as ser:
        sess = SerialModbusSession(ser, slave=args.slave)
        return run_dump_session(
            sess=sess,
            region=args.region,
            out_path=pathlib.Path(args.out),
            resume=args.resume,
            verify=args.verify,
            settle_s=args.settle_ms / 1000.0,
            samples=args.samples,
        )


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="Direct USB-RS485 Flash dumper for SRNE HF4850S80-H (TMS320F28069)"
    )
    ap.add_argument("--port", required=True, help="Serial port (e.g. /dev/ttyUSB0, /dev/cu.usbserial-*, COM3)")
    ap.add_argument("--slave", type=int, default=1, help="Modbus slave address (default: 1)")
    ap.add_argument("--settle-ms", type=float, default=25.0, help="DF20 settle delay in ms (default: 25)")

    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("probe", help="Probe inverter version, load/charge telemetry, and DF20 header")

    p_dump = sub.add_parser("dump", help="Dump TMS320F28069 Flash region to a binary file")
    p_dump.add_argument("--region", choices=("app", "boot", "full"), default="app",
                        help="Flash region: app (224 KiB), boot (32 KiB), or full (256 KiB)")
    p_dump.add_argument("--out", required=True, help="Output .bin path")
    p_dump.add_argument("--resume", action="store_true", help="Resume an interrupted dump from .part/.state.json")
    p_dump.add_argument("--verify", action="store_true", help="Run full reverse-order read-back verification")
    p_dump.add_argument("--samples", type=int, default=1, choices=(1, 2),
                        help="DF21 reads per block (2 = double-read stability check, slower)")

    args = ap.parse_args(argv)
    try:
        if args.cmd == "probe":
            return cmd_probe(args)
        return cmd_dump(args)
    except KeyboardInterrupt:
        print("\nInterrupted by user.", file=sys.stderr)
        return 130


if __name__ == "__main__":
    raise SystemExit(main())
