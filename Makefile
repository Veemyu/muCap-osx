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

.PHONY: all test media scene monitor
all: $(BUILD)/tinyrec-probe

$(BUILD):
	mkdir -p "$@"

$(BUILD)/tinyrec-probe: $(SOURCES) src/probe.h src/metrics.h src/gl_capture.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SOURCES) $(LDFLAGS) -o "$@"

$(BUILD)/test-metrics: tests/test_metrics.c src/metrics.c src/metrics.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/test_metrics.c src/metrics.c -o "$@"

$(BUILD)/test-native-convert: tests/test_native_convert.c src/native_convert.c src/native_convert.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/test_native_convert.c src/native_convert.c -o "$@"

test: $(BUILD)/test-metrics $(BUILD)/test-native-convert
	$(BUILD)/test-metrics
	$(BUILD)/test-native-convert

PREFIX = deps/prefix/$(ARCH)
MEDIA_LIBS = $(PREFIX)/lib/libx264.a $(PREFIX)/lib/libavformat.a \
	$(PREFIX)/lib/libavcodec.a $(PREFIX)/lib/libswscale.a $(PREFIX)/lib/libavutil.a

media: $(BUILD)/tinyrec-media-probe

scene: $(BUILD)/motion-scene

monitor: $(BUILD)/cpu-monitor

$(BUILD)/cpu-monitor: probes/cpu_monitor.c src/metrics.c src/metrics.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) probes/cpu_monitor.c src/metrics.c \
		$(LDFLAGS) -lproc -o "$@"

$(BUILD)/motion-scene: probes/motion_scene.m src/metrics.c src/display_clock.c src/metrics.h src/display_clock.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) probes/motion_scene.m src/metrics.c src/display_clock.c \
		$(LDFLAGS) -framework Cocoa -o "$@"

$(BUILD)/tinyrec-media-probe: src/media_probe.c src/metrics.c src/gl_capture.c src/native_convert.c src/display_clock.c src/display_clock.h src/native_convert.h src/gl_capture.h src/metrics.h $(MEDIA_LIBS) | $(BUILD)
	$(CC) $(CPPFLAGS) -I$(PREFIX)/include $(CFLAGS) src/media_probe.c \
		src/metrics.c src/gl_capture.c src/native_convert.c src/display_clock.c $(MEDIA_LIBS) $(LDFLAGS) -lm -lpthread -o "$@"
