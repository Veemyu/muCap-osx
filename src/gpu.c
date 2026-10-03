#include "metrics.h"
#include "probe.h"
#include "gl_capture.h"

#include <OpenCL/opencl.h>
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl.h>
#include <OpenGL/glext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

static int gl_check(const char *stage)
{
    GLenum status = glGetError();
    if (status == GL_NO_ERROR)
        return 0;
    fprintf(stderr, "OpenGL %s failed: 0x%x\n", stage, status);
    return -1;
}

int tr_gpu_probe(const tr_options *options)
{
    CGLPixelFormatAttribute attributes[] = {
        kCGLPFAAccelerated, kCGLPFAColorSize, 24, (CGLPixelFormatAttribute)0
    };
    CGLPixelFormatObj format = NULL;
    CGLContextObj context = NULL;
    GLint formats = 0;
    GLuint texture = 0, fbo = 0, pbos[2] = {0, 0};
    size_t bytes = (size_t)options->width * options->height * 4;
    unsigned char *pixels = malloc(bytes);
    double *samples = calloc(options->frames, sizeof(double));
    unsigned frame;
    uint64_t start;
    int result = -1, has_pbo;
    CGLError error;
    if (!pixels || !samples) {
        fprintf(stderr, "GPU probe allocation failed\n");
        goto cleanup;
    }
    error = CGLChoosePixelFormat(attributes, &format, &formats);
    if (error != kCGLNoError) {
        fprintf(stderr, "CGL pixel format failed: %d\n", error);
        goto cleanup;
    }
    error = CGLCreateContext(format, NULL, &context);
    if (error != kCGLNoError || CGLSetCurrentContext(context) != kCGLNoError) {
        fprintf(stderr, "CGL context failed: %d\n", error);
        goto cleanup;
    }
    printf("gl_renderer=%s gl_version=%s synthetic_only=1 "
           "desktop_capture_proven=0 size=%ux%u\n",
           glGetString(GL_RENDERER), glGetString(GL_VERSION),
           options->width, options->height);
    if (!tr_gl_extension_supported((const char *)glGetString(GL_EXTENSIONS),
                   "GL_EXT_framebuffer_object")) {
        fprintf(stderr, "FBO extension unavailable\n");
        goto cleanup;
    }
    has_pbo = tr_gl_extension_supported((const char *)glGetString(GL_EXTENSIONS),
                        "GL_ARB_pixel_buffer_object");
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, options->width, options->height,
                 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffersEXT(1, &fbo);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, fbo);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT,
                              GL_TEXTURE_2D, texture, 0);
    if (glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) != GL_FRAMEBUFFER_COMPLETE_EXT ||
        gl_check("FBO setup")) {
        fprintf(stderr, "Incomplete GPU probe framebuffer\n");
        goto cleanup;
    }
    glClearColor(1.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glFinish();
    start = tr_now_ns();
    for (frame = 0; frame < options->frames; ++frame) {
        uint64_t begin = tr_now_ns();
        glReadPixels(0, 0, options->width, options->height, GL_BGRA,
                     GL_UNSIGNED_BYTE, pixels);
        samples[frame] = (tr_now_ns() - begin) / 1e6;
        if (gl_check("synchronous readback"))
            goto cleanup;
    }
    if (pixels[0] || pixels[1] || pixels[2] != 255 || pixels[3] != 255) {
        fprintf(stderr, "GPU readback returned incorrect BGRA pixel\n");
        goto cleanup;
    }
    tr_report("synthetic-gl-readback", samples, options->frames, tr_now_ns() - start);
    printf("pbo_supported=%d dma_proven=0\n", has_pbo);
    if (has_pbo) {
        glGenBuffers(2, pbos);
        for (frame = 0; frame < 2; ++frame) {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, pbos[frame]);
            glBufferData(GL_PIXEL_PACK_BUFFER, bytes, NULL, GL_STREAM_READ);
        }
        if (gl_check("PBO allocation"))
            goto cleanup;
        start = tr_now_ns();
        for (frame = 0; frame < options->frames + 1; ++frame) {
            uint64_t begin = tr_now_ns();
            if (frame < options->frames) {
                glBindBuffer(GL_PIXEL_PACK_BUFFER, pbos[frame % 2]);
                glReadPixels(0, 0, options->width, options->height, GL_BGRA,
                             GL_UNSIGNED_BYTE, NULL);
                glFlush();
            }
            if (frame) {
                const unsigned char *mapped;
                glBindBuffer(GL_PIXEL_PACK_BUFFER, pbos[(frame - 1) % 2]);
                mapped = glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY);
                if (!mapped) {
                    fprintf(stderr, "PBO mapping failed\n");
                    goto cleanup;
                }
                memcpy(pixels, mapped, bytes);
                if (!glUnmapBuffer(GL_PIXEL_PACK_BUFFER)) {
                    fprintf(stderr, "PBO contents invalidated\n");
                    goto cleanup;
                }
                samples[frame - 1] = (tr_now_ns() - begin) / 1e6;
            }
            if (gl_check("PBO readback"))
                goto cleanup;
        }
        tr_report("synthetic-pbo-double-buffer-copy", samples, options->frames,
                  tr_now_ns() - start);
    }
    result = 0;
