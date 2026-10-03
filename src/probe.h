#ifndef TINYREC_PROBE_H
#define TINYREC_PROBE_H

#include <ApplicationServices/ApplicationServices.h>

typedef struct {
    unsigned width, height, frames, fps, timeout, texture;
    CGDirectDisplayID display;
    CGWindowID window;
} tr_options;

int tr_devices(void);
int tr_capture_probe(const tr_options *options);
int tr_gpu_probe(const tr_options *options);
int tr_compute_probe(const tr_options *options);
int tr_frontbuffer_probe(const tr_options *options);

#endif
