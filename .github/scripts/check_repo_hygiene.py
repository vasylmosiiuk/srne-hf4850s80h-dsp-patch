#!/usr/bin/env python3
"""Repository hygiene guard for the public SRNE DSP patch repository.

Fails (exit 1) if any git-tracked file contains:
  - vendor firmware images, dumps, archives, Ghidra databases, or key material;
  - binary files outside the approved image asset folder;
  - Cyrillic text (all code and documentation must be English-only);
  - personal home-directory paths;
  - email addresses (contributors are reached through GitHub, not email).

Run locally with `make check-hygiene` before committing.
"""

from __future__ import annotations

import pathlib
import re
import subprocess
import sys

REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
SELF = pathlib.Path(__file__).resolve().relative_to(REPO_ROOT).as_posix()

FORBIDDEN_SUFFIXES = {
    # Firmware images, dumps & compiler outputs
    ".bin", ".hex", ".out", ".obj", ".o", ".elf", ".map", ".dis", ".srec", ".s19",
    # Vendor documents & archives
    ".pdf", ".zip", ".7z", ".rar", ".tar", ".gz", ".tgz", ".xz",
    # Ghidra project/database files
    ".gzf", ".gpr", ".rep",
    # Keys, certificates & secrets
    ".pem", ".key", ".p12", ".pfx", ".der", ".crt", ".jks", ".env",
}
ALLOWED_BINARY_DIR = "docs/assets/"
ALLOWED_BINARY_SUFFIXES = {".jpg", ".jpeg", ".png", ".gif", ".webp", ".svg"}

CYRILLIC_RE = re.compile("[Ѐ-ӿԀ-ԯ]")
HOME_PATH_RE = re.compile(r"(/" r"Users/[A-Za-z0-9._-]+|/" r"home/[A-Za-z0-9._-]+|[A-Za-z]:\\" r"Users\\)")
EMAIL_RE = re.compile(r"[A-Za-z0-9._%+-]+" "@" r"[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,}")


def tracked_files() -> list[str]:
    out = subprocess.run(
        ["git", "ls-files", "-z"], cwd=REPO_ROOT, check=True, capture_output=True
    ).stdout
    return [p for p in out.decode("utf-8").split("\0") if p]


def is_binary(data: bytes) -> bool:
    if b"\0" in data[:8192]:
        return True
    try:
        data.decode("utf-8")
    except UnicodeDecodeError:
        return True
    return False


def main() -> int:
    errors: list[str] = []
    files = tracked_files()

    for rel in files:
        path = REPO_ROOT / rel
        if not path.is_file():
            continue
        suffix = path.suffix.lower()
        if suffix in FORBIDDEN_SUFFIXES or path.name.lower().startswith(".env"):
            errors.append(f"{rel}: forbidden file type '{suffix or path.name}'")
            continue

        data = path.read_bytes()
        if is_binary(data):
            if not (rel.startswith(ALLOWED_BINARY_DIR) and suffix in ALLOWED_BINARY_SUFFIXES):
                errors.append(f"{rel}: binary file outside {ALLOWED_BINARY_DIR} image assets")
            continue

        if rel == SELF:
            continue
        for lineno, line in enumerate(data.decode("utf-8").splitlines(), start=1):
            if CYRILLIC_RE.search(line):
                errors.append(f"{rel}:{lineno}: Cyrillic text (repository must be English-only)")
            if HOME_PATH_RE.search(line):
                errors.append(f"{rel}:{lineno}: personal home-directory path")
            if EMAIL_RE.search(line):
                errors.append(f"{rel}:{lineno}: email address")

    if errors:
        print("Repository hygiene check FAILED:")
        for err in errors:
            print(f"  - {err}")
        return 1
    print(f"Repository hygiene check passed ({len(files)} tracked files).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
