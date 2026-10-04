#include "gl_capture.h"
#include "metrics.h"

#include <OpenGL/gl.h>
#include <OpenGL/glext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int tr_gl_extension_supported(const char *list, const char *name)
{
    size_t length = strlen(name);
    const char *match = list;
    if (!list)
        return 0;
    while ((match = strstr(match, name))) {
        if ((match == list || match[-1] == ' ') &&
            (!match[length] || match[length] == ' '))
            return 1;
        match += length;
    }
    return 0;
}

void tr_gl_capture_close(tr_gl_capture *capture)
{
    if (capture->context) {
        CGLSetCurrentContext(capture->context);
        glFinish();
        if (capture->texture)
            glDeleteTextures(1, &capture->texture);
        if (capture->texture2)
            glDeleteTextures(1, &capture->texture2);
        if (capture->texture3)
            glDeleteTextures(1, &capture->texture3);
        glDeleteFramebuffersEXT(1, &capture->copy_fbo);
        glDeleteTextures(1, &capture->copy_texture);
        glDeleteBuffers(2, capture->pbos);
        CGLClearDrawable(capture->context);
        CGLSetCurrentContext(NULL);
        CGLDestroyContext(capture->context);
    }
    free(capture->pixels);
    memset(capture, 0, sizeof(*capture));
}

static void fbo_draw_state(size_t width, size_t height)
{
    glViewport(0, 0, width, height);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, width, 0, height, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_DITHER);
    glDisable(GL_CULL_FACE);
    glEnable(GL_TEXTURE_RECTANGLE_ARB);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
}

