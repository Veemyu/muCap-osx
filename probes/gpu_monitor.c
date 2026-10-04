#include "metrics.h"
#include "diagnostic_csv.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char *keys[] = {
    "hardwareWaitTime", "hardwareSubmitWaitTime", "swapCompleteGLWaitTime",
    "clientGLWaitTime", "finishGLWaitTime", "textureWaitTime",
    "texturePageInWaitTime", "texturePageOutWaitTime",
    "freeCommandBufferGLWaitTime", "bufferSwapCount", "contextGLSwitchCount",
    "commandGLBytesPerSample", "dataGLBytesPerSample",
    "texturePageInBytesPerSample", "texturePageOutBytesPerSample",
    "surfacePageInBytesPerSample", "surfacePageOutBytesPerSample",
    "vramFreeBytes", "gartUsedBytes", "gartFreeBytes", "textureCount",
    "submitStamp", "lastReadStamp"
};
#define KEY_COUNT (sizeof(keys) / sizeof(keys[0]))

int main(int argc, char **argv)
{
    io_iterator_t iterator = IO_OBJECT_NULL;
    io_service_t service = IO_OBJECT_NULL, candidate;
    CFStringRef names[KEY_COUNT] = {NULL};
    unsigned warned[KEY_COUNT] = {0}, seconds, sample, i;
    uint64_t start;
    int result = 1;
    kern_return_t status;
    CFMutableDictionaryRef matching;
    tr_csv_writer writer;
    tr_csv_line line = {{0}, 0};
    unsigned writer_started = 0;
    CFTypeRef property = NULL;
    unsigned skipped = 0;
    if (argc != 2 || tr_parse_uint(argv[1], 1, 120, &seconds)) {
        fprintf(stderr, "Usage: gpu-monitor SECONDS\n");
        return 2;
    }
    matching = IOServiceMatching("IOAccelerator");
    if (!matching) {
        fprintf(stderr, "Cannot create GPU registry match\n");
        goto cleanup;
    }
    status = IOServiceGetMatchingServices(kIOMasterPortDefault, matching, &iterator);
    if (status != KERN_SUCCESS) {
        fprintf(stderr, "Cannot enumerate GPU registry services: %d\n", status);
        goto cleanup;
    }
    while ((candidate = IOIteratorNext(iterator))) {
        io_name_t name;
        status = IOObjectGetClass(candidate, name);
        if (status != KERN_SUCCESS) {
            fprintf(stderr, "Cannot inspect GPU registry class: %d\n", status);
            IOObjectRelease(candidate);
            goto cleanup;
        }
        if (!strcmp(name, "ATIRadeonX3000")) {
            service = candidate;
            break;
        }
        IOObjectRelease(candidate);
    }
    if (!service) {
        fprintf(stderr, "Expected Radeon accelerator registry service unavailable\n");
        goto cleanup;
    }
    for (i = 0; i < KEY_COUNT; ++i) {
        names[i] = CFStringCreateWithCString(NULL, keys[i], kCFStringEncodingASCII);
        if (!names[i]) {
            fprintf(stderr, "Cannot prepare GPU counter names\n");
            goto cleanup;
        }
    }
    if (tr_watchdog_start(seconds + 10)) goto cleanup;
    if (tr_csv_open(&writer)) goto cleanup;
    writer_started = 1;
#define APPEND(...) do { if (tr_csv_append(&line, __VA_ARGS__)) goto cleanup; } while (0)
    APPEND("elapsed_s,host_time_ns,sample_lateness_ms,sampling_skips");
    for (i = 0; i < KEY_COUNT; ++i)
        APPEND(",%s_raw", keys[i]);
    APPEND("\n");
    if (tr_csv_publish(&writer, &line)) goto cleanup;
    start = tr_now_ns();
    for (sample = 1; sample <= seconds; ++sample) {
        uint64_t now;
        if (tr_wait_until_ns(start + (uint64_t)sample * 1000000000))
            goto cleanup;
        property = IORegistryEntryCreateCFProperty(service, CFSTR("PerformanceStatistics"),
                                                   NULL, 0);
        now = tr_now_ns();
        {
            unsigned actual = (unsigned)((now - start) / 1000000000);
            if (actual > sample) {
                skipped += actual - sample;
                sample = actual;
                fprintf(stderr, "GPU diagnostic sampling deadline missed\n");
            }
        }
        if (!property || CFGetTypeID(property) != CFDictionaryGetTypeID()) {
            fprintf(stderr, "Radeon PerformanceStatistics unavailable or invalid\n");
            goto cleanup;
        }
        line.used = 0;
        APPEND("%.6f,%llu,%.3f,%u", (now - start) / 1e9, (unsigned long long)now,
               (now - start - (uint64_t)sample * 1000000000) / 1e6, skipped);
        for (i = 0; i < KEY_COUNT; ++i) {
            CFTypeRef number = CFDictionaryGetValue((CFDictionaryRef)property, names[i]);
            int64_t value;
            if (number && CFGetTypeID(number) == CFNumberGetTypeID() &&
                CFNumberGetValue((CFNumberRef)number, kCFNumberSInt64Type, &value) &&
                value >= 0) {
                APPEND(",%lld", (long long)value);
            } else {
                APPEND(",NA");
                if (!warned[i]) {
                    fprintf(stderr, "GPU counter missing/invalid: %s\n", keys[i]);
                    warned[i] = 1;
                }
            }
        }
        APPEND("\n");
        CFRelease(property);
        property = NULL;
        if (tr_csv_publish(&writer, &line)) goto cleanup;
    }
    result = skipped ? 1 : 0;
cleanup:
    if (property) CFRelease(property);
    if (writer_started && tr_csv_close(&writer)) result = 1;
    for (i = 0; i < KEY_COUNT; ++i)
        if (names[i]) CFRelease(names[i]);
    if (service) IOObjectRelease(service);
    if (iterator) IOObjectRelease(iterator);
    return result;
}
