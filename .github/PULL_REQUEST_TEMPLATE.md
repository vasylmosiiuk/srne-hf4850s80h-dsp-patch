## Summary

<!-- What does this change and why? Link related issues (e.g. "Fixes #12"). -->

## Hardware testing

<!-- Model, 0xE116 value, firmware version, and what was verified on a live unit. Write "Not hardware-tested" if applicable. -->

## Checklist

- [ ] `make test test-asan check-py lint check-hygiene` passes locally (plus `make check-c28x` if `src/` or the patcher changed)
- [ ] No firmware binaries, vendor documents, dumps, keys, or personal data are included
- [ ] Code, comments, and docs are in English
- [ ] Power-stage nodes (`CLA1`, `ePWM1..6`, `ADCINT1`, `GPIO8`, `.ramfuncs`, PIE vectors, Sector A) are untouched
- [ ] Any new or changed hook site is asserted in `tools/patch_v617.py` (original words + post-patch diff)
- [ ] C28x code stays integer-only (zero FPU instructions) and fits the Flash cave / `.bss` budget
- [ ] Documentation updated (README / `docs/` / `AGENTS.md`) where behavior changed