cleanup:
    if (context) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glDeleteBuffers(2, pbos);
        glDeleteFramebuffersEXT(1, &fbo);
        glDeleteTextures(1, &texture);
        CGLSetCurrentContext(NULL);
        CGLDestroyContext(context);
    }
    if (format)
        CGLDestroyPixelFormat(format);
    free(samples);
    free(pixels);
    return result;
}

static const char sad_kernel[] =
    "__kernel void sad(__global const uchar *a, __global const uchar *b,"
    "                  __global uint *out, uint width, uint height) {"
    " uint id=get_global_id(0), block=id/9, candidate=id%9;"
    " uint bx=(block%(width/16))*16, by=(block/(width/16))*16;"
    " int dx=(int)(candidate%3)-1, dy=(int)(candidate/3)-1;"
    " uint sum=0;"
    " for(uint y=0;y<16;y++) for(uint x=0;x<16;x++) {"
    "   int rx=(int)(bx+x)+dx, ry=(int)(by+y)+dy;"
    "   if(rx<0) rx=0; if(ry<0) ry=0;"
    "   if(rx>=(int)width) rx=(int)width-1;"
    "   if(ry>=(int)height) ry=(int)height-1;"
    "   int d=(int)a[(by+y)*width+bx+x]-(int)b[ry*width+rx];"
    "   sum+=(uint)(d<0?-d:d);"
    " } out[id]=sum; }";

static void sad_reference(const unsigned char *a, const unsigned char *b,
                          cl_uint *out, unsigned width, unsigned height)
{
    unsigned bx, by, candidate, x, y;
    size_t index = 0;
    for (by = 0; by < height / 16 * 16; by += 16)
        for (bx = 0; bx < width / 16 * 16; bx += 16)
            for (candidate = 0; candidate < 9; ++candidate) {
                unsigned sum = 0;
                for (y = 0; y < 16; ++y)
                    for (x = 0; x < 16; ++x) {
                        int rx = (int)(bx + x) + (int)(candidate % 3) - 1;
                        int ry = (int)(by + y) + (int)(candidate / 3) - 1;
                        int diff;
                        if (rx < 0) rx = 0;
                        if (ry < 0) ry = 0;
                        if (rx >= (int)width) rx = (int)width - 1;
                        if (ry >= (int)height) ry = (int)height - 1;
                        diff = (int)a[(by + y) * width + bx + x] -
                               (int)b[ry * width + rx];
                        sum += diff < 0 ? -diff : diff;
                    }
                out[index++] = sum;
            }
}

