CC = clang
ARCH ?= native
SDK ?=
BUILD = build/$(ARCH)
CPPFLAGS += -Isrc
CFLAGS ?= -O2 -g
CFLAGS += -std=c99 -Wall -Wextra -Werror
LDFLAGS += -framework ApplicationServices -framework OpenGL -framework OpenCL -framework CoreVideo
ifneq ($(ARCH),native)
CFLAGS += -arch $(ARCH) -mmacosx-version-min=10.6
LDFLAGS += -arch $(ARCH) -mmacosx-version-min=10.6
endif
ifeq ($(ARCH),i386)
CFLAGS += -msse2
endif
ifneq ($(SDK),)
CFLAGS += -isysroot $(SDK)
LDFLAGS += -isysroot $(SDK)
endif
SOURCES = src/main.c src/metrics.c src/capture.c src/gpu.c src/frontbuffer.c src/gl_capture.c
X86_TARGET = $(filter i386 x86_64,$(ARCH))
ifeq ($(ARCH),native)
X86_TARGET = $(filter x86_64% i386%,$(shell $(CC) -dumpmachine))
endif
ifneq ($(X86_TARGET),)
CPPFLAGS += -DTR_HAVE_VEX_CONVERT=1
VEX_OBJECT = $(BUILD)/native-convert-vex.o $(BUILD)/native-convert-vex-row.o
VEX_FORMAT = $(if $(filter i386%,$(X86_TARGET)),macho32,macho64)
endif

.PHONY: all test media scene monitor gpu-monitor pacing-probe
all: $(BUILD)/tinyrec-probe

$(BUILD)/native-convert-vex.o: src/native_convert.c src/native_convert.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) \
		-DTR_NATIVE_CONVERT_ENTRY=tr_native_i420_vex -DTR_NATIVE_CONVERT_VEX=1 \
		-c src/native_convert.c -o "$@"

$(BUILD)/native-convert-vex-row.o: src/native_convert_vex.asm | $(BUILD)
	deps/tools/bin/nasm -f $(VEX_FORMAT) src/native_convert_vex.asm -o "$@"

$(BUILD):
	mkdir -p "$@"

$(BUILD)/tinyrec-probe: $(SOURCES) src/probe.h src/metrics.h src/gl_capture.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SOURCES) $(LDFLAGS) -o "$@"

$(BUILD)/test-metrics: tests/test_metrics.c src/metrics.c src/metrics.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/test_metrics.c src/metrics.c -o "$@"

$(BUILD)/test-native-convert: tests/test_native_convert.c src/native_convert.c src/native_convert.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/test_native_convert.c src/native_convert.c -o "$@"

$(BUILD)/test-diagnostic-csv: tests/test_diagnostic_csv.c src/diagnostic_csv.c src/diagnostic_csv.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/test_diagnostic_csv.c src/diagnostic_csv.c -o "$@"

$(BUILD)/test-pacing: tests/test_pacing.c src/pacing.c src/pacing.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/test_pacing.c src/pacing.c -o "$@"

test: $(BUILD)/test-metrics $(BUILD)/test-native-convert $(BUILD)/test-diagnostic-csv $(BUILD)/test-pacing
	$(BUILD)/test-metrics
	$(BUILD)/test-native-convert
	$(BUILD)/test-diagnostic-csv
	$(BUILD)/test-pacing

PREFIX = deps/prefix/$(ARCH)
MEDIA_LIBS = $(PREFIX)/lib/libx264.a $(PREFIX)/lib/libavformat.a \
	$(PREFIX)/lib/libavcodec.a $(PREFIX)/lib/libswscale.a $(PREFIX)/lib/libavutil.a

.PHONY: test-vex
ifneq ($(X86_TARGET),)
$(BUILD)/test-native-vex: tests/test_native_convert.c src/native_convert.c src/native_convert.h $(VEX_OBJECT) $(PREFIX)/lib/libavutil.a | $(BUILD)
	$(CC) $(CPPFLAGS) -I$(PREFIX)/include $(CFLAGS) -DTR_TEST_VEX_CONVERT=1 \
		tests/test_native_convert.c src/native_convert.c $(VEX_OBJECT) \
		$(PREFIX)/lib/libavutil.a -lm -lpthread -o "$@"

