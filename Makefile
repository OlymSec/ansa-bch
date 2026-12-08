SHELL := /bin/sh

CC ?= cc
OPT_CFLAGS ?= -O3 -std=gnu11 -Wall -Wextra
ARCH_CFLAGS ?= -march=native
BCH_CFLAGS = $(OPT_CFLAGS) $(ARCH_CFLAGS)
PRIMARY_DEFINES ?=
FALLBACK_ARCH_CFLAGS ?= -march=armv8.4-a+crypto
FALLBACK_CFLAGS = $(OPT_CFLAGS) -Werror $(FALLBACK_ARCH_CFLAGS)
BUILD_DIR ?= build
PRIMARY_BUILD := $(BUILD_DIR)/primary
BROAD_BUILD := $(BUILD_DIR)/broad-input

C384 := primary/c384
C320 := primary/c320

.PHONY: preflight check check-primary check-wsr-exact \
	check-wsr-reference check-fallback check-all build-primary \
	build-primary-timing build-broad-input benchmark-wsr-exact clean

preflight:
	./scripts/preflight.sh

check: check-primary check-wsr-exact

check-all: check check-wsr-reference check-fallback

build-primary: $(PRIMARY_BUILD)/c384-selftest $(PRIMARY_BUILD)/c320-selftest

check-primary: build-primary
	$(PRIMARY_BUILD)/c384-selftest
	$(PRIMARY_BUILD)/c320-selftest

$(PRIMARY_BUILD):
	mkdir -p $@

$(PRIMARY_BUILD)/c384-selftest: $(C384)/src/ansa1_bch_selftest.c \
	$(C384)/src/ansa1/ansa_bch.c | $(PRIMARY_BUILD)
	$(CC) $(BCH_CFLAGS) \
		-DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_SCALAR \
		-I$(C384)/src/ansa1 $^ -o $@

$(PRIMARY_BUILD)/c320-selftest: $(C320)/src/ansa3_bch_selftest.c \
	$(C320)/src/ansa1536/ansa_bch.c | $(PRIMARY_BUILD)
	$(CC) $(BCH_CFLAGS) \
		-DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_SCALAR \
		-I$(C320)/src/ansa1536 $^ -o $@

build-primary-timing: $(PRIMARY_BUILD)/c384-timing \
	$(PRIMARY_BUILD)/c320-timing $(PRIMARY_BUILD)/c384-stage \
	$(PRIMARY_BUILD)/c320-stage

$(PRIMARY_BUILD)/c384-timing: $(C384)/src/ansa_bch_timing.c \
	$(C384)/src/ansa1/ansa_bch.c | $(PRIMARY_BUILD)
	$(CC) $(BCH_CFLAGS) \
		$(PRIMARY_DEFINES) -DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_SCALAR \
		-DANSA_VARIANT=1 -I$(C384)/src/ansa1 $^ -lm -o $@

$(PRIMARY_BUILD)/c320-timing: $(C320)/src/ansa_bch_timing.c \
	$(C320)/src/ansa1536/ansa_bch.c | $(PRIMARY_BUILD)
	$(CC) $(BCH_CFLAGS) \
		$(PRIMARY_DEFINES) -DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_SCALAR \
		-DANSA_VARIANT=3 -I$(C320)/src/ansa1536 $^ -lm -o $@

$(PRIMARY_BUILD)/c384-stage: $(C384)/src/ansa_bch_stage_timing.c \
	$(C384)/src/instrumented/ansa1/ansa_bch.c | $(PRIMARY_BUILD)
	$(CC) $(BCH_CFLAGS) -DANSA_BCH_STAGE_PROFILE \
		$(PRIMARY_DEFINES) -DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_SCALAR \
		-DANSA_VARIANT=1 -I$(C384)/src/instrumented/ansa1 $^ -lm -o $@

$(PRIMARY_BUILD)/c320-stage: $(C320)/src/ansa_bch_stage_timing.c \
	$(C320)/src/instrumented/ansa1536/ansa_bch.c | $(PRIMARY_BUILD)
	$(CC) $(BCH_CFLAGS) -DANSA_BCH_STAGE_PROFILE \
		$(PRIMARY_DEFINES) -DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_SCALAR \
		-DANSA_VARIANT=3 -I$(C320)/src/instrumented/ansa1536 $^ -lm -o $@

$(BROAD_BUILD):
	mkdir -p $@

build-broad-input: $(BROAD_BUILD)/c384 $(BROAD_BUILD)/c320

$(BROAD_BUILD)/c384: tests/broad-input/broad_timing.c \
	$(C384)/src/ansa1/ansa_bch.c | $(BROAD_BUILD)
	$(CC) $(BCH_CFLAGS) \
		$(PRIMARY_DEFINES) -DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_SCALAR \
		-DANSA_VARIANT=1 -I$(C384)/src/ansa1 $^ -lm -o $@

$(BROAD_BUILD)/c320: tests/broad-input/broad_timing.c \
	$(C320)/src/ansa1536/ansa_bch.c | $(BROAD_BUILD)
	$(CC) $(BCH_CFLAGS) \
		$(PRIMARY_DEFINES) -DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_SCALAR \
		-DANSA_VARIANT=3 -I$(C320)/src/ansa1536 $^ -lm -o $@

check-wsr-exact:
	$(MAKE) -C baselines/wsr-exact-ansa CC="$(CC)" \
		CFLAGS="$(BCH_CFLAGS)" check

benchmark-wsr-exact:
	$(MAKE) -C baselines/wsr-exact-ansa CC="$(CC)" \
		CFLAGS="$(BCH_CFLAGS)" all

check-wsr-reference:
	@case "$$(uname -m)" in \
		x86_64|amd64|aarch64|arm64) \
			cd baselines/wsr-reference-parameters && \
			CC="$(CC)" CFLAGS="$(BCH_CFLAGS)" ./build.sh && \
			./build/same-code-lac128 20 && \
			./build/same-code-lac192 20 ;; \
		*) echo "skipping reference-parameter timer on $$(uname -m)" ;; \
	esac

check-fallback:
	@case "$$(uname -m)" in \
		aarch64|arm64) \
			cd fallback/final && \
			CC="$(CC)" CFLAGS="$(FALLBACK_CFLAGS)" \
				./selftest/build.sh && ./selftest/run.sh ;; \
		*) echo "skipping AArch64-only PMULL/NEON fallback on $$(uname -m)" ;; \
	esac

clean:
	rm -rf $(BUILD_DIR)
	$(MAKE) -C baselines/wsr-exact-ansa clean
	rm -rf baselines/wsr-reference-parameters/build
	rm -f fallback/final/c384-selftest fallback/final/c320-selftest
	rm -f fallback/final/selftest/compiler.txt fallback/final/selftest/RESULTS.md
