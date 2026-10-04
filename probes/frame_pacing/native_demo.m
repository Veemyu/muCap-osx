#import <Cocoa/Cocoa.h>
#include "display_clock.h"
#include "metrics.h"
#include "pacing.h"

#include <OpenGL/OpenGL.h>
#include <OpenGL/gl.h>
#include <libkern/OSAtomic.h>
#include <mach/mach.h>
#include <pthread.h>
#include <sys/resource.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FRAMES 8192

typedef struct {
    unsigned seconds, width, height, swap, pacer, phase_us, lead_us, finish, mp_swaps, work;
    NSOpenGLContext *context;
    volatile int32_t stop, done, reshape;
    NSThread *worker;
    int failed;
    double wake[MAX_FRAMES], draw[MAX_FRAMES], present[MAX_FRAMES];
} demo_state;

static demo_state state;

static int current_thread_cpu_ns(uint64_t *value)
{
    thread_basic_info_data_t info;
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    thread_t thread = mach_thread_self();
    kern_return_t status = thread_info(thread, THREAD_BASIC_INFO,
                                       (thread_info_t)&info, &count);
    kern_return_t released = mach_port_deallocate(mach_task_self(), thread);
    if (status != KERN_SUCCESS || released != KERN_SUCCESS) {
        fprintf(stderr, "Cannot read/release render-thread CPU snapshot: %d/%d\n",
                status, released);
        return -1;
    }
    *value = ((uint64_t)info.user_time.seconds + info.system_time.seconds) * 1000000000 +
             ((uint64_t)info.user_time.microseconds + info.system_time.microseconds) * 1000;
    return 0;
}

