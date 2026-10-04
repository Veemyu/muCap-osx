#include "display_clock.h"
#include "metrics.h"
#include "pacing.h"

#include <libkern/OSAtomic.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>

int tr_display_clock_rate(CGDirectDisplayID display, unsigned *numerator,
                          unsigned *denominator)
{
    CVDisplayLinkRef link = NULL;
    CVTime period;
    CVReturn status = CVDisplayLinkCreateWithCGDisplay(display, &link);
    if (status != kCVReturnSuccess) {
        fprintf(stderr, "Cannot discover native display rate: %d\n", status);
        return -1;
    }
    period = CVDisplayLinkGetNominalOutputVideoRefreshPeriod(link);
    CVDisplayLinkRelease(link);
    if (period.timeScale <= 0 || period.timeValue <= 0 ||
        period.timeValue > UINT_MAX || (period.flags & kCVTimeIsIndefinite)) {
        fprintf(stderr, "Native display has no usable fixed nominal rate\n");
        return -1;
    }
    *numerator = period.timeScale;
    *denominator = (unsigned)period.timeValue;
    return 0;
}

static CVReturn clock_tick(CVDisplayLinkRef link, const CVTimeStamp *now,
    const CVTimeStamp *output, CVOptionFlags input_flags, CVOptionFlags *output_flags,
    void *opaque)
{
    tr_display_clock *clock = opaque;
    int64_t previous;
    (void)link; (void)now; (void)input_flags; (void)output_flags;
    if (!(output->flags & kCVTimeStampHostTimeValid))
        return kCVReturnInvalidArgument;
    previous = OSAtomicAdd64Barrier(0, &clock->output_ticks);
    while (!OSAtomicCompareAndSwap64Barrier(previous, output->hostTime, &clock->output_ticks))
        previous = OSAtomicAdd64Barrier(0, &clock->output_ticks);
    return kCVReturnSuccess;
}

void tr_display_clock_close(tr_display_clock *clock)
{
    if (clock->link) {
        CVReturn status = CVDisplayLinkStop(clock->link);
        if (status != kCVReturnSuccess && status != kCVReturnDisplayLinkNotRunning)
            fprintf(stderr, "Display clock stop failed: %d\n", status);
        CVDisplayLinkRelease(clock->link);
    }
    memset(clock, 0, sizeof(*clock));
}

int tr_display_clock_open(tr_display_clock *clock, CGDirectDisplayID display)
{
    CVReturn status;
    CVTime period;
    memset(clock, 0, sizeof(*clock));
    status = CVDisplayLinkCreateWithCGDisplay(display, &clock->link);
    if (status != kCVReturnSuccess) {
        fprintf(stderr, "Display clock creation failed: %d\n", status);
        return -1;
    }
    period = CVDisplayLinkGetNominalOutputVideoRefreshPeriod(clock->link);
    if (period.timeScale <= 0 || period.timeValue <= 0 ||
        period.timeValue > UINT_MAX || (period.flags & kCVTimeIsIndefinite)) {
        fprintf(stderr, "Display clock has no usable rational refresh period\n");
        tr_display_clock_close(clock);
        return -1;
    }
    clock->rate_num = period.timeScale;
    clock->rate_den = (unsigned)period.timeValue;
    printf("display_clock_nominal_hz=%.6f numerator=%d denominator=%lld\n",
        period.timeValue ? (double)period.timeScale / period.timeValue : 0.0,
        period.timeScale, (long long)period.timeValue);
    status = CVDisplayLinkSetOutputCallback(clock->link, clock_tick, clock);
    if (status == kCVReturnSuccess)
        status = CVDisplayLinkStart(clock->link);
    if (status != kCVReturnSuccess) {
        fprintf(stderr, "Display clock start/callback failed: %d\n", status);
        tr_display_clock_close(clock);
        return -1;
    }
    return 0;
}

int tr_display_clock_next(tr_display_clock *clock, uint64_t minimum,
                           unsigned phase_us, uint64_t *deadline)
{
    uint64_t ticks = (uint64_t)OSAtomicAdd64Barrier(0, &clock->output_ticks);
    uint64_t anchor, phase = (uint64_t)phase_us * 1000;
    if (!ticks) {
        fprintf(stderr, "Display clock has no live host timestamp\n");
        return -1;
    }
    anchor = tr_ticks_to_ns(ticks);
    {
        uint64_t now = tr_now_ns();
        if (now > anchor && now - anchor > UINT64_C(250000000)) {
            fprintf(stderr, "Display clock host timestamp is stale\n");
            return -1;
        }
    }
    if (anchor > UINT64_MAX - phase) {
        fprintf(stderr, "Display phase overflow\n");
        return -1;
    }
    return tr_pacing_next_ns(anchor + phase, minimum, clock->rate_num,
                              clock->rate_den, deadline);
}

int tr_display_clock_anchor(tr_display_clock *clock,
                             unsigned phase_us, uint64_t *anchor)
{
    uint64_t deadline = tr_now_ns() + 250000000, ticks;
    do {
        ticks = (uint64_t)OSAtomicAdd64Barrier(0, &clock->output_ticks);
        if (ticks)
            break;
        if (tr_wait_until_ns(tr_now_ns() + 1000000))
            return -1;
    } while (tr_now_ns() < deadline);
    if (!ticks) {
        fprintf(stderr, "Display clock produced no host timestamps\n");
        return -1;
    }
    return tr_display_clock_next(clock, tr_now_ns() + 5000000, phase_us, anchor);
}
