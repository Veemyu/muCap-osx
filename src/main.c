#include "metrics.h"
#include "probe.h"

#include <stdio.h>
#include <string.h>

static void usage(void)
{
    fprintf(stderr,
        "Usage: tinyrec-probe devices\n"
        "       tinyrec-probe capture|gpu|compute|frontbuffer [options]\n"
        "Options: --frames 1..10000 --fps 1..120 --timeout 1..3600 (default 30)\n"
        "         --width 16..4096 --height 16..4096\n"
        "         --display ID | --window ID (capture only)\n"
        "         --texture 0..7 (frontbuffer; 5=FBO, 6=reused-state FBO, 7=blit)\n"
        "Capture reads screen pixels in memory; no images are written.\n"
        "GPU/compute use synthetic data, not desktop/game surfaces.\n");
}

int main(int argc, char **argv)
{
    tr_options options = {
        .width = 1280, .height = 720, .frames = 120, .fps = 30, .timeout = 30
    };
    int i, result;
    options.display = CGMainDisplayID();
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc == 2 && !strcmp(argv[1], "devices"))
        return tr_watchdog_start(30) || tr_devices() ? 1 : 0;
    if (argc < 2 ||
        (strcmp(argv[1], "capture") && strcmp(argv[1], "gpu") &&
         strcmp(argv[1], "compute") && strcmp(argv[1], "frontbuffer"))) {
        usage();
        return 2;
    }
    for (i = 2; i < argc; i += 2) {
        unsigned *value = NULL, maximum = 4096, minimum = 16;
        unsigned id;
        if (i + 1 == argc) {
            usage();
            return 2;
        }
        if (!strcmp(argv[i], "--width"))
            value = &options.width;
        else if (!strcmp(argv[i], "--height"))
            value = &options.height;
        else if (!strcmp(argv[i], "--frames")) {
            value = &options.frames;
            minimum = 1;
            maximum = 10000;
        } else if (!strcmp(argv[i], "--fps")) {
            value = &options.fps;
            minimum = 1;
            maximum = 120;
        } else if (!strcmp(argv[i], "--timeout")) {
            value = &options.timeout;
            minimum = 1;
            maximum = 3600;
        } else if (!strcmp(argv[i], "--texture")) {
            if (strcmp(argv[1], "frontbuffer")) {
                fprintf(stderr, "--texture is a frontbuffer option\n");
                return 2;
            }
            value = &options.texture;
            minimum = 0;
            maximum = 7;
        } else if (!strcmp(argv[i], "--display") ||
                   !strcmp(argv[i], "--window")) {
            if (strcmp(argv[1], "capture") ||
                tr_parse_uint(argv[i + 1], 1, UINT32_MAX, &id)) {
                fprintf(stderr, "Invalid capture source ID\n");
                return 2;
            }
            if (!strcmp(argv[i], "--display"))
                options.display = id;
            else
                options.window = id;
            continue;
        }
        if (!value || tr_parse_uint(argv[i + 1], minimum, maximum, value)) {
            fprintf(stderr, "Invalid option: %s %s\n", argv[i], argv[i + 1]);
            return 2;
        }
    }
    if (tr_watchdog_start(options.timeout))
        return 1;
    if (!strcmp(argv[1], "capture"))
        result = tr_capture_probe(&options);
    else if (!strcmp(argv[1], "gpu"))
        result = tr_gpu_probe(&options);
    else if (!strcmp(argv[1], "compute"))
        result = tr_compute_probe(&options);
    else
        result = tr_frontbuffer_probe(&options);
    return result ? 1 : 0;
}
