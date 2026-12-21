#!/usr/bin/env python3
"""Direct USB-RS485 XMODEM-1K DSP flasher for SRNE HF4850S80-H (TMS320F28069).

Connects directly to the inverter's RS485/USB-serial port and flashes a validated
224 KiB (229,376 B) TMS320F28069 application image via the factory Sector A
bootloader (Modbus FC 0x10 register 0x0438 + big-endian XMODEM-1K).

Safety features:
  - Validates exact 224 KiB size, 0x3D8000 header, 0x3D9000 entry point, and
    0x3F3FF8 bootloader footer before opening the serial port
  - Enforces zero AC load (0x021B) and zero charging power (0x010E) interlock
    whenever a running inverter app responds (in both `app` and `boot` modes)
  - Requires explicit `--confirm FLASH_DSP` (or `--dry-run` for safe preflight)
  - Whitelists only DSP-supported baud rates: 9600 (default, the only rate
    verified on live hardware), 19200 and 38400 (experimental; 38400 fails
    through the comms-port optocouplers)
  - Supports `--mode boot` recovery polling (up to 240 s) if a prior flash was
    interrupted and the inverter is sitting in Sector A bootloader
  - Restores 9600 8N1 and verifies post-boot firmware version (0x0014 != 0)

Requires: pyserial (`pip install -r requirements.txt`)
"""

from __future__ import annotations

import argparse
import hashlib
import pathlib
import sys
import time
from typing import Any

from srne_proto import (
    BAUD_CODES,
    DSP_XMODEM_BLOCKS,
    DSP_XMODEM_DATA,
    REG_CHARGE_POWER,
    REG_FW_VERSION,
    REG_LOAD_POWER,
    XMODEM_ABORT,
    XMODEM_ACK,
    XMODEM_CAN,
    XMODEM_CRC_C,
    XMODEM_EOT,
    XMODEM_NAK,
    build_enter_boot_frame,
    build_fc03,
    build_xmodem_1k_block,
    check_flash_interlock,
    validate_dsp_image,
    validate_enter_boot_echo,
    validate_fc03_rx,
    xmodem_next_seq,
)

APP_TRIGGER_RETRIES = 3
BOOT_POLL_TIMEOUT_S = 240.0
BOOT_POLL_STEP_S = 0.2
SYNC_WAIT_TIMEOUT_S = 120.0
BLOCK_ACK_TIMEOUT_S = 12.5
LINE_SILENCE_S = 0.25
BLOCK_MAX_RETRIES = 10
EOT_MAX_RETRIES = 3
POST_BOOT_WAIT_S = 6.5
POST_PROBE_TIMEOUT_S = 15.0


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
        write_timeout=5.0,
    )


def _transact(ser: Any, tx: bytes, expected_len: int, timeout_s: float) -> bytes:
    ser.reset_input_buffer()
    ser.write(tx)
    ser.flush()
    deadline = time.monotonic() + timeout_s
    buf = bytearray()
    while len(buf) < expected_len and time.monotonic() < deadline:
        chunk = ser.read(expected_len - len(buf))
        if chunk:
            buf.extend(chunk)
    return bytes(buf)


def read_reg_9600(ser: Any, slave: int, reg_addr: int, timeout_s: float = 0.8) -> int | None:
    tx = build_fc03(slave, reg_addr, 1)
    rx = _transact(ser, tx, 7, timeout_s)
    try:
        return validate_fc03_rx(rx, slave, 1)[0]
    except ValueError:
        return None


def wait_rx_byte(ser: Any, timeout_s: float) -> int | None:
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        b = ser.read(1)
        if b:
            return b[0]
    return None


def wait_line_silence(ser: Any, quiet_s: float = LINE_SILENCE_S, max_wait_s: float = 1.5) -> None:
    start = time.monotonic()
    last_rx = start
    while time.monotonic() - start < max_wait_s:
        chunk = ser.read(64)
        now = time.monotonic()
        if chunk:
            last_rx = now
        elif now - last_rx >= quiet_s:
            return
        time.sleep(0.01)