#if defined(__SSE2__)
static void sad_sse2(const unsigned char *a, const unsigned char *b,
                     cl_uint *out, unsigned width, unsigned height)
{
    unsigned bx, by, candidate, y, x;
    size_t index = 0;
    for (by = 0; by < height / 16 * 16; by += 16)
        for (bx = 0; bx < width / 16 * 16; bx += 16)
            for (candidate = 0; candidate < 9; ++candidate) {
                int rx = (int)bx + (int)(candidate % 3) - 1;
                __m128i sum = _mm_setzero_si128();
                uint64_t lanes[2];
                unsigned boundary_sum = 0;
                for (y = 0; y < 16; ++y) {
                    int ry = (int)(by + y) + (int)(candidate / 3) - 1;
                    if (ry < 0) ry = 0;
                    if (ry >= (int)height) ry = (int)height - 1;
                    if (rx >= 0 && rx + 16 <= (int)width) {
                        __m128i av = _mm_loadu_si128((const __m128i *)
                            (a + (by + y) * width + bx));
                        __m128i bv = _mm_loadu_si128((const __m128i *)
                            (b + ry * width + rx));
                        sum = _mm_add_epi64(sum, _mm_sad_epu8(av, bv));
                    } else
                        for (x = 0; x < 16; ++x) {
                            int column = rx + (int)x;
                            int diff;
                            if (column < 0) column = 0;
                            if (column >= (int)width) column = (int)width - 1;
                            diff = a[(by + y) * width + bx + x] -
                                   b[ry * width + column];
                            boundary_sum += diff < 0 ? -diff : diff;
                        }
                }
                _mm_storeu_si128((__m128i *)lanes, sum);
                out[index++] = (cl_uint)(lanes[0] + lanes[1] + boundary_sum);
            }
}
#endif

static int compute_device(cl_device_id device, const tr_options *options)
{
    char name[256];
    cl_int error = CL_SUCCESS;
    cl_context context = NULL;
    cl_command_queue queue = NULL;
    cl_program program = NULL;
    cl_kernel kernel = NULL;
    cl_mem a = NULL, b = NULL, output = NULL;
    cl_event event = NULL;
    size_t bytes = (size_t)options->width * options->height;
    size_t count = (size_t)(options->width / 16) * (options->height / 16) * 9;
    size_t i, output_bytes = count * sizeof(cl_uint);
    unsigned frame;
    unsigned char *input = malloc(bytes * 2);
    cl_uint *expected = malloc(output_bytes), *actual = malloc(output_bytes);
    double *samples = calloc(options->frames, sizeof(double));
    double *kernel_ms = calloc(options->frames, sizeof(double));
    double *cpu_ms = calloc(options->frames, sizeof(double));
    const char *source = sad_kernel;
    uint64_t start, cpu_begin;
    int result = -1;
#define CL_CHECK(OP) do { error = (OP); if (error != CL_SUCCESS) { \
    fprintf(stderr, "OpenCL %s failed: %d\n", #OP, error); goto cleanup; \
} } while (0)
    if (!input || !expected || !actual || !samples || !kernel_ms || !cpu_ms) {
        fprintf(stderr, "Compute probe allocation failed\n");
        goto cleanup;
    }
    CL_CHECK(clGetDeviceInfo(device, CL_DEVICE_NAME, sizeof(name), name, NULL));
    printf("compute_device=%s synthetic_sad_candidates=9 "
           "full_encoder=0 size=%ux%u\n", name, options->width, options->height);
    for (i = 0; i < bytes; ++i) {
        input[i] = (unsigned char)((i * 17 + i / options->width * 13) % 256);
        input[bytes + i] = (unsigned char)((i * 11 + 7) % 256);
    }
    cpu_begin = tr_now_ns();
    sad_reference(input, input + bytes, expected, options->width, options->height);
    printf("scalar_reference_ms=%.3f\n",
           (tr_now_ns() - cpu_begin) / 1e6);
#if defined(__SSE2__)
    start = tr_now_ns();
    for (frame = 0; frame < options->frames; ++frame) {
        cpu_begin = tr_now_ns();
        sad_sse2(input, input + bytes, actual, options->width, options->height);
        cpu_ms[frame] = (tr_now_ns() - cpu_begin) / 1e6;
        if (memcmp(expected, actual, output_bytes)) {
            fprintf(stderr, "SSE2 SAD differs from scalar reference\n");
            goto cleanup;
        }
    }
    tr_report("cpu-sse2-sad", cpu_ms, options->frames, tr_now_ns() - start);
