# 860C display UI simulator
#
#   make -C simulator native     SDL2 desktop program   -> build/native/sim860c
#   make -C simulator headless   command-line program   -> build/native/sim860c-headless
#   make -C simulator asan       ASan/UBSan variants    -> build/asan/sim860c, build/asan/sim860c-headless
#   make -C simulator web        WebAssembly page       -> build/web/index.html (+ .js, .wasm)
#   make -C simulator test       headless smoke test
#   make -C simulator test-asan  the same test with the ASan/UBSan build; lists firmware findings
#   make -C simulator layout-check   compare sizeof(eeprom_data_t) with the ARM compiler
#
# The firmware UI sources are compiled in place from ../firmware; only the
# hardware layer below them is replaced by src/sim_*.c.

FW      := ../firmware
COMMON  := $(FW)/common/src
DISP    := $(FW)/860C_850C/src

# Version strings: the same values as the firmware build.
include $(FW)/common/Makefile.common
VERSION_DEFS := -DVERSION_STRING=\"$(VERSION_STRING)\" -DTSDZ2_FIRMWARE_MAJOR=\"$(TSDZ2_FIRMWARE_MAJOR)\" \
                -DTSDZ2_FIRMWARE_MINOR=\"$(TSDZ2_FIRMWARE_MINOR)\" -DTSDZ2_FIRMWARE_PATCH=\"$(TSDZ2_FIRMWARE_PATCH)\"

# Display variant (pins and build define); the simulator is made for the 860C.
DISPLAY_DEFINE ?= DISPLAY_860C

FW_COMMON_SRCS := buttons.c configscreen.c eeprom.c fonts.c mainscreen.c screen.c state.c ugui.c utils.c
FW_DISP_SRCS   := battery_gui.c mainscreen-850.c lcd.c uart.c
CORE_SRCS      := sim_core.c sim_hw.c sim_lcd.c sim_flash.c sim_persist.c sim_uart.c sim_motor.c sim_cmd.c \
                  sim_png.c sim_text.c sim_cm3div.c

INCLUDES := -I$(FW)/common/include -I$(DISP) -I$(DISP)/spl/CMSIS -I$(DISP)/spl/CMSIS/inc -I$(DISP)/spl/inc \
            -Iinclude -Isrc

# Firmware and simulator core: the ARM GCC type rules (unsigned char, short enums)
# so structure layouts and the EEPROM image match the display.
FW_FLAGS := -std=c99 -funsigned-char -fshort-enums -fno-common -D$(DISPLAY_DEFINE) -DSTM32F10X_MD \
            -DUSE_STDPERIPH_DRIVER -DUSE_WITH_BOOTLOADER -DUSE_FULL_ASSERT $(VERSION_DEFS) $(INCLUDES)
FW_WARN   ?= -w
CORE_WARN ?= -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare
FE_FLAGS  := -std=c99 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -Iinclude -Wall -Wextra

# clang is required: the firmware units go through LLVM IR (see fw_cm3 below).
ifeq ($(origin CC),default)
CC        := clang
endif
EMCC      ?= emcc
PYTHON    ?= python3
ARM_CC    ?= arm-none-eabi-gcc
SDL_CFLAGS ?= $(shell sdl2-config --cflags 2>/dev/null)
SDL_LIBS   ?= $(shell sdl2-config --libs 2>/dev/null)

native_CC  = $(CC)
native_OPT = -O2 -g
asan_CC    = $(CC)
asan_OPT   = -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fsanitize-recover=address,undefined
web_CC     = $(EMCC)
web_OPT    = -O2 -mnontrapping-fptoint
WEB_LINK   := -sUSE_SDL=2 -sSTACK_SIZE=1MB -sINITIAL_MEMORY=32MB -sFORCE_FILESYSTEM=1 \
              -sEXPORTED_FUNCTIONS=_main,_sim_command,_sim_status_json,_sim_last_error \
              -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,FS --shell-file web/shell.html

TEST_BIN ?= build/native/sim860c-headless
TEST_OUT ?= build/test

.PHONY: all native headless asan web test test-asan layout-check clean

all: native headless

# ---- object groups per variant ----
#
# Firmware units are compiled in one of two ways:
#   fw_cm3:    C -> LLVM IR at -O0 -> tools/cm3_div.py -> object at the variant
#              optimization level; integer division gets the Cortex-M3 result
#              on every host (see src/sim_cm3div.c)
#   fw_direct: plain compile, so UBSan reports firmware divisions by zero
fw_cm3 = $($(1)_CC) $($(1)_OPT) $(FW_FLAGS) $(FW_WARN) -O0 -Xclang -disable-O0-optnone -S -emit-llvm \
           -MMD -MP -MT $@ -MF $(@:.o=.d) $< -o $(@:.o=.ll) && \
         $(PYTHON) tools/cm3_div.py $(@:.o=.ll) $(@:.o=.cm3.ll) >/dev/null && \
         $($(1)_CC) $($(1)_OPT) -Wno-override-module -c $(@:.o=.cm3.ll) -o $@
