# Contributing

Thanks for your interest in improving the SRNE HF4850S80-H DSP patch! Contributions of all kinds are welcome: hardware test reports, bug fixes, documentation, protocol support, and ports to other firmware versions or ODM models.

By participating, you agree to follow the [Code of Conduct](CODE_OF_CONDUCT.md).

## Ways to Contribute

| You want to... | Where |
|---|---|
| Ask a question or discuss an idea | [Discussions](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/discussions) |
| Share results from a real inverter (any model, success or failure) | [Hardware report](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/issues/new?template=hardware_report.yml) |
| Report a bug in tools, sources, or docs | [Bug report](https://github.com/vasylmosiiuk/srne-hf4850s80h-dsp-patch/issues/new?template=bug_report.yml) |
| Report something that could damage hardware or bypass safety checks | **Privately**, see [SECURITY.md](SECURITY.md) |
| Change code or documentation | Pull request (see below) |

Hardware reports from models other than the 48 V **HF4850S80-H** (for example `HF2430S80-H` 24 V or ODM rebrands) are especially valuable, because only the 48 V model has been verified on hardware so far.

## Ground Rules

These rules keep the repository legally publishable and the patch safe. Pull requests that break them cannot be merged.

1. **No vendor binaries or documents.** Never commit SRNE firmware images, Flash dumps, patched `.bin`/`.hex` files, vendor PDFs, Ghidra databases, or key material. Reference images by SHA-256 instead.
2. **English only, no personal data.** Code, comments, docs, and commit messages are in English. Do not include personal paths, email addresses, serial numbers, or location data (also check image metadata).
3. **Never touch the power stage.** `CLA1`, `ePWM1..6`, `ADCINT1`, `GPIO8`, `.ramfuncs`, the PIE vector table, and the Sector A bootloader (`0x3F4000..0x3F7FFF`) must stay byte-for-byte factory.
4. **Integer-only C28x.** Code for the Flash cave must build with `cl2000 -v28 -ml -mt --abi=coffabi` and contain **zero FPU instructions/registers** in `dis2000` output (hooks run in contexts that do not save `R0H..R7H`).
5. **Every hook is verified.** Any new or moved hook, menu, or descriptor site must be asserted in `tools/patch_v617.py` (original words checked before patching, word-for-word diff after), and the cave (`0x3E7000..0x3E8FFF`) and `.bss` (`0x00E800..0x00E9FF`) budgets must still fit.
6. **No cross-flashing.** `V6.17` changes must never be applied to `V6.33`/`V6.6x` (mixload) images or vice versa; see [`docs/version-changes.md`](docs/version-changes.md). Ports to other versions get their own pinned patcher, as described in [`docs/porting-to-v666.md`](docs/porting-to-v666.md).
7. **Keep settings writes safe.** Dynamic values derived from BMS or remote control (e.g. `CVL`, `CCL`, `0xE218`) are written to RAM only, never to the 24C64 EEPROM, and must fall back to the user's settings on timeout.

The complete set of invariants, register maps, and the AI-agent runbook live in [`AGENTS.md`](AGENTS.md) and [`docs/patch-architecture.md`](docs/patch-architecture.md).

## Development Setup

```sh
pip install -r requirements.txt          # pyserial for the USB-RS485 tools
brew install ruff cppcheck               # or: pip install ruff==0.17.8 && apt install cppcheck
```

Building the actual C28x patch additionally requires the **TI C2000 Code Generation Tools** and a dump of your own stock `V6.17` image (see the [README](README.md#end-to-end-usb-cable-workflow-dump--patch--flash)).

## Checks Before Opening a Pull Request

Run the same checks as CI:

```sh
make test test-asan check-py   # C tests (normal + ASan/UBSan) and Python mock-serial tests
make lint                      # ruff + cppcheck
make check-hygiene             # no binaries, Cyrillic text, personal paths, or emails
make clean
```

If you changed anything under `src/` or `tools/patch_v617.py`, run `make check-c28x` (cross-compiles and verifies the patch without a base image; CI runs it too). If you have a stock `V6.17` dump, also run `make patch BASE=<your V6.17 dump>` and confirm the patcher reports zero warnings, zero FPU instructions, and a clean post-patch diff.

## Pull Request Guidelines

- Keep each pull request focused on one change; describe **what** and **why**.
- Add or update host tests in `tests/` for logic changes in the portable cores (`src/*_core.c`) and the Python tools.
- Update the relevant documentation (`README.md`, `docs/`, `AGENTS.md`) when behavior, menus, or registers change.
- State clearly whether the change was **tested on a live inverter** (model, `0xE116`, firmware version, what was verified) or only in host tests.
- Write commit messages in the imperative mood (e.g. "Add Seplos protocol parser").

## License

By contributing, you agree that your contributions are licensed under the [MIT License](LICENSE).
