#!/usr/bin/env python3
"""Unit tests for the base-image-independent checks in tools/patch_v617.py.

These run without the TI C2000 CGT; the real compile is exercised by
`make check-c28x` (CI job `c28x-build`).
"""

from __future__ import annotations

import pathlib
import sys
import unittest

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tools"))

import patch_v617 as patcher  # noqa: E402

MAP_OK = "BMS_RAM               0000e800   00000200  00000140  000000c0  RWIX"


def linked_words() -> dict[int, int]:
    """Minimal synthetic link result: 10 LB trampolines plus some cave code."""
    words = {addr: patcher.LB_OPCODE for addr in patcher.TRAMPOLINES}
    words.update({patcher.CAVE_START + 0x100 + i: 0x1234 for i in range(16)})
    return words


class VerifyBuildOnlyTests(unittest.TestCase):
    def test_valid_build_passes(self) -> None:
        stats = patcher.verify_build_only(linked_words(), MAP_OK)
        self.assertEqual(stats["cave_min"], patcher.CAVE_START)
        self.assertEqual(stats["ram_words"], 0x140)
        self.assertEqual(len(stats["patch_sha256"]), 64)

    def test_missing_trampoline_fails(self) -> None:
        words = linked_words()
        words[patcher.CAVE_START + 4] = 0x0000
        with self.assertRaises(SystemExit):
            patcher.verify_build_only(words, MAP_OK)

    def test_word_outside_cave_fails(self) -> None:
        words = linked_words()
        words[patcher.CAVE_LIMIT] = 0x0000
        with self.assertRaises(SystemExit):
            patcher.verify_build_only(words, MAP_OK)

    def test_ram_budget_overflow_fails(self) -> None:
        with self.assertRaises(SystemExit):
            patcher.verify_build_only(
                linked_words(), "BMS_RAM  0000e800  00000200  00000201  00000000  RWIX"
            )

    def test_missing_ram_section_fails(self) -> None:
        with self.assertRaises(SystemExit):
            patcher.verify_build_only(linked_words(), "no memory map here")

    def test_every_hook_target_is_a_trampoline(self) -> None:
        targets = {
            ((new[0] & 0x3F) << 16) | new[1]
            for _addr, _orig, new, _desc in patcher.HOOKS
            if len(new) >= 2 and new[0] in (0x767E, 0x8F3E)
        }
        self.assertEqual(targets, set(patcher.TRAMPOLINES))

    def test_patch_digest_is_order_independent(self) -> None:
        words = linked_words()
        reversed_words = dict(reversed(list(words.items())))
        self.assertEqual(
            patcher.patch_words_sha256(words), patcher.patch_words_sha256(reversed_words)
        )


if __name__ == "__main__":
    unittest.main()