fw_direct = $($(1)_CC) $($(1)_OPT) $(FW_FLAGS) $(FW_WARN) -MMD -MP -c $< -o $@

define variant
$(1)_FW_OBJS   := $$(FW_COMMON_SRCS:%.c=build/obj/$(1)/fw/%.o) $$(FW_DISP_SRCS:%.c=build/obj/$(1)/fw/%.o)
$(1)_CORE_OBJS := $$(CORE_SRCS:%.c=build/obj/$(1)/core/%.o)
$(1)_SIM_OBJS  := $$($(1)_FW_OBJS) $$($(1)_CORE_OBJS)

build/obj/$(1)/fw/%.o: $$(COMMON)/%.c tools/cm3_div.py
	@mkdir -p $$(@D)
	$$(call $(3),$(1))
build/obj/$(1)/fw/%.o: $$(DISP)/%.c tools/cm3_div.py
	@mkdir -p $$(@D)
	$$(call $(3),$(1))
build/obj/$(1)/core/%.o: src/%.c
	@mkdir -p $$(@D)
	$$($(1)_CC) $$($(1)_OPT) $$(FW_FLAGS) $$(CORE_WARN) -MMD -MP -c $$< -o $$@
build/obj/$(1)/fe/frontend_headless.o: src/frontend_headless.c include/sim_api.h
	@mkdir -p $$(@D)
	$$($(1)_CC) $$($(1)_OPT) $$(FE_FLAGS) -c $$< -o $$@
build/obj/$(1)/fe/frontend_sdl.o: src/frontend_sdl.c include/sim_api.h
	@mkdir -p $$(@D)
	$$($(1)_CC) $$($(1)_OPT) $$(FE_FLAGS) $(2) -c $$< -o $$@

-include $$($(1)_SIM_OBJS:.o=.d)
endef

native_FW_RULE ?= fw_cm3
asan_FW_RULE   ?= fw_direct
web_FW_RULE    ?= fw_cm3

# $(1)=variant $(2)=SDL compile flags $(3)=firmware compile rule
$(eval $(call variant,native,$(SDL_CFLAGS),$(native_FW_RULE)))
$(eval $(call variant,asan,$(SDL_CFLAGS),$(asan_FW_RULE)))
$(eval $(call variant,web,-sUSE_SDL=2,$(web_FW_RULE)))

# ---- programs ----
native: build/native/sim860c
headless: build/native/sim860c-headless
asan: build/asan/sim860c-headless build/asan/sim860c
web: build/web/index.html

build/native/sim860c: $(native_SIM_OBJS) build/obj/native/fe/frontend_sdl.o
	@mkdir -p $(@D)
	$(native_CC) $(native_OPT) $^ $(SDL_LIBS) -o $@

build/native/sim860c-headless: $(native_SIM_OBJS) build/obj/native/fe/frontend_headless.o
	@mkdir -p $(@D)
	$(native_CC) $(native_OPT) $^ -o $@

build/asan/sim860c: $(asan_SIM_OBJS) build/obj/asan/fe/frontend_sdl.o
	@mkdir -p $(@D)
	$(asan_CC) $(asan_OPT) $^ $(SDL_LIBS) -o $@

build/asan/sim860c-headless: $(asan_SIM_OBJS) build/obj/asan/fe/frontend_headless.o
	@mkdir -p $(@D)
	$(asan_CC) $(asan_OPT) $^ -o $@

# wasm-ld warns "function signature mismatch: time": the firmware defines its own
# global void time(void) in mainscreen.c. The simulator does not call the C
# library time(), so the warning is expected.
build/web/index.html: $(web_SIM_OBJS) build/obj/web/fe/frontend_sdl.o web/shell.html
	@mkdir -p $(@D)
	$(web_CC) $(web_OPT) $(filter %.o,$^) $(WEB_LINK) -o $@

# ---- checks ----
test: $(TEST_BIN)
	./tests/run-tests.sh $(TEST_BIN) $(TEST_OUT)

# Sanitizer reports do not stop the run; the test prints the unique findings.
test-asan: build/asan/sim860c-headless
	ASAN_OPTIONS=halt_on_error=0:detect_leaks=0 ./tests/run-tests.sh build/asan/sim860c-headless build/test-asan

# sizeof(eeprom_data_t) with the simulator flags must equal the ARM GCC value.
# ARM_CC needs newlib headers (Arm GNU Toolchain or STM32CubeCLT; the Homebrew
# arm-none-eabi-gcc formula has none).
layout-check:
	@mkdir -p build/layout
	$(CC) $(FW_FLAGS) -w tests/layout_probe.c -o build/layout/probe
	@size=$$(./build/layout/probe); echo "simulator: sizeof(eeprom_data_t) = $$size"; \
	$(ARM_CC) -mcpu=cortex-m3 -mthumb $(subst -funsigned-char -fshort-enums ,,$(FW_FLAGS)) -w -fsyntax-only \
	  -DEXPECTED_EEPROM_SIZE=$$size tests/layout_probe.c && echo "ARM GCC:   same size"

clean:
	rm -rf build
