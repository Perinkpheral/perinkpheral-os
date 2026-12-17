# SPDX-License-Identifier: MIT
# Copyright (c) 2026 GrakovNe
#
# The simulator, built from the firmware's own sources for this computer:
# the interpreter, the host API, the kit, the window manager and the fonts
# are the device's, so a frame here is the frame the panel shows.
#
#     make            build/perinkpheral-sim, for this computer
#     make platforms  build/macos (arm64 and x86_64), build/linux-x86_64, build/linux-aarch64

ROOT     := ../..
FW       := $(ROOT)/firmware
COMP     := $(FW)/components
SDK      := $(ROOT)/sdk
APPSYS   := $(COMP)/appsys
UI       := $(COMP)/ui
GFX      := $(COMP)/gfx
MAP      := $(COMP)/map
QR       := $(COMP)/qr
WASM3    := $(COMP)/wasm3/wasm3
BUILD    := build

INCLUDES := -I$(BUILD) -I$(APPSYS)/include -I$(COMP)/appstore/include -I$(UI)/include -I$(GFX)/include -I$(COMP)/words/include -I$(GFX)/fonts -I$(MAP)/include \
            -I$(QR)/include -I$(QR)/qrcodegen -I$(WASM3) -I$(SDK) -I$(SDK)/lib \
            -I$(COMP)/board/include -I$(COMP)/appconf/include -I$(COMP)/deadlines/include -I$(FW)/main -Istubs -I$(COMP)/net/include
OPT      ?= -O2 -g
# The interpreter's limits are the device's (m3_limits.h), in wasm3 and in every file that
# includes its headers.
WASM3_LIMITS := -include $(COMP)/wasm3/m3_limits.h
CFLAGS   := $(OPT) -std=c11 -Wall -Wextra -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -D_GNU_SOURCE \
            $(WASM3_LIMITS) $(INCLUDES)
WASM3_FLAGS := -std=c11 -O2 -w $(WASM3_LIMITS)
LDLIBS   := -lpthread -lm

SOURCES := sim.c \
           $(FW)/main/poller_tcp.c \
           $(APPSYS)/wasm_check.c $(APPSYS)/answer_headers.c $(APPSYS)/xml_query.c $(APPSYS)/document_reader.c $(APPSYS)/json_document.c $(APPSYS)/app.c $(APPSYS)/app_api_draw.c $(APPSYS)/app_api_map.c $(APPSYS)/app_api_ui.c $(APPSYS)/app_api_data.c \
           $(APPSYS)/app_api_time.c $(APPSYS)/app_api_sys.c \
           $(APPSYS)/app_scene.c $(APPSYS)/app_delivery.c $(COMP)/appstore/app_store.c \
           $(COMP)/appstore/app_manifest.c $(COMP)/appstore/app_manifest_settings.c $(COMP)/appstore/app_manifest_hosts.c $(COMP)/appstore/manifest_text.c $(COMP)/appstore/poll_schedule.c $(COMP)/appstore/poll_round.c $(COMP)/appstore/poll_cooldown.c $(COMP)/appstore/json_tree.c $(COMP)/appstore/unicode.c $(COMP)/appstore/text_template.c \
           $(SDK)/lib/json_pick.c \
           $(UI)/wm.c $(UI)/back_switch.c $(FW)/main/question_press.c $(FW)/main/notifications.c $(FW)/main/scene_notify.c $(UI)/notice_queue.c $(UI)/notice.c $(UI)/kit.c $(UI)/scrollbar.c $(UI)/list.c \
           $(GFX)/gfx.c $(GFX)/gfx_icons.c $(GFX)/gfx_icon_art.c $(COMP)/words/words.c $(GFX)/font_square.c \
           $(MAP)/map_geo.c $(MAP)/map_land.c $(MAP)/map_land_data.c $(MAP)/map_draw.c $(MAP)/map_relief.c $(MAP)/map_water.c $(MAP)/map_water_data.c \
           $(FW)/main/screens.c $(FW)/main/low_battery.c $(COMP)/appconf/appconf.c $(FW)/main/header.c $(COMP)/net/signal_bars.c $(FW)/main/scene_menu.c $(COMP)/deadlines/deadline_table.c $(QR)/qrcodegen/qrcodegen.c
WASM3_SOURCES := $(filter-out $(WASM3)/m3_compile.c,$(wildcard $(WASM3)/*.c)) $(COMP)/wasm3/m3_budget_compile.c

WASM3_DEPS := $(WASM3_SOURCES) $(WASM3)/m3_compile.c $(wildcard $(WASM3)/*.h) $(COMP)/wasm3/m3_limits.h
FONT_HEADERS := $(wildcard $(GFX)/fonts/*.h)

# The page of the tools, which the simulator serves at its address.
PAGE := $(ROOT)/tools/cli/src/main/resources/dev/perinkpheral/cli/page.html

$(BUILD)/perinkpheral-sim: $(MAP)/map_relief_data.inc $(wildcard $(MAP)/*.h $(MAP)/include/*.h) $(SOURCES) $(WASM3_DEPS) $(FONT_HEADERS) $(BUILD)/host_imports.inc $(BUILD)/page.inc
	mkdir -p $(BUILD)/wasm3
	for source in $(WASM3_SOURCES); do \
		object=$$(basename $$source .c); \
		if [ "$$object" = m3_budget_compile ]; then object=m3_compile; fi; \
		$(CC) $(WASM3_FLAGS) $(ARCH) -I$(WASM3) -c $$source -o $(BUILD)/wasm3/$$object.o || exit 1; \
	done
	$(CC) $(CFLAGS) $(ARCH) -o $@ $(SOURCES) $(BUILD)/wasm3/*.o $(LDLIBS) $(LDFLAGS)

$(BUILD)/test-jobs: test_jobs.c $(SOURCES) $(WASM3_DEPS) $(FONT_HEADERS) $(BUILD)/host_imports.inc $(BUILD)/page.inc
	$(MAKE) $(BUILD)/perinkpheral-sim
	$(CC) $(CFLAGS) -o $@ test_jobs.c $(filter-out sim.c,$(SOURCES)) $(BUILD)/wasm3/*.o $(LDLIBS) $(LDFLAGS)

test: $(BUILD)/test-jobs
	$(BUILD)/test-jobs

.PHONY: test

# The page as bytes for C, by POSIX od and sed.
$(BUILD)/page.inc: $(PAGE)
	mkdir -p $(BUILD)
	od -An -v -tx1 $(PAGE) | sed -e 's/  */ /g' -e 's/^ //' -e 's/ $$//' -e 's/\([0-9a-f][0-9a-f]\)/0x\1,/g' > $@

$(BUILD)/host_imports.inc: $(SDK)/host_api.h $(wildcard $(SDK)/host/*.h)
	mkdir -p $(BUILD)
	$(ROOT)/tools/perinkpheral imports $(BUILD)

# The binaries the CLion plugin carries. Linux is static (musl): it runs on any
# distribution. Cross-built with zig.
universal:
	$(MAKE) BUILD=build/macos OPT=-O2 ARCH="-arch arm64 -arch x86_64"

linux-x86_64 linux-aarch64:
	$(MAKE) BUILD=build/$@ OPT=-O2 CC="zig cc -target $(subst linux-,,$@)-linux-musl" LDFLAGS="-static -s"

platforms: universal linux-x86_64 linux-aarch64

.PHONY: universal linux-x86_64 linux-aarch64 platforms
