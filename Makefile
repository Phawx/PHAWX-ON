CC      ?= x86_64-w64-mingw32-gcc
WINDRES ?= x86_64-w64-mingw32-windres
ifeq ($(CC),cc)
CC = x86_64-w64-mingw32-gcc
endif

VERSION := $(shell sed -n 's/^\#define PH_VERSION *"\(.*\)"/\1/p' src/version.h)

CFLAGS  = -Oz -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
          -Wno-cast-function-type -ffunction-sections \
          -fno-stack-protector -flto=auto -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -Isrc -Iplugins/sdk
LDFLAGS = -s -flto=auto -mwindows -municode -Wl,--gc-sections -Wl,--nxcompat -Wl,--dynamicbase -Wl,--high-entropy-va
# Only libraries whose DLL is on Windows' KnownDLLs list: anything else would be looked for in
# the exe's own folder first (see "system DLLs loaded at run time" in src/util.c)
LIBS    = -luser32 -lgdi32 -lshell32 -ladvapi32 -lsetupapi -lole32 -loleaut32 -luuid

SRC  = $(wildcard src/*.c src/hw/*.c src/cpu/*.c src/gpu/*.c src/sys/*.c)
OBJ  = $(patsubst src/%.c,build/%.o,$(SRC)) build/phawx.res.o
OUT  = build/PhawxON.exe

# plugins/<name>/<name>.c (+ <name>.rc) -> build/plugins/<name>/<name>.dll
PLUGIN_NAMES = ryzenadj intelextra example rogally legiongo
PLUGINS      = $(foreach p,$(PLUGIN_NAMES),build/plugins/$(p)/$(p).dll)
PCFLAGS  = -Os -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type \
           -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Iplugins/sdk
PLDFLAGS = -shared -s -static-libgcc -Wl,--nxcompat -Wl,--dynamicbase -Wl,--high-entropy-va

all: $(OUT) $(PLUGINS)

$(OUT): $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(LIBS)
	@ls -l $@

build/%.o: src/%.c src/phawx.h src/version.h plugins/sdk/phawx_plugin.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

build/phawx.res.o: res/phawx.rc res/phawx.ico res/phawx.manifest src/version.h $(wildcard plugins/PawnIO/modules/*.bin)
	@mkdir -p build
	$(WINDRES) -I res -I src -I plugins -O coff -o $@ res/phawx.rc

build/plugins/%.res.o: plugins/%.rc
	@mkdir -p $(dir $@)
	$(WINDRES) -O coff -o $@ $<

build/plugins/%.dll: plugins/%.c build/plugins/%.res.o plugins/sdk/phawx_plugin.h
	$(CC) $(PCFLAGS) $(PLDFLAGS) -o $@ $< build/plugins/$*.res.o $(PLIBS)

# WMI through COM
build/plugins/legiongo/legiongo.dll: PLIBS = -lole32 -loleaut32

plugins: $(PLUGINS)

# the zip ships the RyzenAdj, Intel extras and device plugins (off until turned on) and the SDK, with the
# plugin guide as sdk/PLUGINS.md
dist: $(OUT) $(PLUGINS)
	@grep -q 'assemblyIdentity.*version="$(VERSION).0"' res/phawx.manifest || \
		{ echo "res/phawx.manifest does not carry version $(VERSION).0 from src/version.h" >&2; exit 1; }
	@sh tests/check_dist.sh $(OUT) $(CC:gcc=objdump)
	@rm -rf dist/PhawxON
	@mkdir -p dist/PhawxON/plugins/ryzenadj dist/PhawxON/plugins/intelextra dist/PhawxON/plugins/rogally dist/PhawxON/plugins/legiongo \
		dist/PhawxON/plugins/PawnIO/modules dist/PhawxON/sdk
	cp $(OUT) README.md LICENSE dist/PhawxON/
	cp build/plugins/ryzenadj/ryzenadj.dll dist/PhawxON/plugins/ryzenadj/
	cp build/plugins/intelextra/intelextra.dll dist/PhawxON/plugins/intelextra/
	cp build/plugins/rogally/rogally.dll dist/PhawxON/plugins/rogally/
	cp build/plugins/legiongo/legiongo.dll dist/PhawxON/plugins/legiongo/
	cp plugins/PawnIO/modules/*.bin plugins/PawnIO/modules/README.md plugins/PawnIO/modules/COPYING dist/PhawxON/plugins/PawnIO/modules/
	cp plugins/sdk/phawx_plugin.h plugins/example/example.c plugins/example/example.rc docs/PLUGINS.md dist/PhawxON/sdk/
	cd dist && rm -f PhawxON-$(VERSION).zip && zip -qr PhawxON-$(VERSION).zip PhawxON

# AutoTDP against a simulated handheld (tests/autotdp_sim.c); off Windows it runs under wine
# SIM_SRC = the src folder of another version to compare it with; SIM_ARGS: see the top of the file
SIM_SRC ?= src
SIM = build/autotdp_sim.exe
$(SIM): tests/autotdp_sim.c tests/sim_fps.c tests/sim.h $(SIM_SRC)/autotdp.c $(SIM_SRC)/fps.c $(wildcard $(SIM_SRC)/foreground.c) $(SIM_SRC)/phawx.h
	@mkdir -p build
	$(CC) -O2 -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type \
		-DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -I$(SIM_SRC) -o $@ tests/autotdp_sim.c tests/sim_fps.c -luser32 -lgdi32

# what a Radeon or Arc card adds to AutoTDP's power reading (tests/gpu_power_test.c)
GPT = build/gpu_power_test.exe
$(GPT): tests/gpu_power_test.c src/gpu/amd.c src/gpu/intel.c src/power.c src/phawx.h
	@mkdir -p build
	for p in 0 1 2; do $(CC) -O1 -std=c11 -Wall -Wno-unused-function -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Isrc -DPART=$$p \
		-c -o build/gpt$$p.o $< || exit 1; done
	$(CC) -O1 -std=c11 -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Isrc -o $@ build/gpt0.o build/gpt1.o build/gpt2.o \
		-lsetupapi -lole32 -luuid

# Test clocks on made-up chips (tests/testclk_test.c)
TCT = build/testclk_test.exe
$(TCT): tests/testclk_test.c src/testclk.c src/undervolt.c src/uvlog.c src/phawx.h
	@mkdir -p build
	$(CC) -O1 -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type \
		-DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Isrc -o $@ $< src/undervolt.c src/uvlog.c -luser32 -lgdi32

# its loads and those of the undervolt test, for real (tests/loads_test.c)
LDT = build/loads_test.exe
$(LDT): tests/loads_test.c src/loads.c src/phawx.h
	@mkdir -p build
	$(CC) -Oz -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type \
		-DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Isrc -o $@ $< -luuid

# the Radeon and Intel display settings on made-up drivers (tests/display_test.c)
DPT = build/display_test.exe
$(DPT): tests/display_test.c src/gpu/amd_display.c src/gpu/intel_display.c src/phawx.h
	@mkdir -p build
	$(CC) -O1 -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type \
		-DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Isrc -c -o build/dpt.o src/gpu/intel_display.c -DWIN32_LEAN_AND_MEAN -include windows.h -DGetProcAddress=fake_proc
	$(CC) -O1 -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type \
		-DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Isrc -o $@ $< src/gpu/amd_display.c build/dpt.o -luser32 -lgdi32

# the screen's own rows and the modes that are added to it (tests/screen_test.c)
SCT = build/screen_test.exe
$(SCT): tests/screen_test.c src/sys/display.c src/phawx.h
	@mkdir -p build
	$(CC) -O1 -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type \
		-DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Isrc -o $@ $< -luser32 -lgdi32

WINERUN = $(if $(filter Windows_NT,$(OS)),,WINEDEBUG=-all wine )
sim: $(SIM) $(GPT) $(TCT) $(LDT) $(DPT) $(SCT)
	$(WINERUN)$(SIM) $(SIM_ARGS)
	$(WINERUN)$(GPT)
	$(WINERUN)$(TCT)
	$(WINERUN)$(LDT)
	$(WINERUN)$(DPT)
	$(WINERUN)$(SCT)

# the overlay's logic and the HID gamepads, with the real code on Windows' own functions
UITEST = build/test/ui_test.exe build/test/hotkeys_test.exe build/test/input_test.exe
$(UITEST): build/test/%_test.exe: tests/%_test.c $(wildcard src/*.c src/*.h)
	@mkdir -p build/test
	$(CC) -O1 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type \
		-Wno-unused-function -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Isrc -o $@ $< \
		$(if $(findstring ui_test,$<),src/undervolt.c src/uvlog.c src/sys/winlog.c) -luser32 -lgdi32 -lshell32 -ladvapi32 -lhid -lsetupapi

uitest: $(UITEST)
	$(WINERUN)build/test/ui_test.exe
	$(WINERUN)build/test/hotkeys_test.exe
	$(WINERUN)build/test/input_test.exe

# logic that does not need Windows, built and run with the host compiler:
# tests/logic_test.c (config, registry, session log) and tests/settings_test.c (phawx.ini)
# against tests/native/windows.h,
# and tests/hidpad_test.c (HID gamepad report parsing)
HOSTCC ?= gcc
TEST = build/logic_test
$(TEST): tests/logic_test.c tests/native/windows.h src/config.c src/registry.c src/sessionlog.c src/cpu/intel.c $(wildcard src/*.h)
	@mkdir -p build
	$(HOSTCC) -O1 -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
		-Itests/native -Isrc -o $@ $<

# tests/hw_test.c: the rows of these files, unchanged, on a registry, power plan and SMU in memory
HWTEST = build/hw_test
HWSRC = src/registry.c src/restore.c src/watch.c src/undervolt.c src/fans.c src/cpu/amd.c src/cpu/intel_tune.c src/sys/winpower.c src/sys/tweaks.c
$(HWTEST): tests/hw_test.c $(HWSRC) $(wildcard tests/native/*.h src/*.h src/cpu/*.h)
	@mkdir -p build
	$(HOSTCC) -O1 -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
		-Wno-cast-function-type -DMAX_CTLS=8192 -DMAX_CLK=64 -Itests/native -Isrc -o $@ tests/hw_test.c $(HWSRC)

SETTEST = build/test/settings_test
$(SETTEST): tests/settings_test.c tests/logic_test.c tests/native/windows.h src/config.c src/registry.c src/sessionlog.c $(wildcard src/*.h)
	@mkdir -p build/test
	$(HOSTCC) -O1 -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-function \
		-Itests/native -Isrc -o $@ $<

# the SMU's messages for each Ryzen (tests/smu_test.c)
SMUTEST = build/test/smu_test
$(SMUTEST): tests/smu_test.c src/cpu/smu.c src/cpu/smu.h src/phawx.h tests/native/windows.h
	@mkdir -p build/test
	$(HOSTCC) -O1 -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Itests/native -Isrc -o $@ $<

# what Windows' log says of the last sleeps, and who keeps the PC awake (tests/sleep_test.c)
SLEEPTEST = build/test/sleep_test
$(SLEEPTEST): tests/sleep_test.c src/sys/sleepfacts.c src/sys/requests.c src/sys/sleep.h src/phawx.h tests/native/windows.h
	@mkdir -p build/test
	$(HOSTCC) -O1 -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-function \
		-Itests/native -Isrc -Isrc/sys -o $@ $<

HIDTEST = build/test/hidpad_test
$(HIDTEST): tests/hidpad_test.c src/hidpad.h
	@mkdir -p build/test
	$(HOSTCC) -O2 -std=c11 -Wall -Wextra -o $@ $<

# who may change what runs as administrator, and the startup task (tests/win_test.c); as sim,
# under wine off Windows, in a prefix of its own because it registers a task
WINTEST = build/test/win_test.exe
WINTEST_PREFIX = $(CURDIR)/build/test/wine
$(WINTEST): tests/win_test.c src/util.c src/shell.c src/phawx.h
	@mkdir -p build/test
	$(CC) -O1 -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type \
		-Wno-unused-function -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Isrc -o $@ $< $(LIBS)

wintest: $(WINTEST)
	$(if $(filter Windows_NT,$(OS)),,WINEPREFIX=$(WINTEST_PREFIX) WINEDLLOVERRIDES='mscoree,mshtml=' WINEDEBUG=-all wine )$(WINTEST)

test: $(TEST) $(SETTEST) $(HWTEST) $(SMUTEST) $(SLEEPTEST) $(HIDTEST) wintest uitest
	$(TEST)
	$(SETTEST)
	$(HWTEST)
	$(SMUTEST)
	$(SLEEPTEST)
	$(HIDTEST)

# the built exe under wine on made-up hardware (tests/exe/README.md)
exetest: dist
	tests/exe/run.sh dist/PhawxON

version:
	@echo $(VERSION)

clean:
	rm -rf build dist

.PHONY: all plugins dist version clean sim test wintest uitest exetest
