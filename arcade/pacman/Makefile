# Platform commands for the ordinary single-file translated arcade core.
# Match the tools' Rust selection when this port is built directly.
ifeq ($(strip $(CARGO)$(RUSTC)),)
RUSTUP_BIN := $(dir $(shell rustup which rustc 2>/dev/null))
ifneq ($(RUSTUP_BIN),)
export PATH := $(RUSTUP_BIN):$(PATH)
endif
endif

CC ?= cc
CFLAGS ?= -std=c99 -O2 -Wall -Wextra -Werror -pedantic
CARGO ?= cargo
PYTHON ?= python3
BUILD ?= ../../../build/arcade
COMPILER = ../../../compiler
INCLUDES = -I$(COMPILER)/include
SOURCE = pacman_arcade.c
HEADER = $(COMPILER)/include/cc8b.h $(COMPILER)/include/cc8b_hw.h $(COMPILER)/include/cc8b_hw_audio.h
BUILD6502 ?= ../../../build/arcade-6502
BUILDZ80 ?= ../../../build/arcade-z80
BUILDX16 ?= ../../../build/arcade-x16
NATIVE_TEST_FLAGS = --release --locked --manifest-path tests/native/Cargo.toml --target-dir $(BUILD)/native-tests
# Share the host tools across both builds.
X16_DRIVER_FLAGS := --release --locked --manifest-path x16/driver/Cargo.toml --target-dir $(BUILDX16)/driver
X16_TEST_ENV := $(BUILDX16)/test-venv
X16_TEST_PYTHON = $(X16_TEST_ENV)/bin/python
# Keep the practice executable, map and packed assets out of the release.
ifeq ($(INVINCIBLE),1)
override BUILDX16 := $(BUILDX16)/practice
PRACTICE_FLAG = --invincible
endif
FRAMES ?= 600
CAPTURE ?= $(BUILD)/arcade.ppm
WAV ?= $(BUILD)/arcade.wav
ARGS ?=
X16_ADAPTER_RESERVE ?= 4096
X16_CODE_TARGET ?= 32768

.PHONY: all desktop run headless capture core check test sanitize 6502 6502-baseline 6502-size 6502-x16 6502-test 6502-size-test z80 z80-baseline z80-size z80-test z80-report z80-size-test 6502-profile z80-profile profile-test check-tables x16 x16-test x16-smoke x16-runtime-test x16-run x16-play x16-budget clean
all: $(BUILD)/arcade
$(BUILD):
	mkdir -p $@
$(BUILD)/arcade: host.c $(SOURCE) $(HEADER) | $(BUILD)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(CFLAGS) host.c -o $@
$(BUILD)/arcade-desktop: host.c $(SOURCE) $(HEADER) | $(BUILD)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(CFLAGS) -DARCADE_SDL host.c $$(sdl2-config --cflags --libs) -o $@
desktop: $(BUILD)/arcade-desktop
run: desktop
	$(BUILD)/arcade-desktop --frames 0 --capture $(CAPTURE) $(PRACTICE_FLAG) $(ARGS)
headless capture: $(BUILD)/arcade
	$(BUILD)/arcade --frames $(FRAMES) --capture $(CAPTURE) --wav $(WAV) $(PRACTICE_FLAG) $(ARGS)
core: $(BUILD)/arcade-core.o
$(BUILD)/arcade-core.o: $(SOURCE) $(HEADER) | $(BUILD)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(CFLAGS) -ffreestanding -c $(SOURCE) -o $@
$(BUILD)/test-render: tests/test_render.c host.c $(SOURCE) $(HEADER) | $(BUILD)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(CFLAGS) tests/test_render.c -o $@
$(BUILD)/test-invincible: tests/test_invincible.c $(SOURCE) $(HEADER) | $(BUILD)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(CFLAGS) $< -o $@
$(BUILD)/test-score-points: tests/test_score_points.c $(SOURCE) $(HEADER) | $(BUILD)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(CFLAGS) $< -o $@
$(BUILD)/test-pcm: tests/test_pcm.c host.c $(SOURCE) $(HEADER) | $(BUILD)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(CFLAGS) $< -o $@
$(BUILD)/test-hw: tests/test_hw.c $(SOURCE) $(HEADER) $(COMPILER)/runtime/memory.c $(COMPILER)/include/eightbit.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(CFLAGS) $< $(COMPILER)/runtime/memory.c -o $@
check test: $(BUILD)/test-hw $(BUILD)/test-render $(BUILD)/test-score-points $(BUILD)/test-invincible $(BUILD)/test-pcm
	$(PYTHON) -B tests/test_z80_sizes.py
	$(PYTHON) -B tests/test_verified_reference.py
	$(PYTHON) -B tests/check_assets.py
	$(BUILD)/test-hw
	$(BUILD)/test-render
	$(BUILD)/test-score-points
	$(BUILD)/test-invincible
	$(BUILD)/test-pcm
	$(PYTHON) -B tests/run.py
	$(PYTHON) -B tests/run_frightened.py
	$(PYTHON) -B tests/run_direction_budget.py
	$(PYTHON) -B tests/run_gameplay.py
	$(PYTHON) -B tests/run_runtime.py
	$(PYTHON) -B tests/run_frontend.py
	$(PYTHON) -B tests/run_two_player.py
	$(PYTHON) -B tests/run_attract.py
	$(PYTHON) -B tests/run_intermissions.py
	$(PYTHON) -B tests/run_playable.py
	$(PYTHON) -B tests/run_sound.py
	$(PYTHON) -B tests/run_presentation.py
