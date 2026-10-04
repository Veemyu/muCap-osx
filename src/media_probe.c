#include "metrics.h"
#include "gl_capture.h"
#include "native_convert.h"
#include "display_clock.h"

#include <ApplicationServices/ApplicationServices.h>
#include <errno.h>
#include <limits.h>
#include <fcntl.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>
#include <libavutil/imgutils.h>
#include <libavutil/cpu.h>
#include <libavutil/mathematics.h>
#include <libswscale/swscale.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <x264.h>

enum snapshot_backend {
    SNAP_DISPLAY, SNAP_WINDOWS, SNAP_GL, SNAP_GL_TEXTURE, SNAP_GL_PBO, SNAP_GL_ASYNC,
    SNAP_GL_TRIPLE, SNAP_GL_FBO, SNAP_GL_FBO_STATE, SNAP_GL_BLIT
};

typedef struct {
    unsigned width, height, frames, fps, threads;
    const char *path;
    int capture;
    enum snapshot_backend snapshot;
    unsigned paced;
    unsigned timeout;
    unsigned pipeline;
    unsigned raw;
    unsigned bgr24;
    unsigned native_convert;
    unsigned pbo_map_first;
    unsigned display_clock, phase_us;
    unsigned rate_num, rate_den, native_rate;
    unsigned capture_num, capture_den;
    unsigned refresh_drawable;
    unsigned linear_copy;
    unsigned cpu_pattern;
    int cpu_flags;
    CGWindowID window;
} media_options;

enum { CONVERT_SWS, CONVERT_NATIVE, CONVERT_VEX, CONVERT_CACHE, CONVERT_VEX_CACHE };

static unsigned converter_uses_cache(const media_options *options)
{
    return options->native_convert == CONVERT_CACHE ||
           options->native_convert == CONVERT_VEX_CACHE;
}

static AVRational frame_timebase(const media_options *options)
{
    return (AVRational){(int)options->rate_den, (int)options->rate_num};
}

static uint64_t frame_deadline(const media_options *options, uint64_t frame)
{
    return (uint64_t)av_rescale_q(frame, frame_timebase(options),
                                  (AVRational){1, 1000000000});
}

static AVRational capture_timebase(const media_options *options)
{
    return (AVRational){(int)options->capture_den, (int)options->capture_num};
}

static uint64_t capture_deadline(const media_options *options, uint64_t frame)
{
    return (uint64_t)av_rescale_q(frame, capture_timebase(options),
                                  (AVRational){1, 1000000000});
}

typedef struct {
    int fd;
    AVFormatContext *format;
    AVIOContext *io;
    AVStream *stream;
    AVPacket *packet;
    int header_written;
} movie;

typedef struct {
    struct SwsContext *scale;
    CGContextRef bitmap;
    CGColorSpaceRef color;
    uint8_t *pixels;
    size_t width, height, stride;
    tr_gl_capture gl;
} capture_state;

typedef struct {
    struct SwsContext *scale;
    uint8_t *pixels;
} raw_converter;

static void raw_converter_close(raw_converter *converter)
{
    if (converter->scale) sws_freeContext(converter->scale);
    av_free(converter->pixels);
}

static int raw_frame_data(raw_converter *converter, const media_options *options,
                          uint8_t *bgra, uint8_t **data, size_t *bytes)
{
    *bytes = (size_t)options->width * options->height * (options->bgr24 ? 3 : 4);
    *data = bgra;
    if (options->bgr24) {
        const uint8_t *source[4] = {bgra, NULL, NULL, NULL};
        uint8_t *destination[4] = {NULL, NULL, NULL, NULL};
        int source_stride[4] = {(int)options->width * 4, 0, 0, 0};
        int destination_stride[4] = {(int)options->width * 3, 0, 0, 0};
        if (!converter->pixels)
            converter->pixels = av_malloc(*bytes + AV_INPUT_BUFFER_PADDING_SIZE);
        if (!converter->scale)
            converter->scale = sws_getContext(options->width, options->height,
                AV_PIX_FMT_BGRA, options->width, options->height, AV_PIX_FMT_BGR24,
                SWS_POINT, NULL, NULL, NULL);
        if (!converter->pixels || !converter->scale) {
            fprintf(stderr, "Cannot prepare lossless RGB24 packing\n");
            return -1;
        }
        destination[0] = converter->pixels;
        if (sws_scale(converter->scale, source, source_stride, 0, options->height,
                      destination, destination_stride) != (int)options->height) {
            fprintf(stderr, "Incomplete RGB24 packing\n");
            return -1;
        }
        *data = converter->pixels;
    }
    return 0;
}

static int picture_alloc(x264_picture_t *picture, unsigned width, unsigned height)
{
    x264_picture_init(picture);
    picture->img.i_csp = X264_CSP_I420;
    picture->img.i_plane = 3;
    return av_image_alloc(picture->img.plane, picture->img.i_stride,
                           width, height, AV_PIX_FMT_YUV420P, 64) < 0 ? -1 : 0;
}

static void picture_free(x264_picture_t *picture)
{
    av_freep(&picture->img.plane[0]);
}

static void capture_close(capture_state *state)
{
    if (state->scale) sws_freeContext(state->scale);
    if (state->bitmap) CGContextRelease(state->bitmap);
    if (state->color) CGColorSpaceRelease(state->color);
    if (state->gl.context) {
        state->pixels = NULL;
        tr_gl_capture_close(&state->gl);
    }
    av_free(state->pixels);
    memset(state, 0, sizeof(*state));
}