#else
    fprintf(stderr, "Optimized SSE2 CPU comparison unavailable in this build\n");
#endif
    context = clCreateContext(NULL, 1, &device, NULL, NULL, &error);
    if (!context || error != CL_SUCCESS) {
        fprintf(stderr, "OpenCL context creation failed: %d\n", error);
        goto cleanup;
    }
    queue = clCreateCommandQueue(context, device, CL_QUEUE_PROFILING_ENABLE, &error);
    if (!queue || error != CL_SUCCESS) {
        fprintf(stderr, "OpenCL queue creation failed: %d\n", error);
        goto cleanup;
    }
    program = clCreateProgramWithSource(context, 1, &source, NULL, &error);
    if (!program || error != CL_SUCCESS) {
        fprintf(stderr, "OpenCL program creation failed: %d\n", error);
        goto cleanup;
    }
    error = clBuildProgram(program, 1, &device, "", NULL, NULL);
    if (error != CL_SUCCESS) {
        size_t length = 0;
        char *log;
        fprintf(stderr, "OpenCL kernel compilation failed: %d\n", error);
        CL_CHECK(clGetProgramBuildInfo(program, device, CL_PROGRAM_BUILD_LOG,
                                      0, NULL, &length));
        log = calloc(length + 1, 1);
        if (!log) {
            fprintf(stderr, "Cannot allocate OpenCL build log\n");
            goto cleanup;
        }
        error = clGetProgramBuildInfo(program, device, CL_PROGRAM_BUILD_LOG,
                                     length, log, NULL);
        if (error == CL_SUCCESS)
            fprintf(stderr, "%s\n", log);
        else
            fprintf(stderr, "Cannot read OpenCL build log: %d\n", error);
        free(log);
        goto cleanup;
    }
    kernel = clCreateKernel(program, "sad", &error);
    if (!kernel || error != CL_SUCCESS) {
        fprintf(stderr, "OpenCL kernel creation failed: %d\n", error);
        goto cleanup;
    }
    a = clCreateBuffer(context, CL_MEM_READ_ONLY, bytes, NULL, &error);
    if (!a || error != CL_SUCCESS) {
        fprintf(stderr, "OpenCL input A allocation failed: %d\n", error);
        goto cleanup;
    }
    b = clCreateBuffer(context, CL_MEM_READ_ONLY, bytes, NULL, &error);
    if (!b || error != CL_SUCCESS) {
        fprintf(stderr, "OpenCL input B allocation failed: %d\n", error);
        goto cleanup;
    }
    output = clCreateBuffer(context, CL_MEM_WRITE_ONLY, output_bytes, NULL, &error);
    if (!output || error != CL_SUCCESS) {
        fprintf(stderr, "OpenCL output allocation failed: %d\n", error);
        goto cleanup;
    }
    CL_CHECK(clSetKernelArg(kernel, 0, sizeof(a), &a));
    CL_CHECK(clSetKernelArg(kernel, 1, sizeof(b), &b));
    CL_CHECK(clSetKernelArg(kernel, 2, sizeof(output), &output));
    CL_CHECK(clSetKernelArg(kernel, 3, sizeof(options->width), &options->width));
    CL_CHECK(clSetKernelArg(kernel, 4, sizeof(options->height), &options->height));
    start = tr_now_ns();
    for (frame = 0; frame < options->frames; ++frame) {
        cl_ulong begin, end;
        uint64_t host_begin = tr_now_ns();
        CL_CHECK(clEnqueueWriteBuffer(queue, a, CL_FALSE, 0, bytes, input,
                                     0, NULL, NULL));
        CL_CHECK(clEnqueueWriteBuffer(queue, b, CL_FALSE, 0, bytes, input + bytes,
                                     0, NULL, NULL));
        CL_CHECK(clEnqueueNDRangeKernel(queue, kernel, 1, NULL, &count, NULL,
                                       0, NULL, &event));
        CL_CHECK(clEnqueueReadBuffer(queue, output, CL_TRUE, 0, output_bytes,
                                    actual, 0, NULL, NULL));
        samples[frame] = (tr_now_ns() - host_begin) / 1e6;
        CL_CHECK(clGetEventProfilingInfo(event, CL_PROFILING_COMMAND_START,
                                        sizeof(begin), &begin, NULL));
        CL_CHECK(clGetEventProfilingInfo(event, CL_PROFILING_COMMAND_END,
                                        sizeof(end), &end, NULL));
        kernel_ms[frame] = (end - begin) / 1e6;
        clReleaseEvent(event);
        event = NULL;
        if (memcmp(actual, expected, output_bytes)) {
            fprintf(stderr, "GPU SAD differs from CPU reference at iteration %u\n",
                    frame);
            goto cleanup;
        }
    }
    tr_report("gpu-sad-with-upload-download", samples, options->frames,
              tr_now_ns() - start);
    tr_report("gpu-sad-kernel-only", kernel_ms, options->frames,
              tr_now_ns() - start);
    printf("sad_cpu_reference_match=1 x264_integration_proven=0\n");
    result = 0;