sanitize:
	$(PYTHON) -B tests/run.py --sanitize
	$(PYTHON) -B tests/run_frightened.py --sanitize
	$(PYTHON) -B tests/run_gameplay.py --sanitize
	$(PYTHON) -B tests/run_runtime.py --sanitize
	$(PYTHON) -B tests/run_frontend.py --sanitize
	$(PYTHON) -B tests/run_two_player.py --sanitize
	$(PYTHON) -B tests/run_attract.py --sanitize
	$(PYTHON) -B tests/run_intermissions.py --sanitize
	$(PYTHON) -B tests/run_playable.py --sanitize
	$(PYTHON) -B tests/run_sound.py --sanitize
	$(PYTHON) -B tests/run_presentation.py
# Default builds take their guidance from the C file. Keep explicit comparison
# builds independent of whatever profile the file happens to contain.
CORE_CPU = $(firstword $(subst -, ,$@))
CORE_DIR = $(if $(filter z80,$(CORE_CPU)),$(BUILDZ80),$(BUILD6502))
CORE_VARIANT = $(patsubst $(CORE_CPU)%,%,$@)
CORE_FLAGS = $(if $(filter 0,$(EIGHTBIT_PROFILE)),--no-profile)
CORE_FLAGS-baseline = --no-profile
CORE_FLAGS-size = --no-profile --outline
CORE_FLAGS-profile = --profile-use
CORE_FLAGS-x16 = --outline $(CORE_FLAGS)
.PHONY: build-cc8b
build-cc8b:
	$(CARGO) build --release --manifest-path $(COMPILER)/Cargo.toml --target-dir $(COMPILER)/target --bin cc8b
6502 6502-size 6502-baseline 6502-profile 6502-x16 z80 z80-size z80-baseline z80-profile: build-cc8b
	mkdir -p $(CORE_DIR)
	$(COMPILER)/target/release/cc8b --stats --target $(CORE_CPU) --whole-program $(CORE_FLAGS$(CORE_VARIANT)) --link --entry arcade_boot --entry arcade_start_one_player --entry arcade_frame $(SOURCE) $(CORE_DIR)/arcade$(CORE_VARIANT).bin
6502-test:
	$(CARGO) test $(NATIVE_TEST_FLAGS) --test arcade_contracts --test arcade_native -- --nocapture
	$(CARGO) test $(NATIVE_TEST_FLAGS) --test arcade_playable -- --ignored --nocapture
	$(CARGO) test $(NATIVE_TEST_FLAGS) --test arcade_frontend -- --ignored --nocapture
	$(CARGO) test $(NATIVE_TEST_FLAGS) --test arcade_intermission -- --ignored --nocapture
6502-size-test:
	EIGHTBIT_PROFILE=0 EIGHTBIT_OUTLINE=1 $(MAKE) 6502-test
profile-test:
	EIGHTBIT_PROFILE=1 $(CARGO) test $(NATIVE_TEST_FLAGS) --test arcade_playable --test arcade_frontend --test arcade_intermission --test z80_arcade -- --include-ignored --nocapture
check-tables: 6502 6502-size z80 z80-size 6502-baseline z80-baseline
	$(PYTHON) -B tests/check_linked_tables.py $(BUILD6502)/arcade.bin $(BUILD6502)/arcade-size.bin $(BUILDZ80)/arcade.bin $(BUILDZ80)/arcade-size.bin $(BUILD6502)/arcade-baseline.bin $(BUILDZ80)/arcade-baseline.bin
z80-report: z80-profile z80-size
	$(PYTHON) -B tests/z80_sizes.py $(BUILDZ80) --balanced arcade-profile.bin $(if $(Z80_BEFORE),--before "$(Z80_BEFORE)") $(if $(Z80_REPLAY),--replay "$(Z80_REPLAY)")
