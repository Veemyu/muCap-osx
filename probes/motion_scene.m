#import <Cocoa/Cocoa.h>
#include "metrics.h"
#include "display_clock.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

@interface MotionScene : NSView {
    uint64_t epoch;
    unsigned seconds, draws, skipped, lastFrame;
    double refresh;
    unsigned staticScene;
}
- (id)initWithFrame:(NSRect)frame seconds:(unsigned)duration refresh:(double)rate
    static:(unsigned)still;
- (void)tick:(NSTimer *)timer;
@end

@implementation MotionScene
- (id)initWithFrame:(NSRect)frame seconds:(unsigned)duration refresh:(double)rate
    static:(unsigned)still
{
    self = [super initWithFrame:frame];
    if (self) {
        epoch = tr_now_ns();
        seconds = duration;
        refresh = rate;
        staticScene = still;
        draws = skipped = lastFrame = 0;
    }
    return self;
}
- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque { return YES; }
- (void)tick:(NSTimer *)timer
{
    (void)timer;
    if (tr_now_ns() - epoch >= (uint64_t)seconds * 1000000000) {
        printf("scene_draws=%u scene_clock_frame=%u scene_clock_skips=%u\n",
               draws, lastFrame, skipped);
        fflush(stdout);
        [NSApp terminate:nil];
        return;
    }
    [self setNeedsDisplay:YES];
    [self displayIfNeeded];
    [[self window] flushWindow];
}
- (void)drawRect:(NSRect)dirty
{
    NSRect bounds = [self bounds];
    unsigned frame = staticScene ? 0 : (unsigned)((tr_now_ns() - epoch) / 1e9 * refresh);
    unsigned i;
    (void)dirty;
    if (draws && frame > lastFrame + 1)
        skipped += frame - lastFrame - 1;
    lastFrame = frame;
    ++draws;
    [[NSColor colorWithCalibratedRed:0.15 green:0.25 blue:0.4 alpha:1] setFill];
    [NSBezierPath fillRect:bounds];
    for (i = 0; i < 20; ++i) {
        CGFloat x = (CGFloat)((frame * 5 + i * 97) % (unsigned)bounds.size.width);
        [[NSColor colorWithCalibratedRed:(i % 5) / 4.0
            green:((i + frame / 4) % 7) / 6.0 blue:(i % 3) / 2.0 alpha:1] setFill];
        [NSBezierPath fillRect:NSMakeRect(x, 150 + i * 35, 180, 60)];
    }
    for (i = 0; i < 16; ++i) {
        NSColor *color = (frame & (1U << i)) ? [NSColor whiteColor] : [NSColor blackColor];
        [color setFill];
        [NSBezierPath fillRect:NSMakeRect(16 + i * 28, 64, 24, 24)];
    }
}
@end

int main(int argc, char **argv)
{
    unsigned duration = 45;
    unsigned rate_num, rate_den;
    double refresh;
    NSAutoreleasePool *pool;
    NSWindow *window;
    MotionScene *view;
    if (argc > 3 || (argc >= 2 && tr_parse_uint(argv[1], 5, 120, &duration)) ||
        (argc == 3 && strcmp(argv[2], "static"))) {
        fprintf(stderr, "Usage: motion-scene [5..120 seconds [static]]\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (tr_watchdog_start(duration + 10))
        return 1;
    if (tr_display_clock_rate(CGMainDisplayID(), &rate_num, &rate_den))
        return 1;
    refresh = (double)rate_num / rate_den;
    pool = [[NSAutoreleasePool alloc] init];
    [NSApplication sharedApplication];
    window = [[NSWindow alloc] initWithContentRect:[[NSScreen mainScreen] frame]
        styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
    if (!window) {
        fprintf(stderr, "Cannot create motion-test window\n");
        [pool drain];
        return 1;
    }
    [window setReleasedWhenClosed:NO];
    [window setLevel:NSFloatingWindowLevel];
    view = [[MotionScene alloc] initWithFrame:NSMakeRect(0, 0,
        [[NSScreen mainScreen] frame].size.width, [[NSScreen mainScreen] frame].size.height)
        seconds:duration refresh:refresh static:argc == 3];
    [window setContentView:view];
    [window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    printf("scene=%s duration=%u refresh_hz=%.9f window_id=%ld pid=%ld "
           "exclusive_display=0 counter_origin=16,64 cell=24 step=28 bits=16 static=%u\n",
           argc == 3 ? "quartz-cocoa-static-window" : "quartz-cocoa-moving-window",
           duration, refresh, (long)[window windowNumber], (long)getpid(), (unsigned)(argc == 3));
    [NSTimer scheduledTimerWithTimeInterval:1.0 / refresh target:view
        selector:@selector(tick:) userInfo:nil repeats:YES];
    [NSApp run];
    [window close];
    [view release];
    [window release];
    [pool drain];
    return 0;
}
