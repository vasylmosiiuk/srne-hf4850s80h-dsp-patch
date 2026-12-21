CC       ?= cc
PYTHON   ?= python3
BUILD    ?= build
BASE     ?=
OUT      ?= $(BUILD)/V6.17_patched.bin
TI_CGT   ?= $(TI_CGT_C2000)

HOST_CFLAGS := -std=c99 -Wall -Wextra -Werror -Wpedantic -O2
ASAN_CFLAGS := -std=c99 -Wall -Wextra -Werror -Wpedantic -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer

CORE_SRCS := src/bms_core.c src/relay_core.c src/fan_core.c
TEST_BIN  := $(BUILD)/test_dsp_bms
ASAN_BIN  := $(BUILD)/test_dsp_bms_asan

.PHONY: all test test-c test-py test-asan patch check-c28x check-py lint check-hygiene clean help

all: test

help:
	@echo "Targets:"
	@echo "  make test                         Build and run all C and Python unit tests"
	@echo "  make test-c                       Build and run host C unit tests only"
	@echo "  make test-py                      Run Python USB tool unit tests"
	@echo "  make test-asan                    Build and run host C tests under ASan + UBSan"
	@echo "  make check-py                     Syntax-check all Python tools"
	@echo "  make lint                         Run ruff (Python) and cppcheck (portable C cores + tests)"
	@echo "  make check-hygiene                Fail on binaries, Cyrillic text, personal paths or emails"
	@echo "  make patch BASE=<v617.bin> [OUT=build/V6.17_patched.bin] [TI_CGT=/path/to/cgt]"
	@echo "                                    Compile C28x patch and apply to user-supplied V6.17 dump"
	@echo "  make check-c28x [TI_CGT=/path/to/cgt]"
	@echo "                                    Cross-compile & verify the C28x patch without a base image"
	@echo "  make clean                        Remove build directory"

$(BUILD):
	@mkdir -p $(BUILD)

test: test-c test-py

test-c: $(BUILD)
	$(CC) $(HOST_CFLAGS) -o $(TEST_BIN) tests/test_dsp_bms.c $(CORE_SRCS)
	./$(TEST_BIN)

test-py:
	$(PYTHON) -m unittest discover -s tests -p "test_*.py" -v

test-asan: $(BUILD)
	$(CC) $(ASAN_CFLAGS) -o $(ASAN_BIN) tests/test_dsp_bms.c $(CORE_SRCS)
	./$(ASAN_BIN)

check-py:
	$(PYTHON) -m py_compile tools/patch_v617.py tools/srne_proto.py tools/srne_dump.py tools/srne_flash.py tests/test_usb_tools.py tests/test_patcher.py

lint:
	ruff check tools tests .github/scripts
	cppcheck --enable=warning,portability --std=c99 --error-exitcode=1 --inline-suppr --quiet \
		$(CORE_SRCS) tests/test_dsp_bms.c

check-hygiene:
	$(PYTHON) .github/scripts/check_repo_hygiene.py

patch:
	@if [ -z "$(BASE)" ]; then \
		echo "ERROR: Pass BASE=/path/to/your_v617_app_224k.bin"; \
		exit 1; \
	fi
	$(PYTHON) tools/patch_v617.py --base "$(BASE)" --out "$(OUT)" $(if $(TI_CGT),--cgt "$(TI_CGT)",)

check-c28x:
	$(PYTHON) tools/patch_v617.py --compile-only $(if $(TI_CGT),--cgt "$(TI_CGT)",)

clean:
	rm -rf $(BUILD)
