#include "metrics.h"
#include "probe.h"
#include "gl_capture.h"

#include <OpenGL/OpenGL.h>
#include <OpenGL/gl.h>
#include <stdio.h>
#include <stdlib.h>

int tr_frontbuffer_probe(const tr_options *options)
{
    size_t width = CGDisplayPixelsWide(options->display);
    size_t height = CGDisplayPixelsHigh(options->display);
    size_t bytes = width * height * 4;
    unsigned char *reference = NULL;
    tr_gl_capture capture = {.context = NULL};
    CGColorSpaceRef color = NULL;
    CGContextRef bitmap = NULL;
    CGImageRef image = NULL;
    double *samples = calloc(options->frames, sizeof(double));
    unsigned frame;
    uint64_t start, differences[2] = {0, 0}, variation = 0;
    size_t x, y, c;
    int result = -1;
    if (!width || !height || !samples) {
        fprintf(stderr, "Invalid display/frontbuffer allocation\n");
        goto cleanup;
    }
    reference = malloc(bytes);
    color = CGColorSpaceCreateDeviceRGB();
    if (!reference || !color) {
        fprintf(stderr, "Frontbuffer allocation failed\n");
        goto cleanup;
    }
    if (tr_gl_capture_open(&capture, options->display, options->texture) ||
        tr_gl_capture_read(&capture))
        goto cleanup;
    bitmap = CGBitmapContextCreate(reference, width, height, 8, width * 4, color,
        kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    image = CGDisplayCreateImage(options->display);
    if (!bitmap || !image) {
        fprintf(stderr, "Cannot create independent CoreGraphics reference\n");
        goto cleanup;
    }
    CGContextDrawImage(bitmap, CGRectMake(0, 0, width, height), image);
    for (y = 0; y < height; ++y)
        for (x = 0; x < width; ++x)
            for (c = 0; c < 3; ++c) {
                int a = reference[(y * width + x) * 4 + c];
                int b = capture.pixels[y * capture.stride + x * 4 + c];
                int flipped = capture.pixels[
                    (height - y - 1) * capture.stride + x * 4 + c];
                differences[0] += abs(a - b);
                differences[1] += abs(a - flipped);
                variation += abs(a - reference[c]);
            }
    printf("frontbuffer_renderer=%s native=%lux%lu "
           "reference_mean_abs_error=%.3f flipped_mean_abs_error=%.3f "
           "reference_variation=%.3f no_display_capture_called=1\n",
           glGetString(GL_RENDERER), (unsigned long)width, (unsigned long)height,
           differences[0] / (double)(width * height * 3),
           differences[1] / (double)(width * height * 3),
           variation / (double)(width * height * 3));
    if ((differences[0] > width * height * 3 * 2 &&
         differences[1] > width * height * 3 * 2) ||
        variation < width * height * 3) {
        fprintf(stderr, "Frontbuffer does not verify against a non-flat desktop; "
                        "capture backend rejected\n");
        goto cleanup;
    }
    start = tr_now_ns();
    for (frame = 0; frame < options->frames; ++frame) {
        uint64_t begin = tr_now_ns();
        if (tr_gl_capture_read(&capture))
            goto cleanup;
        samples[frame] = (tr_now_ns() - begin) / 1e6;
    }
    tr_report("verified-desktop-frontbuffer-readback", samples, options->frames,
              tr_now_ns() - start);
    printf("static_desktop_reference_verified=1 gameplay_capture_verified=0\n");
    result = 0;
cleanup:
    if (image) CGImageRelease(image);
    if (bitmap) CGContextRelease(bitmap);
    if (color) CGColorSpaceRelease(color);
    tr_gl_capture_close(&capture);
    free(samples);
    free(reference);
    return result;
}