static void draw_scene(unsigned frame)
{
    unsigned row, bit, pass;
    float x = (float)((frame * 5) % state.width);
    glClearColor(0.08f, 0.16f, 0.25f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    for (pass = 0; pass < state.work; ++pass) {
        glColor3f(0.1f, 0.2f, 0.3f);
        glRectf(0, 0, state.width, state.height);
    }
    glColor3f(0.9f, 0.2f, 0.1f);
    glRectf(x, 0, x + 12, state.height);
    for (row = 0; row < 4; ++row) {
        float y = state.height * (row + 0.5f) / 4;
        for (bit = 0; bit < 16; ++bit) {
            float value = !!(frame & (1U << bit));
            glColor3f(value, value, value);
            glRectf(8 + bit * 20, y, 24 + bit * 20, y + 12);
        }
    }
}

static void *render_frames(void *opaque)
{
    demo_state *s = opaque;
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    tr_display_clock clock = {.link = NULL};
    CGLContextObj context = [s->context CGLContextObj];
    unsigned frame = 0;
    uint64_t start, end, deadline = 0;
    uint64_t cpu_start, cpu_end;
    GLint swap = s->swap, mp = s->mp_swaps;
    GLint reported_swap;
    CGLError error;
    [s->context makeCurrentContext];
    error = CGLSetParameter(context, kCGLCPSwapInterval, &swap);
    if (error != kCGLNoError) {
        fprintf(stderr, "Cannot set own context swap interval: %d\n", error);
        s->failed = 1;
        goto finish;
    }
    error = CGLGetParameter(context, kCGLCPSwapInterval, &reported_swap);
    if (error != kCGLNoError) {
        fprintf(stderr, "Cannot query own context swap interval: %d\n", error);
        s->failed = 1;
        goto finish;
    }
    if (reported_swap != swap) {
        fprintf(stderr, "Driver did not report the requested swap interval\n");
        s->failed = 1;
        goto finish;
    }
    if (mp && ((error = CGLEnable(context, kCGLCEMPEngine)) != kCGLNoError ||
               (error = CGLSetParameter(context, kCGLCPMPSwapsInFlight, &mp)) != kCGLNoError)) {
        fprintf(stderr, "Requested MP-engine/swap queue unsupported: %d\n", error);
        s->failed = 1;
        goto finish;
    }
    {
        struct sched_param parameters;
        int policy, nice_value, status;
        errno = 0;
        nice_value = getpriority(PRIO_PROCESS, 0);
        status = pthread_getschedparam(pthread_self(), &policy, &parameters);
        if (errno || status) {
            fprintf(stderr, "Cannot inspect own process/thread scheduling\n");
            s->failed = 1;
            goto finish;
        }
        printf("process_nice=%d render_sched_policy=%d render_sched_policy_name=%s render_sched_priority=%d "
               "priority_changed=0\n", nice_value, policy,
               policy == SCHED_OTHER ? "other" : policy == SCHED_FIFO ? "fifo" :
               policy == SCHED_RR ? "rr" : "unknown", parameters.sched_priority);
    }
    if (s->pacer == 1 && tr_display_clock_open(&clock, CGMainDisplayID())) {
        s->failed = 1;
        goto finish;
    }
    printf("present_probe renderer=%s swap_interval_requested=%u swap_interval_reported=%d pacer=%s "
           "finish=%u mp_swaps=%u scene_work=%u source_counter=draw-sequence "
           "display_exclusive=0 physical_present_time_measured=0\n",
           glGetString(GL_RENDERER), s->swap, reported_swap,
           s->pacer == 1 ? "display-native" : s->pacer == 2 ? "integer60" : "swap-driven",
           s->finish, s->mp_swaps, s->work);
    if (s->pacer == 1) {
        uint64_t prepared;
        if (tr_display_clock_anchor(&clock, s->phase_us, &prepared)) {
            s->failed = 1;
            goto finish;
        }
    }
    start = tr_now_ns();
    if (current_thread_cpu_ns(&cpu_start)) {
        s->failed = 1;
        goto finish;
    }
    while (!OSAtomicAdd32Barrier(0, &s->stop) && frame < MAX_FRAMES &&
           tr_now_ns() - start < (uint64_t)s->seconds * 1000000000) {
        uint64_t woke, drawn, ready;
        if (s->pacer == 1) {
            uint64_t lead = (uint64_t)s->lead_us * 1000, target;
            if (tr_display_clock_next(&clock, tr_now_ns() + lead + 1,
                                       s->phase_us, &target)) {
                s->failed = 1;
                break;
            }
            deadline = target - lead;
        } else if (s->pacer == 2) {
            uint64_t now = tr_now_ns();
            if (tr_pacing_next_ns(start, now, 60, 1, &deadline)) {
                s->failed = 1;
                break;
            }
        }
        if (s->pacer && tr_wait_until_ns(deadline)) {
            s->failed = 1;
            break;
        }
        woke = tr_now_ns();
        s->wake[frame] = s->pacer ? (woke - deadline) / 1e6 : 0;
        error = CGLLockContext(context);
        if (error != kCGLNoError) {
            fprintf(stderr, "Cannot lock own GL context: %d\n", error);
            s->failed = 1;
            break;
        }
        if (OSAtomicCompareAndSwap32Barrier(1, 0, &s->reshape))
            [s->context update];
        glViewport(0, 0, s->width, s->height);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, s->width, 0, s->height, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        draw_scene(frame);
        if (s->finish) glFinish();
        drawn = tr_now_ns();
        [s->context flushBuffer];
        ready = tr_now_ns();
        {
            GLenum status = glGetError();
            CGLError unlocked = CGLUnlockContext(context);
            if (status != GL_NO_ERROR || unlocked != kCGLNoError) {
                fprintf(stderr, "Present probe GL/unlock failure: 0x%x/%d\n", status, unlocked);
                s->failed = 1;
                break;
            }
        }
        s->draw[frame] = (drawn - woke) / 1e6;
        s->present[frame] = (ready - drawn) / 1e6;
        ++frame;
    }
    end = tr_now_ns();
    if (current_thread_cpu_ns(&cpu_end)) {
        s->failed = 1;
        goto finish;
    }
    printf("render_thread_cpu_ms=%.3f render_thread_cpu_pct=%.3f "
           "swap_wall_time_is_not_cpu_utilization=1\n",
           (cpu_end - cpu_start) / 1e6,
           (cpu_end - cpu_start) * 100.0 / (end - start));
    printf("present_probe_frames=%u elapsed_ms=%.3f metric_frame_limit=%u "
           "tearing_free_not_proven=1 global_beam_sync=unchanged\n",
           frame, (end - start) / 1e6, frame == MAX_FRAMES);
    if (frame == MAX_FRAMES) {
        fprintf(stderr, "Present probe exceeded its bounded metric frame budget\n");
        s->failed = 1;
    }
    if (frame) {
        tr_report("present-wake-lateness", s->wake, frame, end - start);
        tr_report("own-scene-submit-cpu", s->draw, frame, end - start);
        tr_report("own-swap-return-cpu", s->present, frame, end - start);
    } else {
        fprintf(stderr, "Present probe produced no frames\n");
        s->failed = 1;
    }
finish:
    tr_display_clock_close(&clock);
    [NSOpenGLContext clearCurrentContext];
    [pool drain];
    OSAtomicCompareAndSwap32Barrier(0, 1, &s->done);
    return NULL;
}

@interface ProbeView : NSView
@end
@implementation ProbeView
- (BOOL)acceptsFirstResponder { return YES; }
- (void)keyDown:(NSEvent *)event
{
    if ([event keyCode] == 53)
        OSAtomicCompareAndSwap32Barrier(0, 1, &state.stop);
    else
        [super keyDown:event];
}
@end

@interface ProbeDelegate : NSObject <NSWindowDelegate>
- (void)poll:(NSTimer *)timer;
- (void)render:(id)argument;
@end
@implementation ProbeDelegate
- (void)render:(id)argument
{
    (void)argument;
    render_frames(&state);
}
- (BOOL)windowShouldClose:(id)sender
{
    (void)sender;
    OSAtomicCompareAndSwap32Barrier(0, 1, &state.stop);
    return NO;
}
- (void)windowDidMove:(NSNotification *)notification
{
    (void)notification;
    OSAtomicCompareAndSwap32Barrier(0, 1, &state.reshape);
}
- (void)poll:(NSTimer *)timer
{
    (void)timer;
    if (OSAtomicAdd32Barrier(0, &state.done) && [state.worker isFinished]) {
        [NSApp stop:nil];
        [NSApp postEvent:[NSEvent otherEventWithType:NSApplicationDefined
            location:NSMakePoint(0, 0) modifierFlags:0 timestamp:0 windowNumber:0
            context:nil subtype:0 data1:0 data2:0] atStart:YES];
    }
}
@end

int main(int argc, char **argv)
{
    NSAutoreleasePool *pool;
    NSOpenGLPixelFormat *format;
    NSWindow *window;
    ProbeView *view;
    ProbeDelegate *delegate;
    NSTimer *timer;
    unsigned i;
    NSOpenGLPixelFormatAttribute attributes[] = {
        NSOpenGLPFADoubleBuffer, NSOpenGLPFAAccelerated, NSOpenGLPFANoRecovery,
        NSOpenGLPFAColorSize, 24, 0
    };
    state.seconds = 10; state.width = 640; state.height = 400; state.swap = 1;
    state.lead_us = 15000;
    for (i = 1; i < (unsigned)argc; i += 2) {
        unsigned *value = NULL, minimum = 0, maximum = 1;
        if (i + 1 >= (unsigned)argc) {
            fprintf(stderr, "Missing present-probe option value\n");
            return 2;
        }
        if (!strcmp(argv[i], "--seconds")) {
            value = &state.seconds; minimum = 1; maximum = 30;
        } else if (!strcmp(argv[i], "--swap")) value = &state.swap;
        else if (!strcmp(argv[i], "--finish")) value = &state.finish;
        else if (!strcmp(argv[i], "--mp-swaps")) { value = &state.mp_swaps; maximum = 2; }
        else if (!strcmp(argv[i], "--work")) { value = &state.work; maximum = 64; }
        else if (!strcmp(argv[i], "--phase-us")) { value = &state.phase_us; maximum = 16000; }
        else if (!strcmp(argv[i], "--lead-us")) { value = &state.lead_us; maximum = 16000; }
        else if (!strcmp(argv[i], "--pacer")) {
            if (strcmp(argv[i + 1], "swap") && strcmp(argv[i + 1], "native") &&
                strcmp(argv[i + 1], "60")) {
                fprintf(stderr, "Pacer must be swap, native or60\n");
                return 2;
            }
            state.pacer = !strcmp(argv[i + 1], "native") ? 1 :
                          !strcmp(argv[i + 1], "60") ? 2 : 0;
            continue;
        }
        if (!value || tr_parse_uint(argv[i + 1], minimum, maximum, value)) {
            fprintf(stderr, "Invalid present-probe option: %s\n", argv[i]);
            return 2;
        }
    }
    if (tr_watchdog_start(state.seconds + 10)) return 1;
    pool = [[NSAutoreleasePool alloc] init];
    [NSApplication sharedApplication];
    format = [[NSOpenGLPixelFormat alloc] initWithAttributes:attributes];
    state.context = [[NSOpenGLContext alloc] initWithFormat:format shareContext:nil];
    [format release];
    window = [[NSWindow alloc] initWithContentRect:NSMakeRect(80, 160, state.width, state.height)
        styleMask:NSTitledWindowMask | NSClosableWindowMask backing:NSBackingStoreBuffered defer:NO];
    view = [[ProbeView alloc] initWithFrame:NSMakeRect(0, 0, state.width, state.height)];
    delegate = [[ProbeDelegate alloc] init];
    if (!state.context || !window || !view || !delegate) {
        fprintf(stderr, "Cannot create owned present-probe window/context\n");
        [delegate release]; [view release]; [window release]; [state.context release];
        [pool drain];
        return 1;
    }
    [window setReleasedWhenClosed:NO];
    [window setDelegate:delegate];
    [window setTitle:@"muCap Present Probe (Escape stops)"];
    [window setContentView:view];
    [state.context setView:view];
    [window makeKeyAndOrderFront:nil];
    [window makeFirstResponder:view];
    [NSApp activateIgnoringOtherApps:YES];
    printf("app_bundle=%s CGDisableCoalescedUpdates=%d configuration_is_app_only=1\n",
           [[[NSBundle mainBundle] bundlePath] UTF8String],
           [[[NSBundle mainBundle] objectForInfoDictionaryKey:@"CGDisableCoalescedUpdates"] boolValue]);
    state.worker = [[NSThread alloc] initWithTarget:delegate selector:@selector(render:) object:nil];
    if (!state.worker) {
        fprintf(stderr, "Cannot create render worker\n");
        [window setDelegate:nil]; [state.context clearDrawable]; [window close];
        [delegate release]; [view release]; [window release]; [state.context release]; [pool drain];
        return 1;
    }
    [state.worker start];
    timer = [NSTimer scheduledTimerWithTimeInterval:0.01 target:delegate
                selector:@selector(poll:) userInfo:nil repeats:YES];
    [NSApp run];
    OSAtomicCompareAndSwap32Barrier(0, 1, &state.stop);
    while (![state.worker isFinished])
        [NSThread sleepForTimeInterval:0.001];
    [timer invalidate];
    [window setDelegate:nil];
    [state.context clearDrawable];
    [window close];
    [delegate release]; [view release]; [window release]; [state.context release];
    [state.worker release];
    [pool drain];
    return state.failed ? 1 : 0;
}