static int media_error(const char *stage, int status)
{
    char text[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(status, text, sizeof(text));
    fprintf(stderr, "%s: %s (%d)\n", stage, text, status);
    return -1;
}

static int file_write(void *opaque, uint8_t *buffer, int size)
{
    movie *output = opaque;
    int written = 0;
    while (written < size) {
        ssize_t count = write(output->fd, buffer + written, size - written);
        if (count < 0) {
            if (errno == EINTR)
                continue;
            return AVERROR(errno);
        }
        if (!count)
            return AVERROR(EIO);
        written += (int)count;
    }
    return written;
}

static int64_t file_seek(void *opaque, int64_t offset, int whence)
{
    movie *output = opaque;
    off_t position;
    if (whence == AVSEEK_SIZE) {
        struct stat statbuf;
        if (fstat(output->fd, &statbuf))
            return AVERROR(errno);
        return statbuf.st_size;
    }
    position = lseek(output->fd, offset, whence & ~AVSEEK_FORCE);
    return position == (off_t)-1 ? AVERROR(errno) : position;
}

static int movie_close(movie *output)
{
    int result = 0, status;
    if (output->header_written) {
        status = av_write_trailer(output->format);
        if (status < 0)
            result = media_error("Movie finalization failed", status);
    }
    if (output->io) {
        avio_flush(output->io);
        if (output->io->error < 0)
            result = media_error("Movie I/O failed", output->io->error);
        av_freep(&output->io->buffer);
        avio_context_free(&output->io);
    }
    av_packet_free(&output->packet);
    avformat_free_context(output->format);
    if (output->fd >= 0) {
        if (fsync(output->fd)) {
            perror("Movie durability flush");
            result = -1;
        }
        if (close(output->fd)) {
            perror("Movie close");
            result = -1;
        }
        output->fd = -1;
    }
    return result;
}

static int movie_open(movie *output, const media_options *options, x264_t *encoder)
{
    const char *suffix = strrchr(options->path, '.');
    const char *type;
    uint8_t *io_buffer;
    x264_nal_t *headers;
    int count, bytes, status;
    memset(output, 0, sizeof(*output));
    output->fd = -1;
    if (!suffix || (strcmp(suffix, ".mov") && strcmp(suffix, ".mp4"))) {
        fprintf(stderr, "Output must end in .mov or .mp4\n");
        return -1;
    }
    if (options->raw && strcmp(suffix, ".mov")) {
        fprintf(stderr, "Uncompressed BGRA probe requires MOV, not MP4\n");
        return -1;
    }
    type = !strcmp(suffix, ".mov") ? "mov" : "mp4";
    output->fd = open(options->path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (output->fd < 0) {
        perror("Cannot create new movie (existing files are never overwritten)");
        return -1;
    }
    status = avformat_alloc_output_context2(&output->format, NULL, type, NULL);
    if (status < 0)
        return media_error("Muxer creation failed", status);
    io_buffer = av_malloc(32768);
    if (!io_buffer) {
        fprintf(stderr, "Movie I/O buffer allocation failed\n");
        return -1;
    }
    output->io = avio_alloc_context(io_buffer, 32768, 1, output, NULL,
                                    file_write, file_seek);
    if (!output->io) {
        av_free(io_buffer);
        fprintf(stderr, "Movie I/O context allocation failed\n");
        return -1;
    }
    output->format->pb = output->io;
    output->format->flags |= AVFMT_FLAG_CUSTOM_IO;
    output->stream = avformat_new_stream(output->format, NULL);
    output->packet = av_packet_alloc();
    if (!output->stream || !output->packet) {
        fprintf(stderr, "Movie stream/packet allocation failed\n");
        return -1;
    }
    output->stream->time_base = frame_timebase(options);
    output->stream->avg_frame_rate = (AVRational){(int)options->rate_num,
                                                 (int)options->rate_den};
    output->stream->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    output->stream->codecpar->codec_id =
        options->raw ? AV_CODEC_ID_RAWVIDEO : AV_CODEC_ID_H264;
    output->stream->codecpar->format =
        options->raw ? (options->bgr24 ? AV_PIX_FMT_BGR24 : AV_PIX_FMT_BGRA) :
                       AV_PIX_FMT_YUV420P;
    output->stream->codecpar->width = options->width;
    output->stream->codecpar->height = options->height;
    output->stream->codecpar->color_range =
        options->raw ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
    output->stream->codecpar->color_space =
        options->raw ? AVCOL_SPC_RGB : AVCOL_SPC_BT709;
    output->stream->codecpar->color_primaries = AVCOL_PRI_BT709;
    output->stream->codecpar->color_trc =
        options->raw ? AVCOL_TRC_IEC61966_2_1 : AVCOL_TRC_BT709;
    if (!options->raw)
        output->stream->codecpar->chroma_location =
            options->native_convert ? AVCHROMA_LOC_CENTER : AVCHROMA_LOC_LEFT;
    if (options->raw) {
        output->stream->codecpar->bits_per_coded_sample = options->bgr24 ? 24 : 32;
    } else {
        bytes = x264_encoder_headers(encoder, &headers, &count);
        if (bytes <= 0 || !count) {
            fprintf(stderr, "Cannot obtain H.264 headers\n");
            return -1;
        }
        output->stream->codecpar->extradata =
            av_mallocz(bytes + AV_INPUT_BUFFER_PADDING_SIZE);
        if (!output->stream->codecpar->extradata) {
            fprintf(stderr, "H.264 extradata allocation failed\n");
            return -1;
        }
        memcpy(output->stream->codecpar->extradata, headers[0].p_payload, bytes);
        output->stream->codecpar->extradata_size = bytes;
    }
    status = avformat_write_header(output->format, NULL);
    if (status < 0)
        return media_error("Movie header failed", status);
    output->header_written = 1;
    return 0;
}

static int movie_write(movie *output, x264_nal_t *nals, int bytes,
                       const x264_picture_t *picture, const media_options *options)
{
    int status = av_new_packet(output->packet, bytes);
    if (status < 0)
        return media_error("Packet allocation failed", status);
    memcpy(output->packet->data, nals[0].p_payload, bytes);
    output->packet->pts = picture->i_pts;
    output->packet->dts = picture->i_dts;
    output->packet->duration = 1;
    output->packet->stream_index = output->stream->index;
    if (picture->b_keyframe)
        output->packet->flags |= AV_PKT_FLAG_KEY;
    av_packet_rescale_ts(output->packet, frame_timebase(options),
                         output->stream->time_base);
    status = av_write_frame(output->format, output->packet);
    av_packet_unref(output->packet);
    if (status < 0)
        return media_error("Movie packet write failed", status);
    return 0;
}

static int movie_write_raw(movie *output, uint8_t *pixels, size_t bytes,
                           int64_t pts, const media_options *options)
{
    AVPacket *packet = output->packet;
    int status;
    packet->data = pixels;
    packet->size = bytes;
    packet->pts = packet->dts = pts;
    packet->duration = 1;
    packet->flags = AV_PKT_FLAG_KEY;
    packet->stream_index = output->stream->index;
    av_packet_rescale_ts(packet, frame_timebase(options), output->stream->time_base);
    status = av_write_frame(output->format, packet);
    packet->data = NULL;
    packet->size = 0;
    return status < 0 ? media_error("Raw MOV frame write failed", status) : 0;
}

static int raw_budget(const media_options *options)
{
    uint64_t bytes = (uint64_t)options->width * options->height *
                     (options->bgr24 ? 3 : 4) * options->frames;
    if (options->path && bytes > UINT64_C(1073741824)) {
        fprintf(stderr, "Raw diagnostic output exceeds the 1 GiB safety limit; "
                        "reduce --frames\n");
        return -1;
    }
    return 0;
}

static void synthetic_frame(x264_picture_t *picture, unsigned width,
                            unsigned height, unsigned frame)
{
    unsigned x, y, plane;
    for (y = 0; y < height; ++y)
        for (x = 0; x < width; ++x)
            picture->img.plane[0][y * picture->img.i_stride[0] + x] =
                (uint8_t)(16 + ((x + frame * 7) / 8 + y / 8) % 220);
    for (plane = 1; plane < 3; ++plane)
        for (y = 0; y < height / 2; ++y)
            memset(picture->img.plane[plane] + y * picture->img.i_stride[plane],
                   plane == 1 ? 96 : 160, width / 2);
}

static int capture_bgra(const media_options *options, capture_state *state,
                        double stages[3])
{
    uint64_t begin = tr_now_ns(), acquired, materialized;
    CGImageRef image;
    size_t width, height;
    int result = -1;
    if (options->snapshot == SNAP_GL || options->snapshot == SNAP_GL_TEXTURE ||
        options->snapshot == SNAP_GL_PBO || options->snapshot == SNAP_GL_ASYNC ||
        options->snapshot == SNAP_GL_TRIPLE || options->snapshot == SNAP_GL_FBO ||
        options->snapshot == SNAP_GL_FBO_STATE || options->snapshot == SNAP_GL_BLIT) {
        if (!state->gl.context &&
            tr_gl_capture_open(&state->gl, CGMainDisplayID(),
                                options->snapshot == SNAP_GL_BLIT ? 7 :
                                options->snapshot == SNAP_GL_FBO_STATE ? 6 :
                                options->snapshot == SNAP_GL_FBO ? 5 :
                                options->snapshot == SNAP_GL_TRIPLE ? 4 :
                                options->snapshot == SNAP_GL_ASYNC ? 3 :
                                options->snapshot == SNAP_GL_PBO ? 2 :
                                options->snapshot == SNAP_GL_TEXTURE ? 1 : 0))
            return -1;
        state->gl.refresh_drawable = options->refresh_drawable;
        if (tr_gl_capture_read(&state->gl))
            return -1;
        state->pixels = state->gl.pixels;
        state->width = state->gl.width;
        state->height = state->gl.height;
        state->stride = state->gl.stride;
        stages[0] = (tr_now_ns() - begin) / 1e6;
        stages[1] = stages[2] = 0;
        return 0;
    }
    image = options->snapshot == SNAP_WINDOWS ?
        CGWindowListCreateImage(options->window ? CGRectNull :
                                  CGDisplayBounds(CGMainDisplayID()),
            options->window ? kCGWindowListOptionIncludingWindow :
                              kCGWindowListOptionOnScreenOnly,
            options->window, options->window ? kCGWindowImageBoundsIgnoreFraming :
                                               kCGWindowImageShouldBeOpaque) :
        CGDisplayCreateImage(CGMainDisplayID());
    if (!image) {
        fprintf(stderr, "CoreGraphics capture failed; Quartz GUI session required\n");
        return -1;
    }
    acquired = tr_now_ns();
    width = CGImageGetWidth(image);
    height = CGImageGetHeight(image);
    if (!width || !height || width > 16384 || height > 16384) {
        fprintf(stderr, "Unsupported snapshot pixel geometry\n");
        goto cleanup;
    }
    if (state->width != width || state->height != height) {
        if (state->bitmap) CGContextRelease(state->bitmap);
        state->bitmap = NULL;
        av_freep(&state->pixels);
        state->width = state->height = 0;
        if (!state->color)
            state->color = CGColorSpaceCreateDeviceRGB();
        state->stride = (width * 4 + 63) & ~(size_t)63;
        state->pixels = av_malloc(state->stride * height);
        if (!state->pixels || !state->color) {
            fprintf(stderr, "Cannot allocate aligned snapshot materialization\n");
            goto cleanup;
        }
        state->bitmap = CGBitmapContextCreate(state->pixels, width, height, 8,
            state->stride, state->color,
            kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
        if (!state->bitmap) {
            fprintf(stderr, "Cannot create native-size snapshot bitmap\n");
            goto cleanup;
        }
        CGContextSetInterpolationQuality(state->bitmap, kCGInterpolationNone);
        state->width = width;
        state->height = height;
    }
    CGContextDrawImage(state->bitmap, CGRectMake(0, 0, width, height), image);
    materialized = tr_now_ns();
    if (materialized - begin > UINT64_C(500000000)) {
        fprintf(stderr, "Snapshot/materialization exceeded 500 ms; "
                        "rejecting this capture backend instead of repeated stalls\n");
        goto cleanup;
    }
    stages[0] = (acquired - begin) / 1e6;
    stages[1] = (materialized - acquired) / 1e6;
    stages[2] = 0;
    result = 0;
cleanup:
    CGImageRelease(image);
    return result;
}

static int convert_bgra(x264_picture_t *picture, const media_options *options,
                        const uint8_t *pixels, unsigned width, unsigned height,
                        int input_stride, struct SwsContext **scale)
{
    const uint8_t *source[4] = {NULL, NULL, NULL, NULL};
    int source_stride[4] = {0, 0, 0, 0};
    uint8_t *destination[4] = {NULL, NULL, NULL, NULL};
    int stride[4] = {0, 0, 0, 0};
    unsigned fit_width, fit_height, left, top, y, plane;
    if (options->native_convert) {
        if (width != options->width || height != options->height) {
            fprintf(stderr, "Native converter is a native-resolution backend; no scaler\n");
            return -1;
        }
#if defined(TR_HAVE_VEX_CONVERT)
        if (options->native_convert == CONVERT_VEX || options->native_convert == CONVERT_VEX_CACHE)
            return tr_native_i420_vex(pixels, input_stride, width, height,
                                      picture->img.plane, picture->img.i_stride, 1);
#endif
        return tr_native_i420(pixels, input_stride, width, height, picture->img.plane,
                               picture->img.i_stride,
                               !!(options->cpu_flags & AV_CPU_FLAG_SSE2));
    }
    fit_width = options->width;
    fit_height = (unsigned)((uint64_t)height * fit_width / width) & ~1U;
    if (fit_height > options->height) {
        fit_height = options->height;
        fit_width = (unsigned)((uint64_t)width * fit_height / height) & ~1U;
    }
    if (fit_width < 2 || fit_height < 2) {
        fprintf(stderr, "Capture aspect ratio cannot fit output\n");
        return -1;
    }
    left = (options->width - fit_width) / 2 & ~1U;
    top = (options->height - fit_height) / 2 & ~1U;
    *scale = sws_getCachedContext(*scale, width, height, AV_PIX_FMT_BGRA,
        fit_width, fit_height, AV_PIX_FMT_YUV420P, SWS_FAST_BILINEAR,
        NULL, NULL, NULL);
    if (!*scale ||
        sws_setColorspaceDetails(*scale, sws_getCoefficients(SWS_CS_ITU709), 1,
            sws_getCoefficients(SWS_CS_ITU709), 0, 0, 1 << 16, 1 << 16) < 0) {
        fprintf(stderr, "Cannot configure BT.709 CPU scaler\n");
        return -1;
    }
    for (plane = 0; plane < 3; ++plane) {
        unsigned divisor = plane ? 2 : 1;
        if (fit_width != options->width || fit_height != options->height)
            for (y = 0; y < options->height / divisor; ++y)
                memset(picture->img.plane[plane] + y * picture->img.i_stride[plane],
                       plane ? 128 : 16, options->width / divisor);
        destination[plane] = picture->img.plane[plane] +
            top / divisor * picture->img.i_stride[plane] + left / divisor;
        stride[plane] = picture->img.i_stride[plane];
    }
    source[0] = pixels;
    source_stride[0] = input_stride;
    if (sws_scale(*scale, source, source_stride, 0, height,
                  destination, stride) != (int)fit_height) {
        fprintf(stderr, "Incomplete snapshot scaling\n");
        return -1;
    }
    return 0;
}

static int capture_frame(x264_picture_t *picture, const media_options *options,
                         capture_state *state, double stages[3])
{
    uint64_t begin;
    const uint8_t *pixels;
    int stride;
    if (capture_bgra(options, state, stages))
        return -1;
    begin = tr_now_ns();
    pixels = state->pixels;
    stride = state->stride;
    if (state->gl.context) {
        pixels += (state->height - 1) * state->stride;
        stride = -stride;
    }
    if (convert_bgra(picture, options, pixels, state->width, state->height,
                      stride, &state->scale))
        return -1;
    stages[2] = (tr_now_ns() - begin) / 1e6;
    return 0;
}

static int run_raw(const media_options *options)
{
    capture_state state = {.scale = NULL};
    raw_converter converter = {.scale = NULL};
    movie output;
    size_t bytes = (size_t)options->width * options->height * 4;
    uint8_t *packed = av_malloc(bytes + AV_INPUT_BUFFER_PADDING_SIZE);
    double *capture_ms = calloc(options->frames, sizeof(double));
    double *writer_ms = calloc(options->frames, sizeof(double));
    uint64_t start = 0, finish, durable_finish;
    unsigned frame, over_budget = 0;
    int result = -1;
    memset(&output, 0, sizeof(output));
    output.fd = -1;
    if (!packed || !capture_ms || !writer_ms) {
        fprintf(stderr, "Raw probe allocation failed\n");
        goto cleanup;
    }
    if (raw_budget(options))
        goto cleanup;
    if (options->capture) {
        double warmup[3];
        if (capture_bgra(options, &state, warmup))
            goto cleanup;
        if (state.width != options->width || state.height != options->height) {
            fprintf(stderr, "Raw probe requires native dimensions; "
                            "no silent scaling/cropping\n");
            goto cleanup;
        }
    }
    if (options->path && movie_open(&output, options, NULL))
        goto cleanup;
    printf("raw_source=%s size=%ux%u storage_format=%s nominal_fps=%u "
           "encoder=none conversion=none file=%s writer=serial-probe "
           "actual_wallclock_pts=%d\n",
           options->capture ? "display" : "synthetic-pattern",
           options->width, options->height, options->bgr24 ? "bgr24" : "bgra", options->fps,
           options->path ? (options->bgr24 ? "raw-bgr24-mov" : "raw-bgra-mov") : "none",
           options->capture);
    start = tr_now_ns();
    for (frame = 0; frame < options->frames; ++frame) {
        uint64_t begin, captured;
        size_t y;
        if (options->paced &&
            tr_wait_until_ns(start + frame_deadline(options, frame)))
            goto cleanup;
        begin = tr_now_ns();
        if (options->capture) {
            double stages[3];
            if (capture_bgra(options, &state, stages))
                goto cleanup;
            if (state.width != options->width || state.height != options->height) {
                fprintf(stderr, "Raw capture geometry changed; stopping\n");
                goto cleanup;
            }
            for (y = 0; y < options->height; ++y) {
                size_t source_y = state.gl.context ? options->height - 1 - y : y;
                memcpy(packed + y * options->width * 4,
                       state.pixels + source_y * state.stride, options->width * 4);
            }
        } else
            for (y = 0; y < options->height; ++y) {
                unsigned x;
                for (x = 0; x < options->width; ++x) {
                    uint8_t *pixel = packed + (y * options->width + x) * 4;
                    pixel[0] = (uint8_t)(frame * 17);
                    pixel[1] = (uint8_t)(x / 16);
                    pixel[2] = (uint8_t)(y / 16);
                    pixel[3] = 255;
                }
            }
        captured = tr_now_ns();
        capture_ms[frame] = (captured - begin) / 1e6;
        {
            uint8_t *payload;
            size_t payload_bytes;
            int64_t pts = frame;
            if (raw_frame_data(&converter, options, packed, &payload, &payload_bytes))
                goto cleanup;
            if (options->path &&
                movie_write_raw(&output, payload, payload_bytes, pts, options))
                goto cleanup;
        }
        writer_ms[frame] = (tr_now_ns() - captured) / 1e6;
        if (tr_now_ns() - begin > frame_deadline(options, 1))
            ++over_budget;
    }
    finish = tr_now_ns();
    if (movie_close(&output))
        goto release;
    durable_finish = tr_now_ns();
    tr_report("raw-capture-and-row-pack", capture_ms, options->frames, finish - start);
    tr_report("raw-frame-writer", writer_ms, options->frames, finish - start);
    printf("raw_frames=%u work_over_frame_budget=%u bytes=%llu "
           "close_fsync_ms=%.3f durable_total_fps=%.3f "
           "capture_and_durable_MBps=%.3f gameplay_verified=0\n",
           options->frames, over_budget,
           (unsigned long long)((uint64_t)options->width * options->height *
                               (options->bgr24 ? 3 : 4) * options->frames),
           (durable_finish - finish) / 1e6,
           options->frames * 1e9 / (durable_finish - start),
           (uint64_t)options->width * options->height * (options->bgr24 ? 3 : 4) *
           options->frames * 1e3 / (durable_finish - start));
    result = 0;
    goto release;
cleanup:
    movie_close(&output);
release:
    capture_close(&state);
    raw_converter_close(&converter);
    av_free(packed);
    free(capture_ms);
    free(writer_ms);
    return result;
}

enum frame_state {
    FRAME_FREE, FRAME_CAPTURING, FRAME_QUEUED, FRAME_ENCODING, FRAME_HELD
};

#define FRAME_POOL_SIZE 5

typedef struct {
    const media_options *options;
    x264_t *encoder;
    x264_picture_t encode_picture;
    struct SwsContext *encode_scale;
    unsigned capture_width, capture_height;
    uint8_t *raw_pixels[FRAME_POOL_SIZE];
    movie output;
    raw_converter converter;
    enum frame_state state[FRAME_POOL_SIZE];
    int queue[2], count, finished, failed;
    uint64_t captured_at[FRAME_POOL_SIZE];
    uint64_t queued_at[FRAME_POOL_SIZE];
    pthread_mutex_t mutex;
    pthread_cond_t ready;
    unsigned dropped, encoded, converted;
    unsigned repeated, source_used, cadence_skips;
    unsigned conversion_cache_hits;
    unsigned dequeued, queue_high_water, queue_evictions, no_free_slots, stale_drops;
    int last_raw;
    uint64_t start_ns, last_source_ns;
    uint8_t *raw_payload;
    size_t raw_bytes;
    double *latency, *encode_time, *convert_time, *io_time;
    double *queue_wait, *frame_age;
} pipeline;

static void thread_check(int status, const char *stage)
{
    if (status) {
        fprintf(stderr, "%s: %s\n", stage, strerror(status));
        exit(EXIT_FAILURE);
    }
}

static void pipeline_fail(pipeline *p, const char *message)
{
    fprintf(stderr, "%s\n", message);
    thread_check(pthread_mutex_lock(&p->mutex), "Pipeline lock");
    p->failed = 1;
    thread_check(pthread_cond_broadcast(&p->ready), "Pipeline wake");
    thread_check(pthread_mutex_unlock(&p->mutex), "Pipeline unlock");
}

static int pipeline_emit(pipeline *p, unsigned repeat)
{
    uint64_t begin = tr_now_ns(), io_begin;
    unsigned frame = p->encoded;
    if (frame >= p->options->frames) {
        pipeline_fail(p, "CFR output exceeded its fixed frame budget");
        return -1;
    }
    if (p->options->raw) {
        if (p->options->path &&
            movie_write_raw(&p->output, p->raw_payload, p->raw_bytes, frame, p->options)) {
            pipeline_fail(p, "CFR raw frame write failed");
            return -1;
        }
    } else {
        x264_nal_t *nals;
        x264_picture_t output;
        int count, bytes;
        p->encode_picture.i_pts = frame;
        bytes = x264_encoder_encode(p->encoder, &nals, &count, &p->encode_picture, &output);
        if (bytes <= 0 || !count || output.i_pts != frame ||
            x264_encoder_delayed_frames(p->encoder)) {
            pipeline_fail(p, "CFR encoder output/timestamp/buffering contract failed");
            return -1;
        }
        io_begin = tr_now_ns();
        if (p->options->path &&
            movie_write(&p->output, nals, bytes, &output, p->options)) {
            pipeline_fail(p, "CFR H.264 movie write failed");
            return -1;
        }
        p->io_time[frame] = (tr_now_ns() - io_begin) / 1e6;
    }
    p->latency[frame] = (tr_now_ns() - p->last_source_ns) / 1e6;
    p->encode_time[frame] = (tr_now_ns() - begin) / 1e6;
    p->repeated += repeat;
    ++p->encoded;
    return 0;
}

static void pipeline_release(pipeline *p, int index)
{
    thread_check(pthread_mutex_lock(&p->mutex), "Frame release lock");
    p->state[index] = FRAME_FREE;
    thread_check(pthread_mutex_unlock(&p->mutex), "Frame release unlock");
}

static void pipeline_hold(pipeline *p, int index)
{
    if (p->last_raw >= 0)
        pipeline_release(p, p->last_raw);
    p->last_raw = index;
    thread_check(pthread_mutex_lock(&p->mutex), "Held frame lock");
    p->state[index] = FRAME_HELD;
    thread_check(pthread_mutex_unlock(&p->mutex), "Held frame unlock");
}

static void *pipeline_encoder(void *opaque)
{
    pipeline *p = opaque;
    unsigned have_image = 0;
    for (;;) {
        int index = -1;
        int64_t target, source_slot;
        uint64_t source_time;
        thread_check(pthread_mutex_lock(&p->mutex), "Encoder lock");
        while (!p->count && !p->finished && !p->failed)
            thread_check(pthread_cond_wait(&p->ready, &p->mutex), "Encoder wait");
        if (p->failed) {
            thread_check(pthread_mutex_unlock(&p->mutex), "Encoder unlock");
            break;
        }
        if (p->count) {
            index = p->queue[0];
            if (p->count == 2)
                p->queue[0] = p->queue[1];
            --p->count;
            p->state[index] = FRAME_ENCODING;
        }
        thread_check(pthread_mutex_unlock(&p->mutex), "Encoder unlock");
        if (index < 0)
            break;
        source_time = p->captured_at[index];
        {
            uint64_t now = tr_now_ns();
            p->queue_wait[p->dequeued] = (now - p->queued_at[index]) / 1e6;
            p->frame_age[p->dequeued++] = (now - source_time) / 1e6;
        }
        if (tr_now_ns() - p->captured_at[index] > UINT64_C(100000000)) {
            thread_check(pthread_mutex_lock(&p->mutex), "Stale frame lock");
            p->state[index] = FRAME_FREE;
            ++p->dropped;
            ++p->stale_drops;
            thread_check(pthread_mutex_unlock(&p->mutex), "Stale frame unlock");
            continue;
        }
        /* Resample fixed cadences; retain actual host times for latency/drop checks. */
        source_slot = av_rescale_q_rnd(source_time - p->start_ns,
            (AVRational){1, 1000000000}, capture_timebase(p->options), AV_ROUND_NEAR_INF);
        target = av_rescale_q_rnd(source_slot, capture_timebase(p->options),
                                  frame_timebase(p->options), AV_ROUND_NEAR_INF);
        if (target >= p->options->frames || target < p->encoded) {
            ++p->cadence_skips;
            pipeline_release(p, index);
            continue;
        }
        if (have_image)
            while (p->encoded < (unsigned)target)
                if (pipeline_emit(p, 1))
                    return NULL;
        if (p->options->raw) {
            if (raw_frame_data(&p->converter, p->options, p->raw_pixels[index],
                               &p->raw_payload, &p->raw_bytes)) {
                pipeline_fail(p, "CFR raw packing failed");
                return NULL;
            }
            pipeline_hold(p, index);
        } else {
            uint64_t convert_begin = tr_now_ns();
            const uint8_t *pixels = p->raw_pixels[index];
            int stride = p->capture_width * 4;
            unsigned reused = converter_uses_cache(p->options) &&
                p->last_raw >= 0 &&
                !memcmp(p->raw_pixels[index], p->raw_pixels[p->last_raw],
                         (size_t)p->capture_width * p->capture_height * 4);
            if (p->options->linear_copy) {
                pixels += (size_t)(p->capture_height - 1) * stride;
                stride = -stride;
            }
            if (!reused && convert_bgra(&p->encode_picture, p->options, pixels,
                              p->capture_width, p->capture_height,
                              stride, &p->encode_scale)) {
                pipeline_fail(p, "Encoder-worker BGRA conversion failed");
                return NULL;
            }
            p->conversion_cache_hits += reused;
            p->convert_time[p->converted++] = (tr_now_ns() - convert_begin) / 1e6;
            if (converter_uses_cache(p->options))
                pipeline_hold(p, index);
            else
                pipeline_release(p, index);
        }
        p->last_source_ns = source_time;
        have_image = 1;
        while (p->encoded < (unsigned)target)
            if (pipeline_emit(p, 1))
                return NULL;
        if (pipeline_emit(p, 0))
            return NULL;
        ++p->source_used;
    }
    if (have_image) {
        int failed;
        thread_check(pthread_mutex_lock(&p->mutex), "Pending frame status lock");
        failed = p->failed;
        thread_check(pthread_mutex_unlock(&p->mutex), "Pending frame status unlock");
        if (!failed)
            while (p->encoded < p->options->frames)
                if (pipeline_emit(p, 1))
                    break;
    }
    return NULL;
}

#define GL_STAGE_COUNT 5

static void gl_stage_totals(const tr_gl_capture *capture, uint64_t totals[GL_STAGE_COUNT])
{
    totals[0] = capture->refresh_ns;
    totals[1] = capture->gpu_copy_ns;
    totals[2] = capture->readback_ns;
    totals[3] = capture->map_ns;
    totals[4] = capture->copy_ns;
}

static int run_pipeline(x264_t *encoder, const media_options *options)
{
    pipeline p;
    capture_state capture = {.scale = NULL};
    tr_display_clock display_clock = {.link = NULL};
    pthread_t worker;
    unsigned initialized = 0, slot, captured = 0, deadline_skips = 0;
    unsigned capture_slots = (unsigned)av_rescale_q_rnd(options->frames,
        frame_timebase(options), capture_timebase(options), AV_ROUND_UP);
    unsigned pending_slot = 0, phase =
        options->snapshot == SNAP_GL_TRIPLE ? 2 :
        options->snapshot == SNAP_GL_PBO || options->snapshot == SNAP_GL_ASYNC ||
        options->snapshot == SNAP_GL_FBO || options->snapshot == SNAP_GL_FBO_STATE ||
        options->snapshot == SNAP_GL_BLIT ? 1 : 0;
    unsigned gpu_slots = phase == 2 ? 3 : 2;
    uint64_t start = 0, finish;
    double *capture_times = calloc(options->frames, sizeof(double));
    double *gl_times[GL_STAGE_COUNT] = {NULL};
    unsigned stage_index;
    int result = -1, worker_started = 0, picture_allocated = 0;
    memset(&p, 0, sizeof(p));
    p.output.fd = -1;
    p.last_raw = -1;
    p.options = options;
    p.encoder = encoder;
    p.capture_width = CGDisplayPixelsWide(CGMainDisplayID());
    p.capture_height = CGDisplayPixelsHigh(CGMainDisplayID());
    p.latency = calloc(options->frames, sizeof(double));
    p.encode_time = calloc(options->frames, sizeof(double));
    p.convert_time = calloc(options->frames, sizeof(double));
    p.io_time = calloc(options->frames, sizeof(double));
    p.queue_wait = calloc(options->frames, sizeof(double));
    p.frame_age = calloc(options->frames, sizeof(double));
    if (!p.latency || !p.encode_time || !capture_times || !p.convert_time || !p.io_time ||
        !p.queue_wait || !p.frame_age ||
        !p.capture_width || !p.capture_height) {
        fprintf(stderr, "Pipeline metrics allocation failed\n");
        goto cleanup;
    }
    if (phase)
        for (stage_index = 0; stage_index < GL_STAGE_COUNT; ++stage_index) {
            gl_times[stage_index] = calloc(options->frames, sizeof(double));
            if (!gl_times[stage_index]) {
                fprintf(stderr, "GL stage metrics allocation failed\n");
                goto cleanup;
            }
        }
    thread_check(pthread_mutex_init(&p.mutex, NULL), "Pipeline mutex init");
    thread_check(pthread_cond_init(&p.ready, NULL), "Pipeline condition init");
    if (options->raw && raw_budget(options))
        goto destroy;
    for (initialized = 0; initialized < FRAME_POOL_SIZE; ++initialized) {
        p.raw_pixels[initialized] = av_mallocz(
            (size_t)p.capture_width * p.capture_height * 4 + AV_INPUT_BUFFER_PADDING_SIZE);
        if (!p.raw_pixels[initialized]) {
            fprintf(stderr, "Pipeline BGRA frame allocation failed\n");
            goto destroy;
        }
    }
    if (!options->raw) {
        if (picture_alloc(&p.encode_picture, options->width, options->height)) {
            fprintf(stderr, "Encoder-worker I420 allocation failed\n");
            goto destroy;
        }
        picture_allocated = 1;
    }
    {
        double warmup[3];
        if (capture_bgra(options, &capture, warmup))
            goto destroy;
        if (capture.width != p.capture_width || capture.height != p.capture_height) {
            fprintf(stderr, "Capture geometry changed during preparation\n");
            goto destroy;
        }
        if (phase) {
            uint64_t prepared;
            if (tr_gl_capture_submit(&capture.gl, 1, tr_now_ns()) ||
                tr_gl_capture_take(&capture.gl, 1, NULL, 0, 0, &prepared))
                goto destroy;
            if (phase == 2 &&
                (tr_gl_capture_submit(&capture.gl, 2, tr_now_ns()) ||
                 tr_gl_capture_take(&capture.gl, 2, NULL, 0, 0, &prepared)))
                goto destroy;
        }
        if (options->raw &&
            (capture.width != options->width || capture.height != options->height)) {
            fprintf(stderr, "Raw pipeline requires native capture dimensions\n");
            goto destroy;
        }
        if (!options->raw) {
            const uint8_t *pixels = capture.pixels;
            int stride = capture.stride;
            if (capture.gl.context) {
                pixels += (capture.height - 1) * capture.stride;
                stride = -stride;
            }
            if (convert_bgra(&p.encode_picture, options, pixels, capture.width,
                              capture.height, stride, &p.encode_scale))
                goto destroy;
        }
    }
    if (options->path && movie_open(&p.output, options, encoder))
        goto destroy;
    if (options->display_clock &&
        tr_display_clock_open(&display_clock, CGMainDisplayID()))
        goto destroy;
    thread_check(pthread_create(&worker, NULL, pipeline_encoder, &p),
                  "Encoder worker creation");
    worker_started = 1;
    printf("pipeline=%s frames_in_pool=%u "
           "queue_limit=2 queue_policy=fifo preprocess_worker=%s "
           "output_timing=cfr output_discarded=%d "
           "production_recorder=0 nominal_fps=%u size=%ux%u storage_format=%s cpu_copy=%s\n",
           options->raw ? "raw-capture-writer-prototype" : "capture-encoder-prototype",
           FRAME_POOL_SIZE,
           options->raw ? "writer" : "encoder",
           !options->path, options->fps, options->width, options->height,
           options->raw ? (options->bgr24 ? "bgr24" : "bgra") : "i420",
           options->linear_copy ? "linear-bottom-up" : "row-flip");
    printf("convert_backend=%s conversion_cache=exact-bgra-comparison cache_enabled=%u "
           "extra_bgra_buffers=0 held_input_slots=%u\n",
           options->raw ? (options->bgr24 ? "raw-bgr24" : "raw-bgra") :
           options->native_convert == CONVERT_VEX_CACHE ? "native-vex-cache" :
           options->native_convert == CONVERT_VEX ? "native-vex" :
           options->native_convert == CONVERT_CACHE ? "native-cache" :
           options->native_convert ? "native" : "sws",
           converter_uses_cache(options),
           converter_uses_cache(options) || options->raw);
    printf("capture_rate_num=%u capture_rate_den=%u capture_fps=%.9f "
           "capture_slots=%u output_slots=%u\n",
           options->capture_num, options->capture_den,
           (double)options->capture_num / options->capture_den, capture_slots, options->frames);
    start = tr_now_ns();
    if (options->display_clock) {
        if (tr_display_clock_anchor(&display_clock, options->fps, options->phase_us, &start) ||
            tr_wait_until_ns(start))
            pipeline_fail(&p, "Display-aligned pacing failed");
        printf("pacing=display-aligned target_fps=%u phase_us=%u\n",
               options->fps, options->phase_us);
    }
    p.start_ns = start;
    if (phase && tr_gl_capture_submit(&capture.gl, pending_slot, start)) {
        pipeline_fail(&p, "Cannot prime asynchronous capture");
    }
    if (phase == 2) {
        if (tr_wait_until_ns(start + capture_deadline(options, 1)) ||
            tr_gl_capture_submit(&capture.gl, 1, tr_now_ns()))
            pipeline_fail(&p, "Cannot prime second asynchronous capture");
    }
    for (slot = 0; slot < capture_slots; ++slot) {
        unsigned i, current_slot;
        int index = -1;
        uint64_t begin;
        uint64_t before[GL_STAGE_COUNT];
        double stages[3];
        if (tr_wait_until_ns(start + capture_deadline(options, slot + phase))) {
            pipeline_fail(&p, "Capture pacing failed");
            break;
        }
        begin = tr_now_ns();
        current_slot = (unsigned)av_rescale_q_rnd(begin - start,
            (AVRational){1, 1000000000}, capture_timebase(options), AV_ROUND_DOWN);
        if (phase)
            current_slot = current_slot >= phase ? current_slot - phase : 0;
        if (current_slot > slot) {
            unsigned skipped = current_slot - slot;
            if (skipped > capture_slots - slot)
                skipped = capture_slots - slot;
            deadline_skips += skipped;
            slot += skipped;
            if (slot >= capture_slots)
                break;
        }
        thread_check(pthread_mutex_lock(&p.mutex), "Capture lock");
        if (!p.failed)
            for (i = 0; i < FRAME_POOL_SIZE; ++i)
                if (p.state[i] == FRAME_FREE) {
                    index = i;
                    p.state[i] = FRAME_CAPTURING;
                    break;
                }
        thread_check(pthread_mutex_unlock(&p.mutex), "Capture unlock");
        if (index < 0) {
            thread_check(pthread_mutex_lock(&p.mutex), "Capture status lock");
            if (p.failed) {
                thread_check(pthread_mutex_unlock(&p.mutex), "Capture status unlock");
                break;
            }
            ++p.dropped;
            ++p.no_free_slots;
            thread_check(pthread_mutex_unlock(&p.mutex), "Capture status unlock");
            if (phase) {
                uint64_t discarded;
                unsigned next = (pending_slot + phase) % gpu_slots;
                int failed;
                if (options->pbo_map_first)
                    failed = tr_gl_capture_take(&capture.gl, pending_slot, NULL,
                                                0, 0, &discarded) ||
                             tr_gl_capture_submit(&capture.gl, next, tr_now_ns());
                else
                    failed = tr_gl_capture_submit(&capture.gl, next, begin) ||
                             tr_gl_capture_take(&capture.gl, pending_slot, NULL,
                                                 0, 0, &discarded);
                if (failed) {
                    pipeline_fail(&p, "Asynchronous no-buffer drain failed");
                    break;
                }
                pending_slot = (pending_slot + 1) % gpu_slots;
            }
            continue;
        }
        if (phase) {
            uint64_t source_time;
            unsigned next = (pending_slot + phase) % gpu_slots;
            int failed;
            gl_stage_totals(&capture.gl, before);
            if (options->pbo_map_first)
                failed = tr_gl_capture_take(&capture.gl, pending_slot, p.raw_pixels[index],
                                            p.capture_width * 4, !options->linear_copy,
                                            &source_time) ||
                         tr_gl_capture_submit(&capture.gl, next, tr_now_ns());
            else
                failed = tr_gl_capture_submit(&capture.gl, next, begin) ||
                         tr_gl_capture_take(&capture.gl, pending_slot, p.raw_pixels[index],
                                             p.capture_width * 4, !options->linear_copy,
                                             &source_time);
            if (failed) {
                pipeline_fail(&p, "Asynchronous capture failed");
                break;
            }
            pending_slot = (pending_slot + 1) % gpu_slots;
            capture_times[captured++] = (tr_now_ns() - begin) / 1e6;
            {
                uint64_t after[GL_STAGE_COUNT];
                gl_stage_totals(&capture.gl, after);
                for (stage_index = 0; stage_index < GL_STAGE_COUNT; ++stage_index)
                    gl_times[stage_index][captured - 1] =
                        (after[stage_index] - before[stage_index]) / 1e6;
            }
            begin = source_time;
        } else {
            size_t y;
            if (capture_bgra(options, &capture, stages) ||
                capture.width != p.capture_width || capture.height != p.capture_height) {
                pipeline_fail(&p, "Pipeline capture failed/geometry changed");
                break;
            }
            for (y = 0; y < p.capture_height; ++y) {
                size_t source_y = capture.gl.context ? p.capture_height - 1 - y : y;
                memcpy(p.raw_pixels[index] + y * p.capture_width * 4,
                       capture.pixels + source_y * capture.stride, p.capture_width * 4);
            }
        }
        if (!phase)
            capture_times[captured++] = (tr_now_ns() - begin) / 1e6;
        p.captured_at[index] = begin;
        thread_check(pthread_mutex_lock(&p.mutex), "Publish lock");
        if (p.failed) {
            p.state[index] = FRAME_FREE;
            thread_check(pthread_mutex_unlock(&p.mutex), "Publish failure unlock");
            break;
        }
        if (p.count == 2) {
            p.state[p.queue[0]] = FRAME_FREE;
            p.queue[0] = p.queue[1];
            --p.count;
            ++p.dropped;
            ++p.queue_evictions;
        }
        p.state[index] = FRAME_QUEUED;
        p.queued_at[index] = tr_now_ns();
        p.queue[p.count++] = index;
        if ((unsigned)p.count > p.queue_high_water)
            p.queue_high_water = p.count;
        thread_check(pthread_cond_signal(&p.ready), "Publish wake");
        thread_check(pthread_mutex_unlock(&p.mutex), "Publish unlock");
    }
    thread_check(pthread_mutex_lock(&p.mutex), "Finish lock");
    p.finished = 1;
    thread_check(pthread_cond_signal(&p.ready), "Finish wake");
    thread_check(pthread_mutex_unlock(&p.mutex), "Finish unlock");
    thread_check(pthread_join(worker, NULL), "Encoder worker join");
    worker_started = 0;
    finish = tr_now_ns();
    if (p.failed || !p.encoded || !captured)
        goto destroy;
    printf("record_host_epoch_ns=%llu timing_clock=mach-host\n",
           (unsigned long long)p.start_ns);
    tr_report(options->raw ? "parallel-raw-capture" : "parallel-bgra-capture",
              capture_times, captured, finish - start);
    tr_report(options->raw ? "parallel-raw-write" : "encoder-convert-encode-write",
              p.encode_time, p.encoded, finish - start);
    if (!options->raw)
        tr_report("encoder-worker-bgra-to-i420", p.convert_time, p.converted, finish - start);
    if (!options->raw && options->path)
        tr_report("h264-buffered-movie-write", p.io_time, p.encoded, finish - start);
    tr_report(options->raw ? "capture-to-raw-write-latency" :
              options->path ? "capture-to-buffered-movie-write-latency" :
                              "capture-to-encoded-output-latency",
              p.latency, p.encoded, finish - start);
    printf("nominal_slots=%u captured=%u %s=%u deadline_skips=%u "
           "queue_or_age_drops=%u writer_not_tested=%d "
           "distinct_gameplay_frames_not_proven=1\n",
           capture_slots, captured, options->raw ? "written" : "encoded",
           p.encoded, deadline_skips, p.dropped, !options->path);
    printf("cfr_source_frames_used=%u cfr_repeated_frames=%u "
           "cfr_cadence_skips=%u repeats_do_not_prove_capture_success=1\n",
           p.source_used, p.repeated, p.cadence_skips);
    printf("conversion_cache_hits=%u conversion_source_frames=%u "
           "cache_hits_are_not_cfr_cadence_repeats=1\n",
           p.conversion_cache_hits, p.converted);
    printf("queue_high_water=%u queue_full_evictions=%u capture_no_free_slots=%u "
           "stale_age_drops=%u dequeued=%u\n",
           p.queue_high_water, p.queue_evictions, p.no_free_slots, p.stale_drops, p.dequeued);
    tr_report("queue-publish-to-dequeue-wait", p.queue_wait, p.dequeued, finish - start);
    tr_report("source-age-at-dequeue", p.frame_age, p.dequeued, finish - start);
    if (capture.gl.reads)
        printf("gl_geometry_check_mean_ms=%.3f gl_transfer_mean_ms=%.3f reads=%llu\n",
               capture.gl.geometry_ns / 1e6 / capture.gl.reads,
               capture.gl.transfer_ns / 1e6 / capture.gl.reads,
               (unsigned long long)capture.gl.reads);
    if (phase)
        printf("pbo_submit_mean_ms=%.3f pbo_map_mean_ms=%.3f pbo_copy_mean_ms=%.3f "
               "pbo_order=%s\n",
               capture.gl.submit_ns / 1e6 / capture.gl.reads,
               capture.gl.map_ns / 1e6 / capture.gl.reads,
               capture.gl.copy_ns / 1e6 / capture.gl.reads,
               options->pbo_map_first ? "map-first" : "submit-first");
    if (phase) {
        const char *names[GL_STAGE_COUNT] = {
            "gl-drawable-refresh-cpu", "gl-copy-draw-cpu", "gl-readback-submit-cpu",
            "gl-map-wait-cpu", "gl-buffer-copy-cpu"
        };
        printf("gl_stage_timing=cpu-wall-time gpu_execution_time_measured=0\n");
        for (stage_index = 0; stage_index < GL_STAGE_COUNT; ++stage_index)
            tr_report(names[stage_index], gl_times[stage_index], captured, finish - start);
    }
    result = 0;
destroy:
    if (worker_started)
        thread_check(pthread_join(worker, NULL), "Cleanup worker join");
    while (initialized) {
        --initialized;
        av_free(p.raw_pixels[initialized]);
    }
    if (picture_allocated)
        picture_free(&p.encode_picture);
    if (p.encode_scale)
        sws_freeContext(p.encode_scale);
    {
        uint64_t close_begin = tr_now_ns();
        if (movie_close(&p.output))
            result = -1;
        if (options->raw && options->path && start)
            printf("raw_close_fsync_ms=%.3f durable_total_fps=%.3f\n",
                   (tr_now_ns() - close_begin) / 1e6,
                   p.encoded * 1e9 / (tr_now_ns() - start));
    }
    thread_check(pthread_cond_destroy(&p.ready), "Pipeline condition destroy");
    thread_check(pthread_mutex_destroy(&p.mutex), "Pipeline mutex destroy");
cleanup:
    for (stage_index = 0; stage_index < GL_STAGE_COUNT; ++stage_index)
        free(gl_times[stage_index]);
    tr_display_clock_close(&display_clock);
    capture_close(&capture);
    raw_converter_close(&p.converter);
    free(capture_times);
    free(p.latency);
    free(p.encode_time);
    free(p.convert_time);
    free(p.io_time);
    free(p.queue_wait);
    free(p.frame_age);
    return result;
}

static int run(const media_options *options)
{
    x264_param_t parameters;
    x264_t *encoder = NULL;
    x264_picture_t input, output;
    capture_state state = {.scale = NULL};
    movie file;
    double *encoding = calloc(options->frames, sizeof(double));
    double *capture = calloc(options->frames, sizeof(double));
    double *stages = calloc(options->frames * 3, sizeof(double));
    uint64_t start = 0, end, bytes_total = 0;
    unsigned frame, over_budget = 0;
    int result = -1, picture_allocated = 0;
    memset(&file, 0, sizeof(file));
    file.fd = -1;
    if (!encoding || !capture || !stages) {
        fprintf(stderr, "Media metrics allocation failed\n");
        goto cleanup;
    }
    if (x264_param_default_preset(&parameters, "ultrafast", "zerolatency") < 0) {
        fprintf(stderr, "Cannot initialize x264 preset\n");
        goto cleanup;
    }
    parameters.i_width = options->width;
    parameters.i_height = options->height;
    parameters.i_csp = X264_CSP_I420;
    parameters.i_threads = options->threads;
    parameters.i_fps_num = options->rate_num;
    parameters.i_fps_den = options->rate_den;
    parameters.i_timebase_num = options->rate_den;
    parameters.i_timebase_den = options->rate_num;
    parameters.b_vfr_input = 0;
    parameters.b_repeat_headers = 0;
    parameters.b_annexb = 1;
    parameters.i_keyint_max = options->fps * 2;
    parameters.vui.b_fullrange = 0;
    parameters.vui.i_colorprim = 1;
    parameters.vui.i_transfer = 1;
    parameters.vui.i_colmatrix = 1;
    parameters.vui.i_chroma_loc = options->native_convert ? 1 : 0;
    parameters.i_log_level = X264_LOG_WARNING;
    if (x264_param_apply_profile(&parameters, "baseline") < 0) {
        fprintf(stderr, "Cannot configure H.264 baseline profile\n");
        goto cleanup;
    }
    encoder = x264_encoder_open(&parameters);
    if (!encoder) {
        fprintf(stderr, "Cannot open x264 encoder\n");
        goto cleanup;
    }
    if (options->pipeline) {
        result = run_pipeline(encoder, options);
        goto cleanup;
    }
    if (picture_alloc(&input, options->width, options->height)) {
        fprintf(stderr, "Cannot allocate aligned I420 frame\n");
        goto cleanup;
    }
    picture_allocated = 1;
    if (options->path && movie_open(&file, options, encoder))
        goto cleanup;
    printf("source=%s output=%ux%u nominal_fps=%u threads=%u "
           "encoder=x264-software preset=ultrafast profile=baseline "
           "lookahead=0 bframes=0 realtime_recorder=0 audio=none\n",
           options->capture ? "display" : "synthetic-moving-pattern",
           options->width, options->height, options->fps, options->threads);
    if (options->capture)
        printf("native_display=%lux%lu aspect_ratio=letterbox "
               "capture_pacing=%u snapshot_backend=%s "
               "timestamps=synthetic_no_realtime_sync\n",
               (unsigned long)CGDisplayPixelsWide(CGMainDisplayID()),
               (unsigned long)CGDisplayPixelsHigh(CGMainDisplayID()), options->paced,
               options->snapshot == SNAP_GL_BLIT ? "legacy-cgl-blit" :
               options->snapshot == SNAP_GL_FBO_STATE ? "legacy-cgl-fbo-state" :
               options->snapshot == SNAP_GL_FBO ? "legacy-cgl-private-fbo" :
               options->snapshot == SNAP_GL_TRIPLE ? "legacy-cgl-triple-texture" :
               options->snapshot == SNAP_GL_ASYNC ? "legacy-cgl-double-texture" :
               options->snapshot == SNAP_GL_PBO ? "legacy-cgl-pbo" :
               options->snapshot == SNAP_GL_TEXTURE ? "legacy-cgl-shared-texture" :
               options->snapshot == SNAP_GL ? "legacy-cgl" :
               options->snapshot == SNAP_WINDOWS ? "window-composite" : "display");
    start = tr_now_ns();
    for (frame = 0; frame < options->frames; ++frame) {
        uint64_t begin, encode_begin;
        x264_nal_t *nals;
        int count, bytes;
        if (options->paced &&
            tr_wait_until_ns(start + frame_deadline(options, frame)))
            goto cleanup;
        begin = tr_now_ns();
        if (options->capture) {
            double times[3];
            if (capture_frame(&input, options, &state, times))
                goto cleanup;
            stages[frame] = times[0];
            stages[options->frames + frame] = times[1];
            stages[options->frames * 2 + frame] = times[2];
        } else
            synthetic_frame(&input, options->width, options->height, frame);
        encode_begin = tr_now_ns();
        capture[frame] = (encode_begin - begin) / 1e6;
        input.i_pts = frame;
        bytes = x264_encoder_encode(encoder, &nals, &count, &input, &output);
        end = tr_now_ns();
        encoding[frame] = (end - encode_begin) / 1e6;
        if (bytes <= 0 || !count || output.i_pts != (int64_t)frame) {
            fprintf(stderr, "Encoding failed or unexpected buffering at frame %u\n",
                    frame);
            goto cleanup;
        }
        bytes_total += bytes;
        if (end - begin > frame_deadline(options, 1))
            ++over_budget;
        if (options->path && movie_write(&file, nals, bytes, &output, options))
            goto cleanup;
    }
    end = tr_now_ns();
    tr_report("x264-encode-only", encoding, options->frames, end - start);
    tr_report(options->capture ? "snapshot-materialize-sws-i420" : "synthetic-fill",
              capture, options->frames, end - start);
    if (options->capture) {
        tr_report("cg-snapshot", stages, options->frames, end - start);
        tr_report("native-bgra-materialize", stages + options->frames,
                  options->frames, end - start);
        tr_report("aligned-sws-letterbox-i420", stages + options->frames * 2,
                  options->frames, end - start);
    }
    printf("frames_encoded=%u work_over_frame_budget=%u encoded_bytes=%llu "
           "bitrate_mbps=%.3f complete_pipeline_latency_not_proven=1\n",
           options->frames, over_budget, (unsigned long long)bytes_total,
           bytes_total * 8.0 * options->fps / options->frames / 1e6);
    result = 0;
cleanup:
    if (movie_close(&file))
        result = -1;
    capture_close(&state);
    if (picture_allocated) picture_free(&input);
    if (encoder) x264_encoder_close(encoder);
    free(capture);
    free(encoding);
    free(stages);
    return result;
}

static int pictures_equal(const x264_picture_t *a, const x264_picture_t *b,
                          unsigned width, unsigned height)
{
    unsigned plane, y;
    for (plane = 0; plane < 3; ++plane) {
        unsigned divisor = plane ? 2 : 1;
        for (y = 0; y < height / divisor; ++y)
            if (memcmp(a->img.plane[plane] + (size_t)y * a->img.i_stride[plane],
                       b->img.plane[plane] + (size_t)y * b->img.i_stride[plane],
                       width / divisor))
                return 0;
    }
    return 1;
}

static int run_convert_bench(const media_options *options)
{
    uint8_t *frames[FRAME_POOL_SIZE] = {NULL};
    x264_picture_t output, reference;
    struct SwsContext *scale = NULL;
    double *samples = calloc(options->frames, sizeof(double));
    size_t bytes = (size_t)options->width * options->height * 4, pixel;
    unsigned i, frame, last = 0, output_allocated = 0, reference_allocated = 0;
    unsigned cache_hits = 0;
    const uint8_t *previous = NULL;
    uint64_t start, end;
    int result = -1;
    if (!samples || picture_alloc(&output, options->width, options->height)) {
        fprintf(stderr, "Cannot allocate CPU converter benchmark\n");
        goto cleanup;
    }
    output_allocated = 1;
    if (picture_alloc(&reference, options->width, options->height)) {
        fprintf(stderr, "Cannot allocate converter reference\n");
        goto cleanup;
    }
    reference_allocated = 1;
    for (i = 0; i < FRAME_POOL_SIZE; ++i) {
        unsigned seed = options->cpu_pattern == 2 ? 0 :
                        options->cpu_pattern == 1 ? i / 2 : i;
        frames[i] = av_malloc(bytes);
        if (!frames[i]) {
            fprintf(stderr, "Cannot allocate bounded converter input pool\n");
            goto cleanup;
        }
        for (pixel = 0; pixel < bytes; pixel += 4) {
            frames[i][pixel] = (uint8_t)(pixel * 73 + seed * 41);
            frames[i][pixel + 1] = (uint8_t)(pixel / 17 + seed * 53);
            frames[i][pixel + 2] = (uint8_t)(pixel / 31 + seed * 67);
            frames[i][pixel + 3] = 255;
        }
        if (tr_native_i420(frames[i], options->width * 4, options->width,
                            options->height, reference.img.plane, reference.img.i_stride, 0) ||
            convert_bgra(&output, options, frames[i], options->width, options->height,
                          options->width * 4, &scale) ||
            !pictures_equal(&output, &reference, options->width, options->height)) {
            fprintf(stderr, "CPU converter failed scalar-reference equality\n");
            goto cleanup;
        }
    }
    start = tr_now_ns();
    for (frame = 0; frame < options->frames; ++frame) {
        uint64_t begin = tr_now_ns();
        last = frame % (options->cpu_pattern == 1 ? 4 : FRAME_POOL_SIZE);
        unsigned reused = converter_uses_cache(options) && previous &&
                          !memcmp(frames[last], previous, bytes);
        if (!reused && convert_bgra(&output, options, frames[last], options->width, options->height,
                          options->width * 4, &scale))
            goto cleanup;
        cache_hits += reused;
        previous = frames[last];
        samples[frame] = (tr_now_ns() - begin) / 1e6;
    }
    end = tr_now_ns();
    if (tr_native_i420(frames[last], options->width * 4, options->width, options->height,
                        reference.img.plane, reference.img.i_stride, 0) ||
        !pictures_equal(&output, &reference, options->width, options->height)) {
        fprintf(stderr, "Timed CPU converter output failed reference equality\n");
        goto cleanup;
    }
    printf("cpu_benchmark=converter-only video_output=0 input_pool=%u input_bytes=%llu "
           "pattern=%s scalar_reference_equal=1 cpu_flags=0x%x cache_hits=%u\n",
           FRAME_POOL_SIZE, (unsigned long long)(bytes * FRAME_POOL_SIZE),
           options->cpu_pattern == 2 ? "static" : options->cpu_pattern == 1 ?
           "repeat-pairs" : "moving", options->cpu_flags, cache_hits);
    tr_report(options->native_convert == CONVERT_VEX_CACHE ? "native-vex-cache-convert" :
              options->native_convert == CONVERT_CACHE ? "native-cache-convert" :
              options->native_convert == CONVERT_VEX ? "native-vex-convert" :
              "native-sse2-convert", samples, options->frames, end - start);
    result = 0;
cleanup:
    for (i = 0; i < FRAME_POOL_SIZE; ++i)
        av_free(frames[i]);
    if (scale) sws_freeContext(scale);
    if (reference_allocated) picture_free(&reference);
    if (output_allocated) picture_free(&output);
    free(samples);
    return result;
}

int main(int argc, char **argv)
{
    media_options options = {
        .width = 1280, .height = 720, .frames = 120, .fps = 30,
        .threads = 2, .timeout = 30, .refresh_drawable = 1
    };
    int i, cpu_bench;
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc < 2 || (strcmp(argv[1], "encode") && strcmp(argv[1], "capture") &&
                    strcmp(argv[1], "raw") && strcmp(argv[1], "raw-encode") &&
                    strcmp(argv[1], "convert-bench"))) {
        fprintf(stderr, "Usage: tinyrec-media-probe encode|capture|raw|raw-encode|convert-bench "
                        "[--width N --height N --frames N --fps N --threads N] "
                        "[--snapshot display|windows|gl|gl-texture|gl-pbo|gl-async|gl-triple|gl-fbo|gl-fbo-state|gl-blit] "
                        "[--paced 0|1 --pipeline 0|1 --timeout N --cpu-copy row-flip|linear] "
                        "[--raw-format bgra|bgr24 --output NEW.mov|NEW.mp4]\n");
        return 2;
    }
    cpu_bench = !strcmp(argv[1], "convert-bench");
    if (cpu_bench) options.native_convert = CONVERT_NATIVE;
    options.raw = !strcmp(argv[1], "raw") || !strcmp(argv[1], "raw-encode");
    options.capture = !strcmp(argv[1], "capture") || !strcmp(argv[1], "raw");
    if (options.raw && options.capture) {
        options.width = CGDisplayPixelsWide(CGMainDisplayID());
        options.height = CGDisplayPixelsHigh(CGMainDisplayID());
    }
    for (i = 2; i < argc; i += 2) {
        unsigned *value = NULL, minimum = 16, maximum = 4096;
        if (i + 1 == argc) {
            fprintf(stderr, "Missing value for %s\n", argv[i]);
            return 2;
        }
        if (cpu_bench && strcmp(argv[i], "--width") && strcmp(argv[i], "--height") &&
            strcmp(argv[i], "--frames") && strcmp(argv[i], "--timeout") &&
            strcmp(argv[i], "--convert") && strcmp(argv[i], "--cpu-pattern")) {
            fprintf(stderr, "Option not supported by CPU-only benchmark: %s\n", argv[i]);
            return 2;
        }
        if (!strcmp(argv[i], "--width")) value = &options.width;
        else if (!strcmp(argv[i], "--height")) value = &options.height;
        else if (!strcmp(argv[i], "--frames")) {
            value = &options.frames; minimum = 1; maximum = 10000;
        } else if (!strcmp(argv[i], "--fps")) {
            if (!strcmp(argv[i + 1], "native") || !strcmp(argv[i + 1], "auto")) {
                options.native_rate = 1;
                continue;
            }
            options.native_rate = 0;
            value = &options.fps; minimum = 1; maximum = 120;
        } else if (!strcmp(argv[i], "--threads")) {
            value = &options.threads; minimum = 1; maximum = 4;
        } else if (!strcmp(argv[i], "--window")) {
            unsigned window;
            if (tr_parse_uint(argv[i + 1], 1, UINT32_MAX, &window)) {
                fprintf(stderr, "Invalid window ID\n");
                return 2;
            }
            options.window = window;
            options.snapshot = SNAP_WINDOWS;
            continue;
        } else if (!strcmp(argv[i], "--refresh-drawable")) {
            value = &options.refresh_drawable; minimum = 0; maximum = 1;
        } else if (!strcmp(argv[i], "--convert")) {
            if (options.raw ||
                (strcmp(argv[i + 1], "sws") && strcmp(argv[i + 1], "native") &&
                 strcmp(argv[i + 1], "native-vex") && strcmp(argv[i + 1], "native-cache") &&
                 strcmp(argv[i + 1], "native-vex-cache"))) {
                fprintf(stderr, "Conversion must be sws, native, native-vex, native-cache or native-vex-cache in an H.264 probe\n");
                return 2;
            }
            options.native_convert = !strcmp(argv[i + 1], "native-vex-cache") ? CONVERT_VEX_CACHE :
                                     !strcmp(argv[i + 1], "native-cache") ? CONVERT_CACHE :
                                     !strcmp(argv[i + 1], "native-vex") ? CONVERT_VEX :
                                     !strcmp(argv[i + 1], "native") ? CONVERT_NATIVE : CONVERT_SWS;
            continue;
        } else if (!strcmp(argv[i], "--cpu-pattern")) {
            if (!cpu_bench ||
                (strcmp(argv[i + 1], "moving") && strcmp(argv[i + 1], "repeat") &&
                 strcmp(argv[i + 1], "static"))) {
                fprintf(stderr, "CPU pattern requires convert-bench and moving, repeat or static\n");
                return 2;
            }
            options.cpu_pattern = !strcmp(argv[i + 1], "static") ? 2 :
                                  !strcmp(argv[i + 1], "repeat") ? 1 : 0;
            continue;
        } else if (!strcmp(argv[i], "--pbo-order")) {
            if (strcmp(argv[i + 1], "map-first") && strcmp(argv[i + 1], "submit-first")) {
                fprintf(stderr, "PBO order must be map-first or submit-first\n");
                return 2;
            }
            options.pbo_map_first = !strcmp(argv[i + 1], "map-first");
            continue;
        } else if (!strcmp(argv[i], "--cpu-copy")) {
            if (strcmp(argv[i + 1], "row-flip") && strcmp(argv[i + 1], "linear")) {
                fprintf(stderr, "CPU copy must be row-flip or linear\n");
                return 2;
            }
            options.linear_copy = !strcmp(argv[i + 1], "linear");
            continue;
        } else if (!strcmp(argv[i], "--clock")) {
            if (strcmp(argv[i + 1], "host") && strcmp(argv[i + 1], "display")) {
                fprintf(stderr, "Clock must be host or display\n");
                return 2;
            }
            options.display_clock = !strcmp(argv[i + 1], "display");
            continue;
        } else if (!strcmp(argv[i], "--phase-us")) {
            value = &options.phase_us; minimum = 0; maximum = 16000;
        } else if (!strcmp(argv[i], "--timeout")) {
            value = &options.timeout; minimum = 1; maximum = 3600;
        } else if (!strcmp(argv[i], "--output")) {
            options.path = argv[i + 1];
            continue;
        } else if (!strcmp(argv[i], "--raw-format")) {
            if (!options.raw ||
                (strcmp(argv[i + 1], "bgra") && strcmp(argv[i + 1], "bgr24"))) {
                fprintf(stderr, "Raw format must be bgra or bgr24, in a raw probe\n");
                return 2;
            }
            options.bgr24 = !strcmp(argv[i + 1], "bgr24");
            continue;
        } else if (!strcmp(argv[i], "--snapshot")) {
            if (strcmp(argv[i + 1], "display") && strcmp(argv[i + 1], "windows") &&
                strcmp(argv[i + 1], "gl") && strcmp(argv[i + 1], "gl-texture") &&
                strcmp(argv[i + 1], "gl-pbo") && strcmp(argv[i + 1], "gl-async") &&
                strcmp(argv[i + 1], "gl-triple") && strcmp(argv[i + 1], "gl-fbo") &&
                strcmp(argv[i + 1], "gl-fbo-state") && strcmp(argv[i + 1], "gl-blit")) {
                fprintf(stderr, "Unknown capture backend\n");
                return 2;
            }
            options.snapshot = !strcmp(argv[i + 1], "gl-blit") ? SNAP_GL_BLIT :
                               !strcmp(argv[i + 1], "gl-fbo-state") ? SNAP_GL_FBO_STATE :
                               !strcmp(argv[i + 1], "gl-fbo") ? SNAP_GL_FBO :
                               !strcmp(argv[i + 1], "gl-triple") ? SNAP_GL_TRIPLE :
                               !strcmp(argv[i + 1], "gl-async") ? SNAP_GL_ASYNC :
                               !strcmp(argv[i + 1], "gl-pbo") ? SNAP_GL_PBO :
                               !strcmp(argv[i + 1], "gl-texture") ? SNAP_GL_TEXTURE :
                               !strcmp(argv[i + 1], "gl") ? SNAP_GL :
                               !strcmp(argv[i + 1], "windows") ? SNAP_WINDOWS :
                               SNAP_DISPLAY;
            continue;
        } else if (!strcmp(argv[i], "--paced")) {
            value = &options.paced; minimum = 0; maximum = 1;
        } else if (!strcmp(argv[i], "--pipeline")) {
            value = &options.pipeline; minimum = 0; maximum = 1;
        }
        if (!value || tr_parse_uint(argv[i + 1], minimum, maximum, value)) {
            fprintf(stderr, "Invalid option: %s %s\n", argv[i], argv[i + 1]);
            return 2;
        }
    }
    if ((options.width & 1) || (options.height & 1)) {
        fprintf(stderr, "I420 requires even output dimensions\n");
        return 2;
    }
    options.cpu_flags = av_get_cpu_flags();
    if (options.native_convert == CONVERT_VEX || options.native_convert == CONVERT_VEX_CACHE) {
#if defined(TR_HAVE_VEX_CONVERT)
        if (!(options.cpu_flags & AV_CPU_FLAG_AVX)) {
            fprintf(stderr, "native-vex requires runtime CPU and OS AVX support\n");
            return 2;
        }
#else
        fprintf(stderr, "native-vex was not built for this architecture\n");
        return 2;
#endif
    }
    if (cpu_bench) {
        if (!options.native_convert) {
            fprintf(stderr, "CPU reference benchmark requires a native converter\n");
            return 2;
        }
        if (tr_watchdog_start(options.timeout)) return 1;
        return run_convert_bench(&options) ? 1 : 0;
    }
    if (converter_uses_cache(&options) && (!options.capture || !options.pipeline)) {
        fprintf(stderr, "Cached conversion requires pipeline capture or convert-bench\n");
        return 2;
    }
    if (options.linear_copy &&
        (!options.capture || !options.pipeline || options.raw ||
         (options.snapshot != SNAP_GL_PBO && options.snapshot != SNAP_GL_FBO &&
          options.snapshot != SNAP_GL_FBO_STATE && options.snapshot != SNAP_GL_BLIT))) {
        fprintf(stderr, "Linear CPU copy requires pipeline H.264 PBO/FBO capture\n");
        return 2;
    }
    options.rate_num = options.fps;
    options.rate_den = 1;
    options.capture_num = options.fps;
    options.capture_den = 1;
    if (options.native_rate || options.capture) {
        unsigned numerator, denominator;
        int reduced_num, reduced_den;
        if (tr_display_clock_rate(CGMainDisplayID(), &numerator, &denominator))
            return 1;
        av_reduce(&reduced_num, &reduced_den, numerator, denominator, INT_MAX);
        if (options.native_rate) {
            options.rate_num = reduced_num;
            options.rate_den = reduced_den;
            options.fps = (unsigned)((double)options.rate_num / options.rate_den + 0.5);
        }
        if ((uint64_t)options.rate_num * reduced_den >
            (uint64_t)reduced_num * options.rate_den) {
            options.capture_num = reduced_num;
            options.capture_den = reduced_den;
        } else {
            options.capture_num = options.rate_num;
            options.capture_den = options.rate_den;
        }
    }
    printf("output_timing=cfr fps_num=%u fps_den=%u fps=%.9f policy=%s\n",
           options.rate_num, options.rate_den,
           (double)options.rate_num / options.rate_den,
           options.native_rate ? "native-display" : "explicit-integer");
    if (options.capture && options.path && !options.pipeline) {
        fprintf(stderr, "Realtime CFR file recording requires --pipeline 1\n");
        return 2;
    }
    if (options.capture && options.path && !options.refresh_drawable &&
        options.snapshot >= SNAP_GL) {
        fprintf(stderr, "Unrefreshed GL drawables are static diagnostic snapshots; "
                        "not a valid recording backend\n");
        return 2;
    }
    if (options.pipeline && !options.capture) {
        fprintf(stderr, "Pipeline recording requires a capture source\n");
        return 2;
    }
    if (tr_watchdog_start(options.timeout))
        return 1;
    {
        int cpu = options.cpu_flags;
        printf("cpu_dispatch=runtime flags=0x%x sse2=%d ssse3=%d avx_os_usable=%d\n",
               cpu, !!(cpu & AV_CPU_FLAG_SSE2), !!(cpu & AV_CPU_FLAG_SSSE3),
               !!(cpu & AV_CPU_FLAG_AVX));
    }
    if (options.raw && options.pipeline)
        return run_pipeline(NULL, &options) ? 1 : 0;
    return (options.raw ? run_raw(&options) : run(&options)) ? 1 : 0;
}
