/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * X1 Camera.app: a live preview of the front camera through the X1Camera kext's level 4 stream and x1_isp.h.
 * Not a system camera (that is the CMIO extension, C5); a plain window that needs no entitlement.
 *
 *   Space / Cmd-S   take a photo (PNG in ~/Pictures)        M   mirror on/off (on by default, like Photo Booth)
 *   B               colour bars on/off                       Closing the window stops the camera.
 * The kext stops the sensor by itself when nobody reads frames for a few seconds (crash, force quit).
 */
#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>
#import <QuartzCore/QuartzCore.h>
#include <errno.h>
#include <stdatomic.h>
#include <sys/sysctl.h>

#include "../stage1-kc/native-camera/X1CameraABI.h"
#include "x1_isp.h"

enum { OW = 1920, OH = 1080 };

static int setStream(int mode)
{
    return sysctlbyname("debug.x1_camera_stream", NULL, NULL, &mode, sizeof(mode)) == 0 ? 0 : errno;
}

static void releaseFree(void *info, const void *data, size_t size)
{
    (void)info;
    (void)size;
    free((void *)data);
}

@interface CamView : NSView
@property(atomic) BOOL mirror, bars, snap;
@property(atomic) BOOL running;
@property(strong) NSTextField *label;
@end

@implementation CamView {
    NSThread *_worker;
    atomic_bool _framePending;
}

- (BOOL)acceptsFirstResponder { return YES; }

- (void)keyDown:(NSEvent *)e
{
    NSString *c = e.charactersIgnoringModifiers.lowercaseString;
    if ([c isEqualToString:@" "]) self.snap = YES;
    else if ([c isEqualToString:@"m"]) self.mirror = !self.mirror;
    else if ([c isEqualToString:@"b"]) self.bars = !self.bars;
    else [super keyDown:e];
}

- (void)start
{
    self.wantsLayer = YES;
    self.layer.backgroundColor = NSColor.blackColor.CGColor;
    self.layer.contentsGravity = kCAGravityResizeAspect;
    self.mirror = YES;
    self.running = YES;
    atomic_store(&_framePending, false);
    _worker = [[NSThread alloc] initWithTarget:self selector:@selector(loop) object:nil];
    _worker.qualityOfService = NSQualityOfServiceUserInteractive;
    [_worker start];
}

- (void)stop
{
    self.running = NO;
    setStream(0);
}

- (void)status:(NSString *)s
{
    dispatch_async(dispatch_get_main_queue(), ^{ self.label.stringValue = s; });
}

- (void)savePhoto:(CGImageRef)img
{
    NSDateFormatter *f = [NSDateFormatter new];
    f.dateFormat = @"yyyy-MM-dd 'at' HH.mm.ss";
    NSString *dir = [NSHomeDirectory() stringByAppendingPathComponent:@"Pictures"];
    NSString *path = [dir stringByAppendingPathComponent:
                              [NSString stringWithFormat:@"X1 Camera %@.png", [f stringFromDate:[NSDate date]]]];
    CGImageDestinationRef d = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:path],
                                                              CFSTR("public.png"), 1, NULL);
    if (!d) return;
    CGImageDestinationAddImage(d, img, NULL);
    BOOL ok = CGImageDestinationFinalize(d);
    CFRelease(d);
    [self status:ok ? [NSString stringWithFormat:@"saved %@", path.lastPathComponent] : @"photo failed"];
    NSLog(@"X1 Camera: photo %@ %s", path, ok ? "saved" : "failed");
}

