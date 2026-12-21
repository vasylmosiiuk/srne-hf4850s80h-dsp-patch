# Security & Safety Policy

This project modifies firmware of **high-voltage power equipment** connected to batteries, PV arrays, and the grid. In this repository, a "vulnerability" includes any defect that could **damage hardware or batteries, or create an electrical or fire hazard**, not only classic software security issues.

## Supported Versions

| Version | Target firmware | Supported |
|---|---|:---:|
| `v1.0.x` (latest release) | SRNE `V6.17` (`56KW`, non-mixload) | Yes |
| `main` branch | SRNE `V6.17` | Best effort |
| Older commits / forks / ports to other firmware versions | — | No |

## What to Report Privately

Please report privately (not in a public issue) anything that could cause unsafe behavior, for example:

- Wrong charge limits applied from BMS data (`CVL` / `CCL` too high, wrong `unit_12v` scaling, failsafe not restoring settings after a BMS timeout).
- A path where the patch could touch power-stage code or data (`CLA1`, `ePWM1..6`, `ADCINT1`, `GPIO8`, PIE vectors, `.ramfuncs`, Sector A bootloader).
- Bypasses of `tools/srne_flash.py` safety checks (zero-load / zero-charge interlock, image size/footer validation, `--confirm` gate) or of `tools/patch_v617.py` verification (base SHA-256, original-word assertions, cave bounds, zero-FPU check).
- Relay or fan logic that can disable thermal protection or factory fault detection (e.g. Fault 21).
- Malicious or unsafe content contributed to the repository (scripts, CI workflows).

Ordinary bugs, documentation errors, and hardware compatibility results belong in public [Issues](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/issues/new/choose).

## How to Report

Use GitHub **private vulnerability reporting**:

1. Open the repository's **Security** tab.
2. Click **Report a vulnerability** (direct link: [new security advisory](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/security/advisories/new)).
3. Include the affected release/commit, inverter model, `0xE116` value, firmware version, steps to reproduce, and observed behavior. **Do not attach firmware binaries**; share SHA-256 hashes instead.

## What to Expect

This is a volunteer project maintained on a best-effort basis:

- Acknowledgement of your report, typically within **7 days**.
- An assessment and, where confirmed, a fix or documented mitigation, coordinated with you before public disclosure.
- Credit in the release notes and advisory, unless you prefer to remain anonymous.

## If Your Inverter Is Behaving Unsafely Right Now

1. Disconnect AC loads and PV, and shut the inverter down safely.
2. Restore your **stock `V6.17` backup** using the recovery procedure in [README → Recovery If Flashing Is Interrupted](README.md#recovery-if-flashing-is-interrupted).
3. Then report the issue as described above.
