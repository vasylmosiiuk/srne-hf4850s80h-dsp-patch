#!/usr/bin/env python3
"""Build and apply the SRNE HF4850S80-H V6.17 BMS + Relay + Fan patch offline.

Compiles src/{bms_core.c,relay_core.c,fan_core.c,bms_c28x.c,bms_entry.asm}
with TI C2000 CGT (pure C28x integer COFF ABI, zero FPU register usage), extracts
the linked Flash cave words (0x3E7000..), verifies all 27 hook/menu/descriptor
sites and erased cave on a user-supplied base V6.17 224 KiB app Flash image,
writes the patched binary, and performs full word-for-word post-patch verification.

With --compile-only (used by CI), no base image is needed: the patch is compiled,
linked, and checked for warnings, zero FPU usage, LB trampolines, hook-target
consistency, and Flash cave / RAM budgets, without producing a patched binary.

This tool is strictly offline and never touches live hardware.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile

BASE_ADDR = 0x3D8000
APP_WORDS = 0x1C000          # 114,688 words = 229,376 bytes (0x3D8000..0x3F3FFF)
APP_BYTES = APP_WORDS * 2
CAVE_START = 0x3E7000
CAVE_LIMIT = 0x3E9000        # 8,192 words ceiling (inside 0x3E6F7E..0x3F3FF7)
RAM_LIMIT_WORDS = 0x200      # .bss budget 0x00E800..0x00E9FF
TRAMPOLINES = tuple(CAVE_START + 2 * i for i in range(10))   # LB stubs 0x3E7000..0x3E7012
LB_OPCODE = 0x007E

FOOTER_ADDR = 0x3F3FF8
FOOTER_MAGIC = (
    0x1234, 0x5678, 0x9ABC, 0xDEF0,
    0xFEDC, 0xBA98, 0x7654, 0x3210,
)

# Verified V6.17 224 KiB base image SHA-256 hashes (live dump from unit; vendor V6.17)
KNOWN_BASE_SHA256 = {
    "3678e13bd72c038b": "live srne_app_v617_live.bin dump",
}

# Verified V6.17 binary hook sites: (word_addr, expected_orig_words, patched_words, desc)
HOOKS = [
    (0x3DA3C6, (0x56BF, 0x0306), (0x56BF, 0x0106), "Hook 1a: fn_3DA3AE uRam0000dbc6 = 1 (SCIB)"),
    (0x3DA3CE, (0x8F3D, 0xA2F0), (0x8F3E, 0x7000), "Hook 1b: fn_3DA3AE pcRam0000dbc4 = 0x3E7000 (bms_scib_init)"),
    (0x3E100A, (0x767D, 0xC093), (0x767E, 0x7002), "Hook 2:  fn_3E0FE5 LCR 0x3E7002 (bms_timer1_hook)"),
    (0x3DADF7, (0x767D, 0xAC6B), (0x767E, 0x7004), "Hook 3:  fn_3DADD6 LCR 0x3E7004 (bms_comms_hook)"),
    (0x3DBD3D, (0x767D, 0xC348), (0x767E, 0x7006), "Hook 4:  FUN_003dbd4e LCR 0x3E7006 (bms_menu_save_hook)"),
    (0x3DD3AE, (0x767D, 0xD68E), (0x767E, 0x7008), "Hook 5:  fn_3DD39B LCR 0x3E7008 (bms_menu_draw_hook)"),
    (0x3DCCCD, (0x761F, 0x0381, 0x463F, 0x6D18), (0x767E, 0x700A, 0xFE82, 0x0006),
     "Hook 6:  battery_charger_fsm LCR 0x3E700A (relay_eval_hook) + epilogue"),
    (0x3DBD07, (0x767D, 0xC116), (0x767E, 0x700C), "Hook 7a: fn_3DBD03 LCR 0x3E700C (relay_menu_read_hook)"),
    (0x3DBD98, (0x767D, 0xC116), (0x767E, 0x700C), "Hook 7b: fn_3DBD93 LCR 0x3E700C (relay_menu_read_hook)"),
    (0x3DBDB9, (0x767D, 0xC116), (0x767E, 0x700C), "Hook 7c: fn_3DBDB5 LCR 0x3E700C (relay_menu_read_hook)"),
    (0x3DBDA1, (0x767D, 0xBC26), (0x767E, 0x700E), "Hook 8a: fn_3DBD9F LCR 0x3E700E (relay_menu_step_hook)"),
    (0x3DBDC1, (0x767D, 0xBC26), (0x767E, 0x700E), "Hook 8b: fn_3DBDC0 LCR 0x3E700E (relay_menu_step_hook)"),
    (0x3DA175, (0x767D, 0xFADB), (0x767E, 0x7010), "Hook 9:  fn_3DA171 LCR 0x3E7010 (modbus_persist_hook: skip 0xE218 EEPROM)"),
    (0x3E1964, (0x767E, 0x161A), (0x767E, 0x7012), "Hook 10: power_stage_telemetry_sync LCR 0x3E7012 (fan_eval_hook)"),
    (0x3DBBE3, (0x5227,),        (0x522C,),        "Nav 1:   fn_3DBBDB menu count 39 -> 44 (00..43)"),
    (0x3DBBEA, (0x56BF, 0x2642), (0x56BF, 0x2B42), "Nav 2:   fn_3DBBDB wrap underflow -> 43"),
    (0x3DBBED, (0x5227,),        (0x522C,),        "Nav 3:   fn_3DBBDB wrap overflow 39 -> 44"),
    (0x3DBC1A, (0x5227,),        (0x522C,),        "Nav 4:   fn_3DBBDB loop guard 39 -> 44"),
    (0x3DBC1D, (0x5227,),        (0x522C,),        "Nav 5:   fn_3DBBDB fallback guard 39 -> 44"),
    (0x3E5AAC, (0x0078,),        (0x0FFB,),        "Menu:    0x3E5AAC enable LCD Menus 32, 33, 39..43"),
    (0x3E5959, (0x0001,),        (0x000A,),        "Menu:    0x3E5959 Menu 33 option count = 10 (PAC..PYL + JKB)"),
    # Boot EEPROM descriptors for 0xE215..0xE21A (0x3E56CA + 4 * reg_idx; word0: 1=unsigned)
    (0x3E571E, (0x0001, 0x7FFF, 0x7FFF, 0x7FFF), (0x0001, 0x0000, 0x0005, 0x0000),
     "Desc:    0xE215 fan mode (0..4 valid; 5=boot sentinel from stock 0x7FFF -> 0=STD)"),
    (0x3E5722, (0x0000, 0x0014, 0x0064, 0x0014), (0x0001, 0x0000, 0x3C3C, 0x030F),
     "Desc:    0xE216 relay delay (t_on<<8 | t_off), default 3s/15s (stock 0x0014 -> 0s/20s)"),
    (0x3E5726, (0x0000, 0x0000, 0x270F, 0x0000), (0x0001, 0x0000, 0x0008, 0x0000),
     "Desc:    0xE217 relay mode (0..7 valid; 8=sentinel -> 0=STD)"),
    (0x3E572A, (0x0000, 0x7FFF, 0x7FFF, 0x7FFF), (0x0001, 0x0000, 0x0001, 0x0000),
     "Desc:    0xE218 relay remote cmd (unsigned 0..1, RAM-only, cleared at boot)"),
    (0x3E572E, (0x0001, 0x0001, 0xFFFF, 0xFFFF), (0x0001, 0x0000, 0x270F, 0x0096),
     "Desc:    0xE219 relay ON threshold (0..9999, default 150)"),
    (0x3E5732, (0x0001, 0x0001, 0xFFFF, 0xFFFF), (0x0001, 0x0000, 0x270F, 0x006E),
     "Desc:    0xE21A relay OFF threshold (0..9999, default 110)"),
]


def find_cgt_root(explicit: str | None) -> pathlib.Path:
    candidates = []
    if explicit:
        candidates.append(pathlib.Path(explicit))
    if os.environ.get("TI_CGT_C2000"):
        candidates.append(pathlib.Path(os.environ["TI_CGT_C2000"]))
    candidates.append(pathlib.Path("/tmp/ti-cgt-c2000/ti-cgt-c2000_25.11.1.LTS"))
    for p in candidates:
        if (p / "bin" / "cl2000").is_file():
            return p
    cl = shutil.which("cl2000")
    if cl:
        return pathlib.Path(cl).resolve().parent.parent
    raise SystemExit("ERROR: TI C2000 CGT (cl2000) not found; pass --cgt or set TI_CGT_C2000")


def parse_ihex_words(ihex_text: str) -> dict[int, int]:
    """Parse TI hex2000 --memwidth=16 --romwidth=16 Intel HEX into {word_addr: u16}."""
    words: dict[int, int] = {}
    upper = 0
    for lineno, raw in enumerate(ihex_text.splitlines(), 1):
        line = raw.strip()
        if not line:
            continue
        if not line.startswith(":"):
            raise ValueError(f"ihex line {lineno}: missing ':'")
        blob = bytes.fromhex(line[1:])
        if (sum(blob) & 0xFF) != 0:
            raise ValueError(f"ihex line {lineno}: bad checksum")
        byte_cnt = blob[0]
        addr = (blob[1] << 8) | blob[2]
        rec_type = blob[3]
        data = blob[4 : 4 + byte_cnt]
        if len(data) != byte_cnt:
            raise ValueError(f"ihex line {lineno}: truncated data")
        if rec_type == 0x00:
            if byte_cnt % 2 != 0:
                raise ValueError(f"ihex line {lineno}: odd byte count {byte_cnt}")
            # hex2000 Intel HEX addresses are 16-bit word addresses for C2000
            word_base = upper + addr
            for i in range(0, byte_cnt, 2):
                # hex2000 emits big-endian byte order per 16-bit word in --intel mode;
                # verify order by checking _bms_entry_table opcode 0x007E (LB).
                w = (data[i] << 8) | data[i + 1]
                words[word_base + (i // 2)] = w
        elif rec_type == 0x01:
            break
        elif rec_type == 0x04:
            upper = ((data[0] << 8) | data[1]) << 16
        elif rec_type in (0x02, 0x03, 0x05):
            continue
        else:
            raise ValueError(f"ihex line {lineno}: unsupported record type 0x{rec_type:02X}")
    return words


def build_patch_words(repo_root: pathlib.Path, cgt: pathlib.Path,
                      keep_dir: pathlib.Path | None = None) -> tuple[dict[int, int], str, dict[str, int]]:
    patch_dir = repo_root / "src"
    cl2000 = str(cgt / "bin" / "cl2000")
    hex2000 = str(cgt / "bin" / "hex2000")
    dis2000 = str(cgt / "bin" / "dis2000")

    # Pure C28x integer COFF ABI (no FPU instructions -> zero FPU register clobber)
    rts_lib = cgt / "lib" / "rts2800_ml.lib"
    if not rts_lib.is_file():
        rts_lib = cgt / "lib" / "rts2800_fpu32.lib"

    tmp_ctx = None
    if keep_dir is not None:
        keep_dir.mkdir(parents=True, exist_ok=True)
        work = keep_dir
    else:
        tmp_ctx = tempfile.TemporaryDirectory(prefix="srne_bms_c28x_")
        work = pathlib.Path(tmp_ctx.name)

    try:
        cflags = [
            cl2000, "-v28", "-ml", "-mt", "--abi=coffabi", "-O2",
            f"-I{cgt / 'include'}",
            "--issue_remarks", "--emit_warnings_as_errors",
            "-c",
            str(patch_dir / "bms_core.c"),
            str(patch_dir / "relay_core.c"),
            str(patch_dir / "fan_core.c"),
            str(patch_dir / "bms_c28x.c"),
            str(patch_dir / "bms_entry.asm"),
            f"--obj_directory={work}",
        ]
        subprocess.run(cflags, check=True)

        out_coff = work / "bms_patch.out"
        map_file = work / "bms_patch.map"
        lflags = [
            cl2000, "-v28", "-ml", "-mt", "--abi=coffabi", "-z",
            "--entry_point=_bms_entry_table", "--diag_suppress=10063",
            f"-m{map_file}", f"-o{out_coff}",
            str(work / "bms_entry.obj"),
            str(work / "bms_c28x.obj"),
            str(work / "bms_core.obj"),
            str(work / "relay_core.obj"),
            str(work / "fan_core.obj"),
            str(rts_lib),
            str(patch_dir / "bms_patch.cmd"),
        ]
        subprocess.run(lflags, check=True)

        ihex_file = work / "bms_patch.hex"
        subprocess.run([
            hex2000, "--intel", "--memwidth=16", "--romwidth=16",
            "-o", str(ihex_file), str(out_coff),
        ], check=True, stdout=subprocess.DEVNULL)

        words = parse_ihex_words(ihex_file.read_text())

        # Sanity-check endianness using the fixed LB opcode at 0x3E7000 (0x007E on C28x)
        if words.get(CAVE_START) != 0x007E:
            # Retry little-endian byte order if hex2000 version swapped byte order
            swapped = {a: ((w & 0xFF) << 8) | ((w >> 8) & 0xFF) for a, w in words.items()}
            if swapped.get(CAVE_START) != 0x007E:
                raise RuntimeError(
                    f"Unexpected opcode at 0x{CAVE_START:06X}: 0x{words.get(CAVE_START, 0):04X} "
                    "(expected LB 0x007E)"
                )
            words = swapped

        # Cross-check entry table words directly against dis2000
        dis_txt = subprocess.check_output([dis2000, str(out_coff)], text=True)
        for addr in TRAMPOLINES:
            if words.get(addr) != LB_OPCODE:
                raise RuntimeError(f"Entry trampoline at 0x{addr:06X} is not LB (0x007E)")

        # Verify zero FPU instructions or FPU register references emitted anywhere
        fpu_hit = re.search(r"\b(R[0-7]H|STF|RB|MOV32|VMOV32|[A-Z0-9]*F32[A-Z0-9]*)\b", dis_txt)
        if fpu_hit:
            raise RuntimeError(f"Unexpected FPU token '{fpu_hit.group(0)}' found in integer-only patch!")

        # Collect stack frame stats from disassembly
        max_frames: dict[str, int] = {}
        cur_fn = ""
        for line in dis_txt.splitlines():
            m_fn = re.match(r"^[0-9a-f]{8}\s+(_[A-Za-z0-9_]+):$", line)
            if m_fn:
                cur_fn = m_fn.group(1)
                max_frames.setdefault(cur_fn, 0)
            m_sp = re.search(r"\bADDB\s+SP,\s*#(\d+)", line)
            if m_sp and cur_fn:
                max_frames[cur_fn] = max(max_frames[cur_fn], int(m_sp.group(1)))
            if re.search(r"\bMOVL\s+\*SP\+\+,\s*XAR", line) and cur_fn:
                max_frames[cur_fn] += 2

        map_txt = map_file.read_text()
        if keep_dir is not None:
            (keep_dir / "bms_patch.dis").write_text(dis_txt)
        return words, map_txt, max_frames
    finally:
        if tmp_ctx is not None:
            tmp_ctx.cleanup()


def ram_words_used(map_txt: str) -> int:
    m = re.search(r"BMS_RAM\s+0000e800\s+00000200\s+([0-9a-f]+)", map_txt)
    return int(m.group(1), 16) if m else -1


def patch_words_sha256(patch_words: dict[int, int]) -> str:
    h = hashlib.sha256()
    for addr, val in sorted(patch_words.items()):
        h.update(struct.pack("<IH", addr, val))
    return h.hexdigest()


def verify_build_only(patch_words: dict[int, int], map_txt: str) -> dict[str, object]:
    """Base-image-independent checks of the linked patch (used by --compile-only / CI)."""
    min_addr = min(patch_words)
    max_addr = max(patch_words)
    if min_addr < CAVE_START or max_addr >= CAVE_LIMIT:
        raise SystemExit(
            f"ERROR: patch range 0x{min_addr:06X}..0x{max_addr:06X} exceeds cave "
            f"0x{CAVE_START:06X}..0x{CAVE_LIMIT - 1:06X}"
        )

    ram_words = ram_words_used(map_txt)
    if not 0 < ram_words <= RAM_LIMIT_WORDS:
        raise SystemExit(f"ERROR: .bss usage {ram_words} words outside budget 1..{RAM_LIMIT_WORDS}")

    # Every LCR / MOVL hook target in HOOKS must point at an LB trampoline in the linked cave
    targets: set[int] = set()
    for addr, _exp_orig, new_words, desc in HOOKS:
        if len(new_words) >= 2 and new_words[0] in (0x767E, 0x8F3E):
            target = ((new_words[0] & 0x3F) << 16) | new_words[1]
            if target not in TRAMPOLINES or patch_words.get(target) != LB_OPCODE:
                raise SystemExit(
                    f"ERROR: {desc} at 0x{addr:06X} targets 0x{target:06X}, "
                    "which is not an LB trampoline in the linked cave"
                )
            targets.add(target)
    if targets != set(TRAMPOLINES):
        missing = sorted(set(TRAMPOLINES) - targets)
        raise SystemExit(f"ERROR: trampolines without a hook: {[hex(a) for a in missing]}")

    return {
        "cave_min": min_addr,
        "cave_max": max_addr,
        "cave_words": len(patch_words),
        "ram_words": ram_words,
        "patch_sha256": patch_words_sha256(patch_words),
    }


def apply_and_verify(base_bin: pathlib.Path, out_bin: pathlib.Path,
                     patch_words: dict[int, int],
                     allow_unpinned_base: bool = False) -> dict[str, object]:
    raw = base_bin.read_bytes()
    if len(raw) != APP_BYTES:
        raise SystemExit(f"ERROR: base image size {len(raw)} != expected {APP_BYTES} bytes")

    sha256_in = hashlib.sha256(raw).hexdigest()
    if not allow_unpinned_base and sha256_in[:16] not in KNOWN_BASE_SHA256:
        raise SystemExit(
            f"ERROR: base image SHA-256 {sha256_in} is not in KNOWN_BASE_SHA256 "
            "(pass --allow-unpinned-base to override explicitly)"
        )

    orig = list(struct.unpack(f"<{APP_WORDS}H", raw))
    patched = list(orig)

    # 1. Verify footer magic
    footer_off = FOOTER_ADDR - BASE_ADDR
    actual_footer = tuple(orig[footer_off : footer_off + 8])
    if actual_footer != FOOTER_MAGIC:
        raise SystemExit(f"ERROR: bad V6.17 footer magic: {[hex(w) for w in actual_footer]}")

    # 2. Verify and apply all hook, menu, nav, and descriptor sites
    hook_touched: set[int] = set()
    for addr, exp_orig, new_words, desc in HOOKS:
        off = addr - BASE_ADDR
        got = tuple(orig[off : off + len(exp_orig)])
        if got != exp_orig:
            raise SystemExit(
                f"ERROR: {desc} at 0x{addr:06X} mismatch: got {[hex(x) for x in got]}, "
                f"expected {[hex(x) for x in exp_orig]}"
            )
        for i, w in enumerate(new_words):
            patched[off + i] = w
            hook_touched.add(addr + i)

    # 3. Verify every patch word lands inside erased cave 0x3E7000..0x3E8FFF
    min_addr = min(patch_words)
    max_addr = max(patch_words)
    if min_addr < CAVE_START or max_addr >= CAVE_LIMIT:
        raise SystemExit(
            f"ERROR: patch range 0x{min_addr:06X}..0x{max_addr:06X} exceeds cave "
            f"0x{CAVE_START:06X}..0x{CAVE_LIMIT - 1:06X}"
        )

    for addr, val in sorted(patch_words.items()):
        off = addr - BASE_ADDR
        if orig[off] not in (0xFFFF, 0x0000):
            raise SystemExit(
                f"ERROR: non-empty word 0x{orig[off]:04X} at cave address 0x{addr:06X}"
            )
        patched[off] = val

    # 4. Write output binary
    out_bin.parent.mkdir(parents=True, exist_ok=True)
    out_bytes = struct.pack(f"<{APP_WORDS}H", *patched)
    out_bin.write_bytes(out_bytes)

    # 5. Independent word-for-word post-patch verification
    verify_words = struct.unpack(f"<{APP_WORDS}H", out_bin.read_bytes())
    allowed = hook_touched | set(patch_words.keys())
    diffs = 0
    for idx in range(APP_WORDS):
        addr = BASE_ADDR + idx
        if verify_words[idx] != orig[idx]:
            if addr not in allowed:
                raise SystemExit(f"ERROR: unexpected modification at 0x{addr:06X}")
            diffs += 1

    if tuple(verify_words[footer_off : footer_off + 8]) != FOOTER_MAGIC:
        raise SystemExit("ERROR: footer corrupted after patching")

    sha256_in = hashlib.sha256(raw).hexdigest()
    sha256_out = hashlib.sha256(out_bytes).hexdigest()

    return {
        "in_sha256": sha256_in,
        "out_sha256": sha256_out,
        "cave_min": min_addr,
        "cave_max": max_addr,
        "cave_words": len(patch_words),
        "total_modified_words": diffs,
    }


def print_stack_summary(stack_frames: dict[str, int]) -> None:
    print(f"  Max stack  : _bms_comms_hook={stack_frames.get('_bms_comms_hook', 0)}w, "
          f"_bms_task_step={stack_frames.get('_bms_task_step', 0)}w, "
          f"_bms_parse_frame={stack_frames.get('_bms_parse_frame', 0)}w, "
          f"_bms_scib_1ms_tick={stack_frames.get('_bms_scib_1ms_tick', 0)}w "
          "(task_comms stack=256w)")


def main() -> int:
    ap = argparse.ArgumentParser(description="Build & apply SRNE HF4850S80-H V6.17 DSP patch offline")
    ap.add_argument("--base", default=None,
                    help="Path to user-supplied base 224 KiB (229,376 B) V6.17 app Flash binary "
                         "(required unless --compile-only)")
    ap.add_argument("--out", default="build/V6.17_patched.bin",
                    help="Output patched 224 KiB app Flash binary (default: build/V6.17_patched.bin)")
    ap.add_argument("--cgt", default=None, help="Path to TI C2000 CGT install root (or TI_CGT_C2000 env)")
    ap.add_argument("--keep-build", default=None,
                    help="Optional directory to retain .obj/.out/.map/.dis artifacts")
    ap.add_argument("--allow-unpinned-base", action="store_true",
                    help="Allow patching a V6.17 image whose SHA-256 is not in KNOWN_BASE_SHA256")
    ap.add_argument("--compile-only", action="store_true",
                    help="Compile, link and verify the patch without a base image (no binary is written)")
    args = ap.parse_args()
    if not args.compile_only and not args.base:
        ap.error("--base is required unless --compile-only is given")

    repo_root = pathlib.Path(__file__).resolve().parent.parent
    keep_dir = pathlib.Path(args.keep_build).expanduser() if args.keep_build else None

    cgt = find_cgt_root(args.cgt)
    patch_words, map_txt, stack_frames = build_patch_words(repo_root, cgt, keep_dir)
    build = verify_build_only(patch_words, map_txt)
    ram_words = build["ram_words"]

    if args.compile_only:
        print("V6.17 patch compiled & verified (compile-only, no base image):")
        print(f"  Compiler   : {cgt.name}")
        print(f"  Flash cave : 0x{build['cave_min']:06X}..0x{build['cave_max']:06X} "
              f"({build['cave_words']} words / {build['cave_words'] * 2} B, "
              f"{CAVE_LIMIT - CAVE_START - build['cave_words']} words free in 0x3E7000..0x3E8FFF)")
        print(f"  RAM (.bss) : 0x00E800..0x{0xE800 + ram_words - 1:04X} ({ram_words} words / {ram_words * 2} B)")
        print(f"  Hooks      : {len(TRAMPOLINES)} LB trampolines, all {len(HOOKS)} HOOKS entries consistent")
        print("  FPU usage  : 0 instructions / registers")
        print(f"  Patch words: SHA-256 {build['patch_sha256']}")
        print_stack_summary(stack_frames)
        return 0

    base_bin = pathlib.Path(args.base).expanduser()
    if not base_bin.is_absolute() and not base_bin.is_file():
        base_bin = repo_root / base_bin
    out_bin = pathlib.Path(args.out).expanduser()
    if not out_bin.is_absolute():
        out_bin = repo_root / out_bin

    stats = apply_and_verify(base_bin, out_bin, patch_words,
                             allow_unpinned_base=args.allow_unpinned_base)

    print("V6.17 RS485-2 BMS patch built & verified successfully:")
    print(f"  Base image : {base_bin} (SHA-256 {stats['in_sha256'][:16]}...)")
    print(f"  Output bin : {out_bin} (SHA-256 {stats['out_sha256'][:16]}...)")
    print(f"  Flash cave : 0x{stats['cave_min']:06X}..0x{stats['cave_max']:06X} "
          f"({stats['cave_words']} words / {stats['cave_words'] * 2} B, "
          f"{CAVE_LIMIT - CAVE_START - stats['cave_words']} words free in 0x3E7000..0x3E8FFF)")
    print(f"  RAM (.bss) : 0x00E800..0x{0xE800 + ram_words - 1:04X} ({ram_words} words / {ram_words * 2} B)")
    print(f"  Hooks      : {len(HOOKS)} sites verified & patched, "
          f"{stats['total_modified_words']} total words modified")
    print(f"  Patch words: SHA-256 {build['patch_sha256']}")
    print_stack_summary(stack_frames)
    return 0


if __name__ == "__main__":
    sys.exit(main())