cleanup:
    if (queue)
        clFinish(queue);
    if (event) clReleaseEvent(event);
    if (output) clReleaseMemObject(output);
    if (b) clReleaseMemObject(b);
    if (a) clReleaseMemObject(a);
    if (kernel) clReleaseKernel(kernel);
    if (program) clReleaseProgram(program);
    if (queue) clReleaseCommandQueue(queue);
    if (context) clReleaseContext(context);
    free(kernel_ms);
    free(cpu_ms);
    free(samples);
    free(actual);
    free(expected);
    free(input);
    return result;
#undef CL_CHECK
}

int tr_compute_probe(const tr_options *options)
{
    cl_uint count, i;
    cl_platform_id *platforms;
    cl_int error;
    unsigned gpu_count = 0;
    error = clGetPlatformIDs(0, NULL, &count);
    if (error != CL_SUCCESS || !count) {
        fprintf(stderr, "No OpenCL platform: %d\n", error);
        return -1;
    }
    platforms = calloc(count, sizeof(*platforms));
    if (!platforms) {
        fprintf(stderr, "OpenCL platform allocation failed\n");
        return -1;
    }
    error = clGetPlatformIDs(count, platforms, NULL);
    if (error != CL_SUCCESS) {
        fprintf(stderr, "Cannot enumerate OpenCL platforms: %d\n", error);
        free(platforms);
        return -1;
    }
    for (i = 0; i < count; ++i) {
        cl_uint devices_count, j;
        cl_device_id *devices;
        error = clGetDeviceIDs(platforms[i], CL_DEVICE_TYPE_GPU, 0, NULL,
                               &devices_count);
        if (error == CL_DEVICE_NOT_FOUND)
            continue;
        if (error != CL_SUCCESS) {
            fprintf(stderr, "Cannot count OpenCL GPU devices: %d\n", error);
            free(platforms);
            return -1;
        }
        devices = calloc(devices_count, sizeof(*devices));
        if (!devices) {
            fprintf(stderr, "OpenCL device allocation failed\n");
            free(platforms);
            return -1;
        }
        error = clGetDeviceIDs(platforms[i], CL_DEVICE_TYPE_GPU,
                               devices_count, devices, NULL);
        if (error != CL_SUCCESS) {
            fprintf(stderr, "Cannot enumerate OpenCL GPU devices: %d\n", error);
            free(devices);
            free(platforms);
            return -1;
        }
        for (j = 0; j < devices_count; ++j) {
            if (compute_device(devices[j], options)) {
                free(devices);
                free(platforms);
                return -1;
            }
            ++gpu_count;
        }
        free(devices);
    }
    free(platforms);
    if (!gpu_count) {
        fprintf(stderr, "No actual OpenCL GPU exposed; CPU devices not substituted\n");
        return -1;
    }
    printf("opencl_gpu_devices_tested=%u intel_compute_not_assumed=1\n", gpu_count);
    return 0;
}