def send_xmodem_abort(ser: Any) -> None:
    try:
        ser.write(bytes([XMODEM_CAN, XMODEM_CAN, XMODEM_ABORT]))
        ser.flush()
        time.sleep(0.02)
    except Exception:
        pass


def flash_dsp_image(
    ser: Any,
    image: bytes,
    slave: int = 1,
    baud: int = 9600,
    mode: str = "app",
    force_live: bool = False,
    dry_run: bool = False,
    post_boot_wait_s: float = POST_BOOT_WAIT_S,
) -> int:
    w0, entry = validate_dsp_image(image)
    sha = hashlib.sha256(image).hexdigest()
    print(f"Image validated: {len(image):,} B | 0x3D8000=0x{w0:04X} | 0x3D9000=0x{entry:04X}")
    print(f"SHA-256: {sha}")

    # 1) Preflight probe & load/charge safety interlock at 9600 8N1
    pre_fw = read_reg_9600(ser, slave, REG_FW_VERSION)
    app_running = (pre_fw is not None) and (pre_fw != 0)
    if mode == "app" and not app_running:
        raise RuntimeError(
            "Inverter app did not respond at 0x0014 on 9600 8N1. "
            "Check cable/polarity or use --mode boot if the DSP is already in bootloader."
        )

    if app_running:
        load_w = read_reg_9600(ser, slave, REG_LOAD_POWER)
        chg_w = read_reg_9600(ser, slave, REG_CHARGE_POWER)
        tel_ok = (load_w is not None) and (chg_w is not None)
        print(
            f"Live inverter detected: FW={pre_fw} (0x{pre_fw:04X}) | "
            f"load={load_w if load_w is not None else '?'} W | "
            f"charge={chg_w if chg_w is not None else '?'} W"
        )
        ok, err = check_flash_interlock(
            True, tel_ok, load_w or 0, chg_w or 0, force_live
        )
        if not ok:
            raise RuntimeError(f"Safety interlock blocked flash: {err}")
    else:
        print("No running inverter app at 0x0014; proceeding in bootloader recovery mode (--mode boot).")

    if dry_run:
        print("DRY RUN OK: image and preflight checks passed; 0x0438 trigger NOT sent.")
        return 0

    # 2) Trigger Sector A bootloader via 0x0438 at 9600 8N1
    trig_tx = build_enter_boot_frame(slave, baud)
    triggered = False
    if mode == "app":
        print(f"Sending 0x0438 bootloader trigger (target XMODEM baud: {baud} bps)...")
        for attempt in range(APP_TRIGGER_RETRIES):
            rx = _transact(ser, trig_tx, 8, 1.0)
            if validate_enter_boot_echo(rx, slave):
                triggered = True
                break
            # If the 8-byte echo was lost on RS485, check whether 0x0014 stopped responding
            if read_reg_9600(ser, slave, REG_FW_VERSION, timeout_s=0.6) is None:
                print("0x0438 echo lost, but 0x0014 stopped responding; assuming DSP entered bootloader.")
                triggered = True
                break
            if attempt + 1 < APP_TRIGGER_RETRIES:
                time.sleep(0.2)
    else:
        print(
            f"Polling 0x0438 bootloader trigger at 9600 bps for up to {int(BOOT_POLL_TIMEOUT_S)} s "
            "(power-cycle the inverter now if needed)..."
        )
        t0 = time.monotonic()
        while time.monotonic() - t0 < BOOT_POLL_TIMEOUT_S:
            rx = _transact(ser, trig_tx, 8, 0.3)
            if validate_enter_boot_echo(rx, slave):
                triggered = True
                break
            time.sleep(BOOT_POLL_STEP_S)

    if not triggered:
        raise RuntimeError(
            "No 0x0438 bootloader echo received. "
            + ("Power-cycle and retry --mode boot." if mode == "boot" else "Inverter rejected trigger.")
        )

    # 3) Switch UART baud if requested and wait for XMODEM 'C' (Sector B..H erase runs now)
    entered_xmodem = False
    try:
        time.sleep(0.03)
        if baud != 9600:
            ser.baudrate = baud
        ser.reset_input_buffer()

        print(f"0x0438 echo OK! Waiting for XMODEM 'C' at {baud} bps (Flash erase in progress)...")
        sync_t0 = time.monotonic()
        got_sync = False
        can_count = 0
        while time.monotonic() - sync_t0 < SYNC_WAIT_TIMEOUT_S:
            ch = wait_rx_byte(ser, 0.2)
            if ch is None:
                continue
            if ch == XMODEM_CRC_C:
                got_sync = True
                break
            if ch == XMODEM_CAN:
                can_count += 1
                if can_count >= 2:
                    raise RuntimeError("DSP bootloader sent CAN during Flash erase (retry --mode boot)")
            else:
                can_count = 0

        if not got_sync:
            raise RuntimeError(
                f"Timeout ({int(SYNC_WAIT_TIMEOUT_S)} s) waiting for XMODEM 'C' "
                "(DSP may be erased in bootloader; retry --mode boot)"
            )

        # 4) Stream all 224 big-endian XMODEM-1K blocks
        entered_xmodem = True
        print(f"Got 'C'! Streaming {DSP_XMODEM_BLOCKS} XMODEM-1K blocks at {baud} bps...")
        seq = 1
        total_retries = 0
        t_start = time.monotonic()

        for blk in range(DSP_XMODEM_BLOCKS):
            chunk = image[blk * DSP_XMODEM_DATA : (blk + 1) * DSP_XMODEM_DATA]
            pkt = build_xmodem_1k_block(seq, chunk)
            acked = False

            for retry in range(BLOCK_MAX_RETRIES + 1):
                if retry > 0:
                    total_retries += 1
                    wait_line_silence(ser)
                ser.reset_input_buffer()
                ser.write(pkt)
                ser.flush()

                ack_t0 = time.monotonic()
                can_rx = 0
                while time.monotonic() - ack_t0 < BLOCK_ACK_TIMEOUT_S:
                    ch = wait_rx_byte(ser, 0.1)
                    if ch is None:
                        continue
                    if ch == XMODEM_ACK:
                        acked = True
                        break
                    if ch == XMODEM_NAK or (blk == 0 and ch == XMODEM_CRC_C):
                        break
                    if ch == XMODEM_CAN:
                        can_rx += 1
                        if can_rx >= 2:
                            raise RuntimeError("DSP bootloader cancelled transfer (CAN; retry --mode boot)")
                    else:
                        can_rx = 0
                if acked:
                    break

            if not acked:
                send_xmodem_abort(ser)
                raise RuntimeError(
                    f"Block {blk + 1}/{DSP_XMODEM_BLOCKS} failed after {BLOCK_MAX_RETRIES} retries "
                    "(DSP in bootloader; retry --mode boot)"
                )

            seq = xmodem_next_seq(seq)
            elapsed = max(time.monotonic() - t_start, 1e-3)
            pct = 100.0 * (blk + 1) / DSP_XMODEM_BLOCKS
            sys.stdout.write(
                f"\r  Flashing: {blk + 1}/{DSP_XMODEM_BLOCKS} blocks ({pct:5.1f}%) | "
                f"retries={total_retries} | {elapsed:5.1f} s   "
            )
            sys.stdout.flush()
        print()

        # 5) Send EOT and wait for final ACK
        eot_acked = False
        for _ in range(EOT_MAX_RETRIES):
            ser.reset_input_buffer()
            ser.write(bytes([XMODEM_EOT]))
            ser.flush()
            t_eot = time.monotonic()
            while time.monotonic() - t_eot < BLOCK_ACK_TIMEOUT_S:
                ch = wait_rx_byte(ser, 0.1)
                if ch == XMODEM_ACK:
                    eot_acked = True
                    break
                if ch == XMODEM_NAK:
                    break
            if eot_acked:
                break

        if not eot_acked:
            raise RuntimeError("No ACK received for final EOT (check inverter boot or retry --mode boot)")

        entered_xmodem = False
        print(f"Transfer complete ({DSP_XMODEM_BLOCKS}/{DSP_XMODEM_BLOCKS} blocks, {total_retries} retries)!")
    except KeyboardInterrupt:
        if entered_xmodem:
            send_xmodem_abort(ser)
        raise
    finally:
        if ser.baudrate != 9600:
            ser.baudrate = 9600

    # 6) Verify post-boot firmware version at 9600 8N1
    print(f"Waiting {post_boot_wait_s:.1f} s for DSP reboot, then probing 0x0014 at 9600 bps...")
    if post_boot_wait_s > 0:
        time.sleep(post_boot_wait_s)
    probe_t0 = time.monotonic()
    post_fw = None
    while time.monotonic() - probe_t0 < POST_PROBE_TIMEOUT_S:
        val = read_reg_9600(ser, slave, REG_FW_VERSION, timeout_s=0.8)
        if val is not None and val != 0:
            post_fw = val
            break
        time.sleep(0.5)

    if post_fw is None:
        raise RuntimeError(
            "DSP did not answer 0x0014 within 15 s after EOT. "
            "Check the inverter LCD; if blank, power-cycle and recover with --mode boot."
        )

    print(f"SUCCESS: DSP booted cleanly! Post-flash FW version (0x0014): {post_fw} (0x{post_fw:04X})")
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="Direct USB-RS485 XMODEM-1K DSP flasher for SRNE HF4850S80-H (TMS320F28069)"
    )
    ap.add_argument("--port", required=True, help="Serial port (e.g. /dev/ttyUSB0, /dev/cu.usbserial-*, COM3)")
    ap.add_argument("--image", required=True, help="Path to validated 224 KiB (229,376 B) DSP .bin image")
    ap.add_argument("--slave", type=int, default=1, help="Modbus slave address (default: 1)")
    ap.add_argument(
        "--baud",
        type=int,
        default=9600,
        choices=sorted(BAUD_CODES.keys()),
        help="XMODEM transfer baud rate (default: 9600, the only hardware-verified rate; "
        "19200/38400 are experimental and 38400 fails through the comms-port optocouplers)",
    )
    ap.add_argument(
        "--mode",
        choices=("app", "boot"),
        default="app",
        help="`app` = normal update from running firmware; `boot` = recovery polling for Sector A",
    )
    ap.add_argument(
        "--confirm",
        default="",
        help="Required safety confirmation string: pass `--confirm FLASH_DSP` to perform actual flashing",
    )
    ap.add_argument(
        "--dry-run",
        action="store_true",
        help="Validate image and run live preflight/interlock checks without sending 0x0438",
    )
    ap.add_argument(
        "--force-live",
        action="store_true",
        help="Override zero-load/zero-charge safety interlock (DANGEROUS — not recommended)",
    )
    args = ap.parse_args(argv)

    if not args.dry_run and args.confirm != "FLASH_DSP":
        ap.error("Refusing to flash without `--confirm FLASH_DSP` (or use `--dry-run` for preflight).")

    img_path = pathlib.Path(args.image).expanduser()
    if not img_path.is_file():
        ap.error(f"Image file not found: {img_path}")
    image = img_path.read_bytes()

    # Validate image structurally before touching the serial port
    try:
        validate_dsp_image(image)
    except ValueError as exc:
        print(f"ERROR: Invalid DSP image: {exc}", file=sys.stderr)
        return 2

    try:
        with open_serial(args.port, 9600) as ser:
            return flash_dsp_image(
                ser=ser,
                image=image,
                slave=args.slave,
                baud=args.baud,
                mode=args.mode,
                force_live=args.force_live,
                dry_run=args.dry_run,
            )
    except KeyboardInterrupt:
        print("\nAborted by user.", file=sys.stderr)
        return 130
    except RuntimeError as exc:
        print(f"\nERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