- (void)loop
{
    @autoreleasepool {
        size_t cap = 0;
        if (sysctlbyname("debug.x1_camera_live", NULL, &cap, NULL, 0) != 0) {
            [self status:@"X1Camera kext not found (needs X1Camera in KC and x1-camera=3)"];
            return;
        }
        const size_t frameBytes = (size_t)OW * OH * 4u;
        uint8_t *buf = malloc(cap);
        struct x1_isp *isp = calloc(1, sizeof(*isp));
        uint8_t *scratch = malloc(frameBytes);
        uint8_t *acc = calloc(1, frameBytes);
        CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        if (!buf || !isp || !scratch || !acc || !cs) {
            [self status:@"camera viewer out of memory"];
            if (cs) CGColorSpaceRelease(cs);
            free(acc);
            free(scratch);
            free(isp);
            free(buf);
            return;
        }
        x1_isp_init(isp, 64);
        const struct x1_cam_live_header *h = (const struct x1_cam_live_header *)buf;
        uint32_t seq = 0, frames = 0;
        int mode = 0;
        float boost = 1.0f;
        CFAbsoluteTime tick = CFAbsoluteTimeGetCurrent();
        while (self.running) {
            @autoreleasepool {
                const int want = self.bars ? 2 : 1;
                if (mode != want) {
                    if (mode) setStream(0);
                    const int err = setStream(want);
                    if (err) {
                        [self status:[NSString stringWithFormat:@"camera start failed: %s", strerror(err)]];
                        sleep(1);
                        continue;
                    }
                    mode = want;
                    seq = 0;
                }
                size_t len = cap;
                if (sysctlbyname("debug.x1_camera_live", buf, &len, &seq, sizeof(seq)) != 0) {
                    if (errno == EAGAIN) continue;
                    [self status:[NSString stringWithFormat:@"camera stopped (%s), restarting", strerror(errno)]];
                    mode = 0;
                    usleep(300000);
                    continue;
                }
                if (len < sizeof(*h) || h->magic != X1_CAM_LIVE_MAGIC || h->header_bytes + h->frame_bytes > len) break;
                seq = h->seq;
                if (h->width < OW || h->height < OH) continue;
                const uint8_t *raw = buf + h->header_bytes;
                const uint32_t black = (h->black_level && h->black_level < 1023u) ? h->black_level : 64u;
                isp->black = black;
                float mean[3];
                x1_isp_means(raw, h->stride, h->width, h->height, black, mean);
                if (mode == 1) {
                    x1_isp_gray_world(isp, mean, 0.1f);
                    /* the sensor is at its limits in a dark room: a little digital gain after it, smoothed */
                    const float target = 0.18f * (1023.0f - (float)black);
                    float want = mean[1] > 0.5f ? target / mean[1] : 8.0f;
                    if (want < 1.0f) want = 1.0f;
                    if (want > 6.0f) want = 6.0f;
                    const BOOL maxed = h->again_x16 >= 0xF8u && h->ae_converged == 0u;
                    if (!maxed) want = 1.0f;
                    boost += (want - boost) * 0.1f;
                    isp->exposure = boost;
                } else {
                    isp->wb[0] = isp->wb[1] = isp->wb[2] = 1.0f;
                    isp->exposure = 1.0f;
                }
                x1_isp_process(isp, raw, h->stride, h->width, h->height, ((h->width - OW) / 2u) & ~1u,
                                ((h->height - OH) / 2u) & ~1u, OW, OH, scratch, OW * 4u, X1_ISP_BGRA, self.mirror);
                /* dark scene (digital boost after the sensor's maxima): average over a few frames */
                const uint32_t weight = boost > 1.5f ? (uint32_t)(256.0f / (1.0f + (boost - 1.0f) * 0.6f)) : 256u;
                x1_isp_temporal(acc, scratch, frameBytes, weight < 64u ? 64u : weight);
                const BOOL wantPhoto = self.snap;
                const BOOL wantDraw = !atomic_exchange(&_framePending, true);
                if (wantDraw || wantPhoto) {
                    uint8_t *px = malloc(frameBytes);
                    if (px) memcpy(px, acc, frameBytes);
                    CGDataProviderRef dp =
                        px ? CGDataProviderCreateWithData(NULL, px, frameBytes, releaseFree) : NULL;
                    if (px && !dp) free(px);
                    CGImageRef img =
                        dp ? CGImageCreate(OW, OH, 8, 32, OW * 4u, cs,
                                           kCGBitmapByteOrder32Little | (CGBitmapInfo)kCGImageAlphaNoneSkipFirst, dp,
                                           NULL, false, kCGRenderingIntentDefault)
                           : NULL;
                    if (dp) CGDataProviderRelease(dp);
                    if (img) {
                        if (wantPhoto) {
                            self.snap = NO;
                            [self savePhoto:img];
                        }
                        if (wantDraw) {
                            dispatch_async(dispatch_get_main_queue(), ^{
                                [CATransaction begin];
                                [CATransaction setDisableActions:YES];
                                self.layer.contents = (__bridge id)img;
                                [CATransaction commit];
                                CGImageRelease(img);
                                atomic_store(&_framePending, false);
                            });
                        } else {
                            CGImageRelease(img);
                        }
                    } else if (wantDraw) {
                        atomic_store(&_framePending, false);
                    }
                }
                ++frames;
                const CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
                if (now - tick >= 1.0) {
                    if ((h->shutter & (X1_CAM_SHUTTER_VALID | X1_CAM_SHUTTER_CLOSED)) ==
                        (X1_CAM_SHUTTER_VALID | X1_CAM_SHUTTER_CLOSED))
                        [self status:@"camera shutter closed (open the privacy shutter to resume)"];
                    else
                        [self status:[NSString stringWithFormat:@"%.0f fps  exposure %u/%u  gain %.1fx%s  boost %.1fx  %@",
                                                                frames / (now - tick), h->exposure_lines, h->vts,
                                                                h->again_x16 / 16.0 * h->dgain_x1024 / 1024.0,
                                                                h->ae_converged ? "" : " (adjusting)", boost,
                                                                self.mirror ? @"mirrored" : @""]];
                    frames = 0;
                    tick = now;
                }
            }
        }
        setStream(0);
        CGColorSpaceRelease(cs);
        free(acc);
        free(scratch);
        free(isp);
        free(buf);
    }
}
@end