z80-test:
	$(CARGO) test --release --manifest-path $(COMPILER)/Cargo.toml --test z80_call_preservation -- --nocapture
	$(CARGO) test --release --manifest-path $(COMPILER)/Cargo.toml --test z80_native -- --nocapture
	$(CARGO) test --release --manifest-path $(COMPILER)/Cargo.toml --test z80_machine -- --nocapture
	$(CARGO) test --release --manifest-path $(COMPILER)/Cargo.toml --test z80_casts -- --nocapture
	$(CARGO) test --release --manifest-path $(COMPILER)/Cargo.toml --test z80_locals --test z80_arithmetic --test z80_combine --test z80_copies -- --nocapture
	$(CARGO) test --release --manifest-path $(COMPILER)/Cargo.toml --test z80_address_retention --test z80_memory_updates --test z80_rotate_fusion --test z80_branch_fusion -- --nocapture
	$(CARGO) test --release --manifest-path $(COMPILER)/Cargo.toml --test z80_globals --test z80_variable_shifts --test z80_cse --test z80_aggregate_isolation --test z80_promotion -- --nocapture
	$(CARGO) test --release --manifest-path $(COMPILER)/Cargo.toml --test z80_indexed --test z80_spill_webs --test z80_word_promotion --test z80_web_review --test z80_aggregate_returns -- --nocapture
	$(CARGO) test --release --manifest-path $(COMPILER)/Cargo.toml --test z80_indexed_trials --test z80_switches --test z80_switch_review --test z80_flags -- --nocapture
	$(CARGO) test --release --manifest-path $(COMPILER)/Cargo.toml --test z80_product_ranges --test z80_product_bounds_review -- --nocapture
	$(CARGO) test $(NATIVE_TEST_FLAGS) --test z80_arcade -- --include-ignored --nocapture
z80-size-test:
	EIGHTBIT_PROFILE=0 EIGHTBIT_OUTLINE=1 $(CARGO) test $(NATIVE_TEST_FLAGS) --test z80_arcade -- --include-ignored --nocapture
# The X16 adapter always requests outlining, even without a matching profile.
x16-budget: 6502-x16
	$(PYTHON) -B ../../../tools/check_x16_budget.py $(BUILD6502)/arcade-x16.json --adapter-reserve $(X16_ADAPTER_RESERVE) --code-target $(X16_CODE_TARGET) --output $(BUILD6502)/x16-budget.json
x16:
	mkdir -p $(BUILDX16)
	$(PYTHON) -B x16/convert_assets.py $(BUILDX16)
	$(PYTHON) -B x16/audio_assets.py $(BUILDX16)/X16WAVE.BIN
	$(CARGO) run $(X16_DRIVER_FLAGS) -- $(CORE_FLAGS) $(PRACTICE_FLAG) $(BUILDX16)
x16-run: x16
	$(MAKE) x16-play
x16-play:
	test -f $(BUILDX16)/single/PACMAN.PRG
	../../../emulator/x16emu -joy1 -rom ../../../emulator/rom.bin -fsroot $$(cd $(BUILDX16)/single && pwd) -startin $$(cd $(BUILDX16)/single && pwd) -prg $(BUILDX16)/single/PACMAN.PRG -run
$(X16_TEST_ENV)/ready: x16/requirements-test.txt
	$(PYTHON) -m venv $(X16_TEST_ENV)
	$(X16_TEST_PYTHON) -m pip install -r x16/requirements-test.txt
	touch $@
x16-test: x16 $(X16_TEST_ENV)/ready
	$(CARGO) test $(X16_DRIVER_FLAGS)
	$(X16_TEST_PYTHON) -B x16/test_audio.py
	$(X16_TEST_PYTHON) -B x16/test_video.py
	X16_BUILD=$(BUILDX16) $(X16_TEST_PYTHON) -B x16/test_startup.py
	X16_BUILD=$(BUILDX16) $(X16_TEST_PYTHON) -B x16/test_unpack_lz.py
	$(X16_TEST_PYTHON) -B x16/test_unpack_video.py
	X16_BUILD=$(BUILDX16) $(X16_TEST_PYTHON) -B x16/test_single_prg.py
	X16_BUILD=$(BUILDX16) $(X16_TEST_PYTHON) -B x16/test_collisions.py $(PRACTICE_FLAG)
	$(X16_TEST_PYTHON) -B x16/test_runtime_probe.py
	$(PYTHON) -B x16/test_emulator_harness.py
	$(PYTHON) -B x16/validate_emulator.py replay $(PRACTICE_FLAG) --build $(BUILDX16) --output $(BUILDX16)/replay
x16-smoke: x16
	$(PYTHON) -B x16/validate_emulator.py smoke --build $(BUILDX16)/single --output $(BUILDX16)/smoke
x16-runtime-test: x16
	$(PYTHON) -B x16/validate_runtime_dump.py --single --build $(BUILDX16) --output $(BUILDX16)/runtime-check --paid 1
clean:
	rm -f $(BUILD)/arcade $(BUILD)/arcade-desktop $(BUILD)/arcade-core.o $(BUILD)/test-render $(BUILD)/test-score-points $(BUILD)/test-invincible $(BUILD)/test-pcm
