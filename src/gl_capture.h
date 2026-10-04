#ifndef TINYREC_GL_CAPTURE_H
#define TINYREC_GL_CAPTURE_H

#include <ApplicationServices/ApplicationServices.h>
#include <OpenGL/OpenGL.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    CGLContextObj context;
    CGDirectDisplayID display;
    size_t width, height, stride;
    uint8_t *pixels;
    GLuint texture;
    GLuint texture2;
    GLuint texture3;
    GLuint copy_fbo, copy_texture;
    unsigned refresh_drawable;
    unsigned reuse_state;
    unsigned direct_blit;
    GLuint pbos[2];
    unsigned pending[3];
    uint64_t timestamps[3];
    uint64_t geometry_ns, transfer_ns, reads;
    uint64_t submit_ns, map_ns, copy_ns;
    uint64_t refresh_ns, gpu_copy_ns, readback_ns;
} tr_gl_capture;

int tr_gl_extension_supported(const char *list, const char *name);
int tr_gl_capture_open(tr_gl_capture *capture, CGDirectDisplayID display,
                        unsigned shared_texture);
int tr_gl_capture_read(tr_gl_capture *capture);
int tr_gl_capture_submit(tr_gl_capture *capture, unsigned slot, uint64_t timestamp);
int tr_gl_capture_take(tr_gl_capture *capture, unsigned slot, uint8_t *destination,
                       size_t stride, unsigned top_down, uint64_t *timestamp);
void tr_gl_capture_close(tr_gl_capture *capture);

#endif