@interface AppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
@property(strong) NSWindow *window;
@property(strong) CamView *view;
@end

@implementation AppDelegate
- (void)applicationDidFinishLaunching:(NSNotification *)n
{
    (void)n;
    NSMenu *bar = [NSMenu new];
    NSMenuItem *appItem = [NSMenuItem new];
    [bar addItem:appItem];
    NSMenu *appMenu = [NSMenu new];
    [appMenu addItemWithTitle:@"Take Photo" action:@selector(takePhoto:) keyEquivalent:@"s"];
    [appMenu addItemWithTitle:@"Mirror" action:@selector(toggleMirror:) keyEquivalent:@"m"];
    [appMenu addItem:[NSMenuItem separatorItem]];
    [appMenu addItemWithTitle:@"Quit X1 Camera" action:@selector(terminate:) keyEquivalent:@"q"];
    appItem.submenu = appMenu;
    NSApp.mainMenu = bar;

    self.window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 960, 570)
                                              styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                        NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
    self.window.title = @"X1 Camera";
    self.window.delegate = self;
    self.window.contentAspectRatio = NSMakeSize(16, 9.5);
    NSView *root = self.window.contentView;
    self.view = [[CamView alloc] initWithFrame:NSMakeRect(0, 30, 960, 540)];
    self.view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    NSTextField *label = [NSTextField labelWithString:@"starting the camera..."];
    label.frame = NSMakeRect(8, 6, 944, 18);
    label.autoresizingMask = NSViewWidthSizable;
    label.textColor = NSColor.secondaryLabelColor;
    self.view.label = label;
    [root addSubview:self.view];
    [root addSubview:label];
    [self.window center];
    [self.window makeKeyAndOrderFront:nil];
    [self.window makeFirstResponder:self.view];
    [NSApp activateIgnoringOtherApps:YES];
    [self.view start];
}
- (void)takePhoto:(id)s { (void)s; self.view.snap = YES; }
- (void)toggleMirror:(id)s { (void)s; self.view.mirror = !self.view.mirror; }
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)a { (void)a; return YES; }
- (void)applicationWillTerminate:(NSNotification *)n { (void)n; [self.view stop]; }
@end

int main(int argc, const char **argv)
{
    (void)argc;
    (void)argv;
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        app.activationPolicy = NSApplicationActivationPolicyRegular;
        AppDelegate *d = [AppDelegate new];
        app.delegate = d;
        [app run];
    }
    return 0;
}
