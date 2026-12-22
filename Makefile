CC      ?= x86_64-w64-mingw32-gcc
WINDRES ?= x86_64-w64-mingw32-windres
ifeq ($(CC),cc)
CC = x86_64-w64-mingw32-gcc
endif

VERSION := $(shell sed -n 's/^\#define PH_VERSION *"\(.*\)"/\1/p' src/version.h)

CFLAGS  = -Os -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
          -Wno-cast-function-type -ffunction-sections \
          -fno-stack-protector -flto=auto -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -Isrc -Iplugins/sdk
LDFLAGS = -s -flto=auto -mwindows -municode -Wl,--gc-sections -Wl,--nxcompat -Wl,--dynamicbase -Wl,--high-entropy-va
LIBS    = -luser32 -lgdi32 -lshell32 -ladvapi32 -lpowrprof -lhid -lsetupapi -ldwmapi -lole32 -loleaut32 -luuid -lmsimg32 -lversion

SRC  = $(wildcard src/*.c src/hw/*.c src/cpu/*.c src/gpu/*.c src/sys/*.c)
OBJ  = $(patsubst src/%.c,build/%.o,$(SRC)) build/phawx.res.o
OUT  = build/PhawxON.exe

# plugins/<name>/<name>.c (+ <name>.rc) -> build/plugins/<name>/<name>.dll
PLUGIN_NAMES = ryzenadj example rogally legiongo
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

# the zip ships the RyzenAdj and device plugins (off until turned on) and the SDK, with the
# plugin guide as sdk/PLUGINS.md
dist: $(OUT) $(PLUGINS)
	@grep -q 'assemblyIdentity.*version="$(VERSION).0"' res/phawx.manifest || \
		{ echo "res/phawx.manifest does not carry version $(VERSION).0 from src/version.h" >&2; exit 1; }
	@rm -rf dist/PhawxON
	@mkdir -p dist/PhawxON/plugins/ryzenadj dist/PhawxON/plugins/rogally dist/PhawxON/plugins/legiongo \
		dist/PhawxON/plugins/PawnIO/modules dist/PhawxON/sdk
	cp $(OUT) README.md LICENSE dist/PhawxON/
	cp build/plugins/ryzenadj/ryzenadj.dll dist/PhawxON/plugins/ryzenadj/
	cp build/plugins/rogally/rogally.dll dist/PhawxON/plugins/rogally/
	cp build/plugins/legiongo/legiongo.dll dist/PhawxON/plugins/legiongo/
	cp plugins/PawnIO/modules/*.bin plugins/PawnIO/modules/README.md plugins/PawnIO/modules/COPYING dist/PhawxON/plugins/PawnIO/modules/
	cp plugins/sdk/phawx_plugin.h plugins/example/example.c plugins/example/example.rc docs/PLUGINS.md dist/PhawxON/sdk/
	cd dist && rm -f PhawxON-$(VERSION).zip && zip -qr PhawxON-$(VERSION).zip PhawxON

# AutoTDP against a simulated handheld (tests/autotdp_sim.c); off Windows it runs under wine
SIM = build/autotdp_sim.exe
$(SIM): tests/autotdp_sim.c src/autotdp.c src/phawx.h
	@mkdir -p build
	$(CC) -O2 -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type \
		-DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Isrc -o $@ $< -luser32

# the overlay's logic and the HID gamepads, with the real code on Windows' own functions
WINTEST = build/test/ui_test.exe build/test/input_test.exe
build/test/%_test.exe: tests/%_test.c $(wildcard src/*.c src/*.h)
	@mkdir -p build/test
	$(CC) -O1 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type \
		-Wno-unused-function -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Isrc -o $@ $< \
		-luser32 -lgdi32 -lshell32 -ladvapi32 -lhid -lsetupapi

RUN = $(if $(filter Windows_NT,$(OS)),,WINEDEBUG=-all wine )
sim: $(SIM) $(WINTEST)
	$(RUN)$(SIM)
	$(RUN)build/test/ui_test.exe
	$(RUN)build/test/input_test.exe

# logic that does not need Windows, built and run with the host compiler:
# tests/logic_test.c (config, registry, session log) and tests/settings_test.c (phawx.ini)
# against tests/native/windows.h,
# and tests/hidpad_test.c (HID gamepad report parsing)
HOSTCC ?= gcc
TEST = build/logic_test
$(TEST): tests/logic_test.c tests/native/windows.h src/config.c src/registry.c src/sessionlog.c $(wildcard src/*.h)
	@mkdir -p build
	$(HOSTCC) -O1 -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
		-Itests/native -Isrc -o $@ $<

SETTEST = build/test/settings_test
$(SETTEST): tests/settings_test.c tests/logic_test.c tests/native/windows.h src/config.c src/registry.c src/sessionlog.c $(wildcard src/*.h)
	@mkdir -p build/test
	$(HOSTCC) -O1 -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-function \
		-Itests/native -Isrc -o $@ $<

HIDTEST = build/test/hidpad_test
$(HIDTEST): tests/hidpad_test.c src/hidpad.h
	@mkdir -p build/test
	$(HOSTCC) -O2 -std=c11 -Wall -Wextra -o $@ $<

test: $(TEST) $(SETTEST) $(HIDTEST)
	$(TEST)
	$(SETTEST)
	$(HIDTEST)

# the built exe under wine on made-up hardware (tests/exe/README.md)
exetest: dist
	tests/exe/run.sh dist/PhawxON

version:
	@echo $(VERSION)

clean:
	rm -rf build dist

.PHONY: all plugins dist version clean sim test exetest