int tr_gl_capture_open(tr_gl_capture *capture, CGDirectDisplayID display,
                        unsigned shared_texture)
{
    CGLPixelFormatAttribute attributes[] = {
        kCGLPFAFullScreen, kCGLPFADisplayMask, 0,
        (CGLPixelFormatAttribute)0
    };
    CGLPixelFormatObj format = NULL;
    GLint formats;
    CGLError status;
    GLint swap_interval;
    void *pixels = NULL;
    memset(capture, 0, sizeof(*capture));
    capture->refresh_drawable = 1;
    capture->reuse_state = shared_texture == 6;
    capture->direct_blit = shared_texture == 7;
    capture->display = display;
    capture->width = CGDisplayPixelsWide(display);
    capture->height = CGDisplayPixelsHigh(display);
    if (!capture->width || !capture->height ||
        capture->width > 8192 || capture->height > 8192) {
        fprintf(stderr, "Invalid GL capture display geometry\n");
        return -1;
    }
    capture->stride = (capture->width * 4 + 63) & ~(size_t)63;
    if (posix_memalign(&pixels, 64,
                       capture->stride * capture->height *
                       (shared_texture == 4 ? 3 : shared_texture == 3 ? 2 : 1))) {
        fprintf(stderr, "Cannot allocate aligned GL readback buffer\n");
        goto fail;
    }
    capture->pixels = pixels;
    attributes[2] = (CGLPixelFormatAttribute)CGDisplayIDToOpenGLDisplayMask(display);
    status = CGLChoosePixelFormat(attributes, &format, &formats);
    if (status != kCGLNoError) {
        fprintf(stderr, "Legacy GL capture pixel format failed: %d\n", status);
        goto fail;
    }
    status = CGLCreateContext(format, NULL, &capture->context);
    CGLDestroyPixelFormat(format);
    if (status != kCGLNoError) {
        fprintf(stderr, "Legacy GL capture context failed: %d\n", status);
        goto fail;
    }
    status = CGLSetCurrentContext(capture->context);
    if (status != kCGLNoError) {
        fprintf(stderr, "Legacy GL current context failed: %d\n", status);
        goto fail;
    }
    /* The newer OnDisplay API rejects the historical shared readback drawable. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    status = CGLSetFullScreen(capture->context);
#pragma clang diagnostic pop
    if (status != kCGLNoError) {
        fprintf(stderr, "Legacy GL capture drawable failed: %d\n", status);
        goto fail;
    }
    glReadBuffer(GL_FRONT);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glPixelStorei(GL_PACK_ROW_LENGTH, capture->stride / 4);
    if (shared_texture == 1 || shared_texture == 3 || shared_texture == 4) {
        unsigned i, count = shared_texture == 4 ? 3 : shared_texture == 3 ? 2 : 1;
        GLuint textures[3] = {0, 0, 0};
        const char *extensions = (const char *)glGetString(GL_EXTENSIONS);
        if (!tr_gl_extension_supported(extensions, "GL_APPLE_texture_range") ||
            !tr_gl_extension_supported(extensions, "GL_APPLE_client_storage") ||
            !tr_gl_extension_supported(extensions, "GL_ARB_texture_rectangle")) {
            fprintf(stderr, "Requested Apple shared-texture extensions unavailable\n");
            goto fail;
        }
        memset(capture->pixels, 0, capture->stride * capture->height * count);
        glGenTextures(count, textures);
        capture->texture = textures[0];
        capture->texture2 = textures[1];
        capture->texture3 = textures[2];
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, capture->stride / 4);
        glPixelStorei(GL_UNPACK_CLIENT_STORAGE_APPLE, GL_TRUE);
        glTextureRangeAPPLE(GL_TEXTURE_RECTANGLE_ARB, capture->stride * capture->height * count,
                            capture->pixels);
        for (i = 0; i < count; ++i) {
            glBindTexture(GL_TEXTURE_RECTANGLE_ARB, textures[i]);
            glTexParameteri(GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_STORAGE_HINT_APPLE,
                             GL_STORAGE_SHARED_APPLE);
            glTexImage2D(GL_TEXTURE_RECTANGLE_ARB, 0, GL_RGBA, capture->width,
                capture->height, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV,
                capture->pixels + i * capture->stride * capture->height);
        }
        glPixelStorei(GL_UNPACK_CLIENT_STORAGE_APPLE, GL_FALSE);
    } else if (shared_texture == 2 || shared_texture == 5 || shared_texture == 6 ||
               shared_texture == 7) {
        unsigned i;
        if (!tr_gl_extension_supported((const char *)glGetString(GL_EXTENSIONS),
                                        "GL_ARB_pixel_buffer_object")) {
            fprintf(stderr, "Requested asynchronous PBO extension unavailable\n");
            goto fail;
        }
        glGenBuffers(2, capture->pbos);
        for (i = 0; i < 2; ++i) {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, capture->pbos[i]);
            glBufferData(GL_PIXEL_PACK_BUFFER, capture->stride * capture->height,
                          NULL, GL_STREAM_READ);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        if (shared_texture == 5 || shared_texture == 6 || shared_texture == 7) {
            if (!tr_gl_extension_supported((const char *)glGetString(GL_EXTENSIONS),
                                            "GL_EXT_framebuffer_object") ||
                (!capture->direct_blit &&
                 !tr_gl_extension_supported((const char *)glGetString(GL_EXTENSIONS),
                                             "GL_ARB_texture_rectangle"))) {
                fprintf(stderr, "Private-FBO copy extensions unavailable\n");
                goto fail;
            }
            if (capture->direct_blit &&
                !tr_gl_extension_supported((const char *)glGetString(GL_EXTENSIONS),
                                            "GL_EXT_framebuffer_blit")) {
                fprintf(stderr, "Requested desktop framebuffer blit extension unavailable\n");
                goto fail;
            }
            if (!capture->direct_blit) {
                glGenTextures(1, &capture->texture);
                glBindTexture(GL_TEXTURE_RECTANGLE_ARB, capture->texture);
                glTexParameteri(GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexImage2D(GL_TEXTURE_RECTANGLE_ARB, 0, GL_RGBA8, capture->width,
                             capture->height, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
                glTexParameteri(GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            }
            glGenTextures(1, &capture->copy_texture);
            glBindTexture(GL_TEXTURE_2D, capture->copy_texture);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, capture->width,
                         capture->height, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
            glGenFramebuffersEXT(1, &capture->copy_fbo);
            glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, capture->copy_fbo);
            glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT,
                                      GL_TEXTURE_2D, capture->copy_texture, 0);
            if (glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) != GL_FRAMEBUFFER_COMPLETE_EXT) {
                fprintf(stderr, "Private-FBO capture target incomplete\n");
                goto fail;
            }
            glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
            if (capture->reuse_state)
                fbo_draw_state(capture->width, capture->height);
        }
    }
    if (glGetError() != GL_NO_ERROR) {
        fprintf(stderr, "Legacy GL readback setup failed\n");
        goto fail;
    }
    status = CGLGetParameter(capture->context, kCGLCPSwapInterval, &swap_interval);
    if (status != kCGLNoError) {
        fprintf(stderr, "Cannot query capture swap interval: %d\n", status);
        goto fail;
    }
    printf("capture_backend=legacy-cgl renderer=%s native=%lux%lu "
           "display_exclusive=0 row_order=bottom-up transfer=%s swap_interval=%d\n",
           glGetString(GL_RENDERER), (unsigned long)capture->width,
           (unsigned long)capture->height,
           shared_texture == 7 ? "gpu-blit-fbo-pbo" :
           shared_texture == 6 ? "gpu-copy-fbo-state-pbo" :
           shared_texture == 5 ? "gpu-copy-fbo-pbo" :
           shared_texture == 4 ? "triple-shared-texture" :
           shared_texture == 3 ? "double-shared-texture" :
           shared_texture == 2 ? "double-pbo" :
           shared_texture == 1 ? "apple-shared-texture" : "read-pixels", swap_interval);
    return 0;
fail:
    tr_gl_capture_close(capture);
    return -1;
}

int tr_gl_capture_read(tr_gl_capture *capture)
{
    GLenum status;
    uint64_t begin = tr_now_ns(), checked;
    if (capture->pbos[0]) {
        uint64_t timestamp;
        if (tr_gl_capture_submit(capture, 0, begin))
            return -1;
        return tr_gl_capture_take(capture, 0, capture->pixels, capture->stride, 0,
                                   &timestamp);
    }
    if (!capture->context ||
        CGDisplayPixelsWide(capture->display) != capture->width ||
        CGDisplayPixelsHigh(capture->display) != capture->height) {
        fprintf(stderr, "GL capture display changed; restart the probe\n");
        return -1;
    }
    checked = tr_now_ns();
    capture->geometry_ns += checked - begin;
    if (capture->refresh_drawable) {
        CGLError status = CGLClearDrawable(capture->context);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        if (status == kCGLNoError)
            status = CGLSetFullScreen(capture->context);
#pragma clang diagnostic pop
        if (status != kCGLNoError) {
            fprintf(stderr, "Desktop drawable refresh failed: %d\n", status);
            return -1;
        }
        glReadBuffer(GL_FRONT);
    }
    if (capture->texture) {
        glBindTexture(GL_TEXTURE_RECTANGLE_ARB, capture->texture);
        glCopyTexSubImage2D(GL_TEXTURE_RECTANGLE_ARB, 0, 0, 0, 0, 0,
                            capture->width, capture->height);
        glFlush();
        glGetTexImage(GL_TEXTURE_RECTANGLE_ARB, 0, GL_BGRA,
                      GL_UNSIGNED_INT_8_8_8_8_REV, capture->pixels);
    } else
        glReadPixels(0, 0, capture->width, capture->height, GL_BGRA,
                     GL_UNSIGNED_INT_8_8_8_8_REV, capture->pixels);
    status = glGetError();
    if (status != GL_NO_ERROR) {
        fprintf(stderr, "Legacy GL frontbuffer read failed: 0x%x\n", status);
        return -1;
    }
    capture->transfer_ns += tr_now_ns() - checked;
    ++capture->reads;
    return 0;
}

int tr_gl_capture_submit(tr_gl_capture *capture, unsigned slot, uint64_t timestamp)
{
    uint64_t begin = tr_now_ns(), checked, stage;
    GLenum error;
    GLuint texture = slot == 2 ? capture->texture3 : slot == 1 ? capture->texture2 : capture->texture;
    unsigned pbo = slot < 2 ? capture->pbos[slot] : 0;
    if (slot > 2 || (!pbo && !texture) ||
        capture->pending[slot]) {
        fprintf(stderr, "Invalid/reused asynchronous readback slot\n");
        return -1;
    }
    if (CGDisplayPixelsWide(capture->display) != capture->width ||
        CGDisplayPixelsHigh(capture->display) != capture->height) {
        fprintf(stderr, "PBO capture display changed; restart recording\n");
        return -1;
    }
    checked = tr_now_ns();
    capture->geometry_ns += checked - begin;
    stage = checked;
    if (capture->refresh_drawable) {
        CGLError status;
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
        status = CGLClearDrawable(capture->context);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        if (status == kCGLNoError)
            status = CGLSetFullScreen(capture->context);
#pragma clang diagnostic pop
        if (status != kCGLNoError) {
            fprintf(stderr, "Asynchronous desktop drawable refresh failed: %d\n", status);
            return -1;
        }
        glReadBuffer(GL_FRONT);
    }
    capture->refresh_ns += tr_now_ns() - stage;
    stage = tr_now_ns();
    if (capture->direct_blit) {
        glBindFramebufferEXT(GL_READ_FRAMEBUFFER_EXT, 0);
        glReadBuffer(GL_FRONT);
        glBindFramebufferEXT(GL_DRAW_FRAMEBUFFER_EXT, capture->copy_fbo);
        glDrawBuffer(GL_COLOR_ATTACHMENT0_EXT);
        glBlitFramebufferEXT(0, 0, capture->width, capture->height,
                             0, 0, capture->width, capture->height,
                             GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, capture->copy_fbo);
        glReadBuffer(GL_COLOR_ATTACHMENT0_EXT);
    } else if (capture->copy_fbo) {
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
        glReadBuffer(GL_FRONT);
        glBindTexture(GL_TEXTURE_RECTANGLE_ARB, capture->texture);
        glCopyTexSubImage2D(GL_TEXTURE_RECTANGLE_ARB, 0, 0, 0, 0, 0,
                            capture->width, capture->height);
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, capture->copy_fbo);
        glReadBuffer(GL_COLOR_ATTACHMENT0_EXT);
        glDrawBuffer(GL_COLOR_ATTACHMENT0_EXT);
        if (!capture->reuse_state) {
            fbo_draw_state(capture->width, capture->height);
            glBindTexture(GL_TEXTURE_RECTANGLE_ARB, capture->texture);
        }
        glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2f(0, 0);
        glTexCoord2f(capture->width, 0); glVertex2f(capture->width, 0);
        glTexCoord2f(capture->width, capture->height);
        glVertex2f(capture->width, capture->height);
        glTexCoord2f(0, capture->height); glVertex2f(0, capture->height);
        glEnd();
        if (!capture->reuse_state)
            glDisable(GL_TEXTURE_RECTANGLE_ARB);
    }
    capture->gpu_copy_ns += tr_now_ns() - stage;
    stage = tr_now_ns();
    if (pbo) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo);
        glReadPixels(0, 0, capture->width, capture->height, GL_BGRA,
                     GL_UNSIGNED_INT_8_8_8_8_REV, NULL);
    } else {
        glBindTexture(GL_TEXTURE_RECTANGLE_ARB, texture);
        glCopyTexSubImage2D(GL_TEXTURE_RECTANGLE_ARB, 0, 0, 0, 0, 0,
                            capture->width, capture->height);
    }
    glFlush();
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    if (capture->copy_fbo) {
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
        glReadBuffer(GL_FRONT);
    }
    error = glGetError();
    capture->readback_ns += tr_now_ns() - stage;
    if (error != GL_NO_ERROR) {
        fprintf(stderr, "PBO submission failed: 0x%x\n", error);
        return -1;
    }
    capture->pending[slot] = 1;
    capture->timestamps[slot] = timestamp;
    capture->transfer_ns += tr_now_ns() - checked;
    capture->submit_ns += tr_now_ns() - checked;
    return 0;
}

int tr_gl_capture_take(tr_gl_capture *capture, unsigned slot, uint8_t *destination,
                       size_t stride, unsigned top_down, uint64_t *timestamp)
{
    const uint8_t *mapped;
    uint64_t begin = tr_now_ns(), mapped_at, copied_at;
    size_t y;
    GLboolean valid;
    GLenum error;
    unsigned pbo = slot < 2 ? capture->pbos[slot] : 0;
    GLuint texture = slot == 2 ? capture->texture3 : slot == 1 ? capture->texture2 : capture->texture;
    if (slot > 2 || !capture->pending[slot] ||
        (destination && stride < capture->width * 4)) {
        fprintf(stderr, "Invalid asynchronous readback consumption\n");
        return -1;
    }
    if (pbo) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo);
        mapped = glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY);
    } else {
        uint8_t *pixels = capture->pixels + slot * capture->stride * capture->height;
        glBindTexture(GL_TEXTURE_RECTANGLE_ARB, texture);
        glGetTexImage(GL_TEXTURE_RECTANGLE_ARB, 0, GL_BGRA,
                      GL_UNSIGNED_INT_8_8_8_8_REV, pixels);
        mapped = pixels;
    }
    if (!mapped) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        fprintf(stderr, "PBO readback map failed\n");
        return -1;
    }
    mapped_at = tr_now_ns();
    capture->map_ns += mapped_at - begin;
    if (destination && !top_down && stride == capture->stride &&
        stride == capture->width * 4)
        memcpy(destination, mapped, stride * capture->height);
    else
        for (y = 0; destination && y < capture->height; ++y) {
            size_t source_y = top_down ? capture->height - 1 - y : y;
            memcpy(destination + y * stride, mapped + source_y * capture->stride,
                   capture->width * 4);
        }
    copied_at = tr_now_ns();
    capture->copy_ns += copied_at - mapped_at;
    valid = pbo ? glUnmapBuffer(GL_PIXEL_PACK_BUFFER) : GL_TRUE;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    error = glGetError();
    if (!valid || error != GL_NO_ERROR) {
        fprintf(stderr, "PBO readback invalidated/failed: 0x%x\n", error);
        return -1;
    }
    *timestamp = capture->timestamps[slot];
    capture->pending[slot] = 0;
    capture->transfer_ns += tr_now_ns() - begin;
    ++capture->reads;
    return 0;
}
