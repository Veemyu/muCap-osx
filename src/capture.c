#include "metrics.h"
#include "probe.h"

#include <stdio.h>
#include <stdlib.h>

int tr_devices(void)
{
    CGDirectDisplayID displays[32];
    uint32_t count, i;
    CFArrayRef windows;
    CFIndex index;
    CGError status = CGGetActiveDisplayList(32, displays, &count);
    if (status != kCGErrorSuccess) {
        fprintf(stderr, "Display enumeration failed: %d\n", status);
        return -1;
    }
    for (i = 0; i < count; ++i)
        printf("display=%u native_width=%lu native_height=%lu main=%d\n",
               displays[i], (unsigned long)CGDisplayPixelsWide(displays[i]),
               (unsigned long)CGDisplayPixelsHigh(displays[i]),
               displays[i] == CGMainDisplayID());
    windows = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,
                                        kCGNullWindowID);
    if (!windows) {
        fprintf(stderr, "No Quartz GUI session/window list available\n");
        return -1;
    }
    for (index = 0; index < CFArrayGetCount(windows); ++index) {
        CFDictionaryRef entry = CFArrayGetValueAtIndex(windows, index);
        CFNumberRef number = CFDictionaryGetValue(entry, kCGWindowNumber);
        int32_t id = 0;
        if (number && CFNumberGetValue(number, kCFNumberSInt32Type, &id))
            printf("window=%u\n", (unsigned)id);
    }
    CFRelease(windows);
    return 0;
}

int tr_capture_probe(const tr_options *options)
{
    size_t bytes = (size_t)options->width * options->height * 4;
    unsigned char *pixels = calloc(1, bytes);
    double *snapshot = calloc(options->frames, sizeof(double));
    double *draw = calloc(options->frames, sizeof(double));
    double *combined = calloc(options->frames, sizeof(double));
    CGColorSpaceRef color = CGColorSpaceCreateDeviceRGB();
    CGContextRef context = NULL;
    uint64_t start = 0, finish, previous_hash = 0, changed = 0;
    unsigned frame, late = 0;
    int result = -1;
    if (!pixels || !snapshot || !draw || !combined || !color) {
        fprintf(stderr, "Capture allocation failed\n");
        goto cleanup;
    }
    context = CGBitmapContextCreate(pixels, options->width, options->height,
        8, options->width * 4, color,
        kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    if (!context) {
        fprintf(stderr, "Cannot create BGRA capture context\n");
        goto cleanup;
    }
    CGContextSetInterpolationQuality(context, kCGInterpolationLow);
    printf("capture_source=%s source_id=%u output=%ux%u target_fps=%u "
           "native_display=%lux%lu acceleration=coregraphics-unspecified\n",
           options->window ? "window" : "display",
           options->window ? options->window : options->display,
           options->width, options->height, options->fps,
           (unsigned long)CGDisplayPixelsWide(options->display),
           (unsigned long)CGDisplayPixelsHigh(options->display));
    start = tr_now_ns();
    for (frame = 0; frame < options->frames; ++frame) {
        uint64_t begin, acquired, hash = UINT64_C(14695981039346656037);
        size_t offset;
        CGImageRef image;
        if (tr_wait_until_ns(start + (uint64_t)frame * 1000000000 / options->fps))
            goto cleanup;
        begin = tr_now_ns();
        if (options->window)
            image = CGWindowListCreateImage(CGRectNull,
                kCGWindowListOptionIncludingWindow, options->window,
                kCGWindowImageBoundsIgnoreFraming);
        else
            image = CGDisplayCreateImage(options->display);
        acquired = tr_now_ns();
        if (!image) {
            fprintf(stderr, "Capture failed at frame %u (GUI session/source?)\n",
                    frame);
            goto cleanup;
        }
        CGContextClearRect(context, CGRectMake(0, 0, options->width, options->height));
        CGContextDrawImage(context,
            CGRectMake(0, 0, options->width, options->height), image);
        CGImageRelease(image);
        finish = tr_now_ns();
        snapshot[frame] = (acquired - begin) / 1e6;
        draw[frame] = (finish - acquired) / 1e6;
        combined[frame] = (finish - begin) / 1e6;
        if (finish > start + (uint64_t)(frame + 1) * 1000000000 / options->fps)
            ++late;
        for (offset = 0; offset < bytes; offset += 64) {
            hash ^= pixels[offset];
            hash *= UINT64_C(1099511628211);
        }
        if (frame && hash != previous_hash)
            ++changed;
        previous_hash = hash;
    }
    finish = tr_now_ns();
    tr_report("snapshot", snapshot, options->frames, finish - start);
    tr_report("materialize-scale-bgra", draw, options->frames, finish - start);
    tr_report("capture-total", combined, options->frames, finish - start);
    printf("late_frames=%u sampled_changed_frames=%llu "
           "unique_frames_not_proven=1 images_saved=0\n",
           late, (unsigned long long)changed);
    result = 0;
cleanup:
    if (context)
        CGContextRelease(context);
    if (color)
        CGColorSpaceRelease(color);
    free(combined);
    free(draw);
    free(snapshot);
    free(pixels);
    return result;
}