test-vex: $(BUILD)/test-native-vex
	$(BUILD)/test-native-vex
else
test-vex:
	@printf '%s\n' "VEX converter tests require an Intel target" >&2
	@exit 2
endif

media: $(BUILD)/tinyrec-media-probe

scene: $(BUILD)/motion-scene

monitor: $(BUILD)/cpu-monitor

gpu-monitor: $(BUILD)/gpu-monitor

PACING_APP = $(BUILD)/frame-pacing.app
PACING_OFF_APP = $(BUILD)/frame-pacing-no-coalescing.app

pacing-probe: $(PACING_APP)/Contents/MacOS/frame-pacing $(PACING_APP)/Contents/Info.plist \
	$(PACING_OFF_APP)/Contents/MacOS/frame-pacing $(PACING_OFF_APP)/Contents/Info.plist

$(PACING_APP)/Contents/MacOS/frame-pacing: probes/frame_pacing/native_demo.m src/display_clock.c src/display_clock.h src/pacing.c src/pacing.h src/metrics.c src/metrics.h | $(BUILD)
	mkdir -p "$(PACING_APP)/Contents/MacOS"
	$(CC) $(CPPFLAGS) $(CFLAGS) probes/frame_pacing/native_demo.m src/display_clock.c \
		src/pacing.c src/metrics.c $(LDFLAGS) -framework Cocoa -o "$@"

$(PACING_APP)/Contents/Info.plist: probes/frame_pacing/Info.plist | $(BUILD)
	mkdir -p "$(PACING_APP)/Contents"
	cp "$<" "$@"

$(PACING_OFF_APP)/Contents/MacOS/frame-pacing: $(PACING_APP)/Contents/MacOS/frame-pacing
	mkdir -p "$(PACING_OFF_APP)/Contents/MacOS"
	cp "$<" "$@"

$(PACING_OFF_APP)/Contents/Info.plist: probes/frame_pacing/Info.plist | $(BUILD)
	mkdir -p "$(PACING_OFF_APP)/Contents"
	cp "$<" "$@"
	/usr/libexec/PlistBuddy -c "Set :CFBundleIdentifier io.github.Veemyu.mucap.frame-pacing.no-coalescing" "$@"
	/usr/libexec/PlistBuddy -c "Set :CGDisableCoalescedUpdates true" "$@"

$(BUILD)/gpu-monitor: probes/gpu_monitor.c src/metrics.c src/metrics.h src/diagnostic_csv.c src/diagnostic_csv.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) probes/gpu_monitor.c src/metrics.c src/diagnostic_csv.c \
		$(LDFLAGS) -framework IOKit -o "$@"

$(BUILD)/cpu-monitor: probes/cpu_monitor.c src/metrics.c src/metrics.h src/diagnostic_csv.c src/diagnostic_csv.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) probes/cpu_monitor.c src/metrics.c src/diagnostic_csv.c \
		$(LDFLAGS) -lproc -o "$@"

$(BUILD)/motion-scene: probes/motion_scene.m src/metrics.c src/display_clock.c src/pacing.c src/pacing.h src/metrics.h src/display_clock.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) probes/motion_scene.m src/metrics.c src/display_clock.c src/pacing.c \
		$(LDFLAGS) -framework Cocoa -o "$@"

$(BUILD)/tinyrec-media-probe: src/media_probe.c src/metrics.c src/gl_capture.c src/native_convert.c src/display_clock.c src/pacing.c src/pacing.h src/display_clock.h src/native_convert.h src/gl_capture.h src/metrics.h $(MEDIA_LIBS) $(VEX_OBJECT) | $(BUILD)
	$(CC) $(CPPFLAGS) -I$(PREFIX)/include $(CFLAGS) src/media_probe.c \
		src/metrics.c src/gl_capture.c src/native_convert.c src/display_clock.c src/pacing.c $(VEX_OBJECT) $(MEDIA_LIBS) $(LDFLAGS) -lm -lpthread -o "$@"
