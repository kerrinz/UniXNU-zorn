// SPDX-License-Identifier: BSD-2-Clause-Patent
#import <QuartzCore/CAMetalLayer.h>
#import <UIKit/UIKit.h>
#include <atomic>
#include <cstdio>
#include <memory>
#include "ScreenProbeRender.h"

namespace {
constexpr CFTimeInterval Warmup = 2;
constexpr CFTimeInterval MeasuredSeconds = 10;

struct FrameLedger {
    dispatch_semaphore_t slots = dispatch_semaphore_create(2);
    std::atomic<unsigned> complete{0}, presented{0}, failed{0};
};
}

@interface ScreenProbeView : UIView
- (void)start;
- (void)stop:(const char *)reason;
@end

@implementation ScreenProbeView {
    id<MTLCommandQueue> _queue;
    id<MTLRenderPipelineState> _pipeline;
    CADisplayLink *_link;
    std::shared_ptr<FrameLedger> _ledger;
    CFTimeInterval _startedAt;
    unsigned _nextFrame, _tick, _skipped;
    BOOL _started;
}

+ (Class)layerClass { return CAMetalLayer.class; }

- (void)start
{
    if (_started) return;
    _started = YES;
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    NSURL *shader = [NSBundle.mainBundle URLForResource:@"ScreenProbe" withExtension:@"metallib"];
    NSError *error = nil;
    id<MTLLibrary> library = shader ? [device newLibraryWithURL:shader error:&error] : nil;
    MTLRenderPipelineDescriptor *description = [MTLRenderPipelineDescriptor new];
    description.vertexFunction = [library newFunctionWithName:@"zorn193_vertex"];
    description.fragmentFunction = [library newFunctionWithName:@"zorn193_fragment"];
    description.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    if (description.vertexFunction && description.fragmentFunction)
        _pipeline = [device newRenderPipelineStateWithDescriptor:description error:&error];
    _queue = [device newCommandQueue];
    if (!_pipeline || !_queue) {
        fprintf(stderr, "ScreenProbe start_failed metal=%u code=%ld\n", device != nil, (long)error.code);
        return;
    }
    CAMetalLayer *layer = (CAMetalLayer *)self.layer;
    layer.device = device;
    layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer.framebufferOnly = YES;
    layer.maximumDrawableCount = 3;
    layer.allowsNextDrawableTimeout = YES;
    layer.drawableSize = CGSizeMake(ScreenProbe::Side, ScreenProbe::Side);
    _ledger = std::make_shared<FrameLedger>();
    _nextFrame = 1;
    _startedAt = CACurrentMediaTime();
    _link = [CADisplayLink displayLinkWithTarget:self selector:@selector(draw:)];
    _link.preferredFrameRateRange = CAFrameRateRangeMake(30, 120, 120);
    [_link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    fprintf(stderr, "ScreenProbe start uptime=%.6f side=%u warmup=%.0f duration=%.0f\n",
            _startedAt, ScreenProbe::Side, Warmup, MeasuredSeconds);
}

- (void)stop:(const char *)reason
{
    if (!_link) return;
    [_link invalidate];
    _link = nil;
    auto ledger = _ledger;
    const unsigned submitted = _nextFrame - 1, skipped = _skipped;
    fprintf(stderr, "ScreenProbe end reason=%s uptime=%.6f submitted=%u skipped=%u\n",
            reason, CACurrentMediaTime(), submitted, skipped);
    // Snapshot asynchronous completion without holding the app or blocking the run loop.
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        fprintf(stderr, "ScreenProbe drain submitted=%u completed=%u presented=%u failed=%u\n",
                submitted, ledger->complete.load(), ledger->presented.load(), ledger->failed.load());
    });
}

- (BOOL)submit:(unsigned)frame
{
    auto ledger = _ledger;
    if (dispatch_semaphore_wait(ledger->slots, DISPATCH_TIME_NOW)) return NO;
    CAMetalLayer *layer = (CAMetalLayer *)self.layer;
    id<CAMetalDrawable> drawable = [layer nextDrawable];
    const BOOL measured = frame != ScreenProbe::WarmupCode && frame != ScreenProbe::EndCode;
    if (measured && CACurrentMediaTime() - _startedAt >= Warmup + MeasuredSeconds) {
        dispatch_semaphore_signal(ledger->slots);
        return NO;
    }
    id<MTLCommandBuffer> command = drawable ? [_queue commandBuffer] : nil;
    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = drawable.texture;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    pass.colorAttachments[0].clearColor = MTLClearColorMake(0.01, 0.01, 0.01, 1.0);
    id<MTLRenderCommandEncoder> encoder = [command renderCommandEncoderWithDescriptor:pass];
    if (!encoder || drawable.texture.width != ScreenProbe::Side || drawable.texture.height != ScreenProbe::Side) {
        [encoder endEncoding];
        dispatch_semaphore_signal(ledger->slots);
        return NO;
    }
    ScreenProbe::draw(encoder, _pipeline, frame, _tick);
    [encoder endEncoding];
    if (measured) {
        [drawable addPresentedHandler:^(id<MTLDrawable> shown) {
            if (shown.presentedTime > 0) ++ledger->presented;
        }];
    }
    [command addCompletedHandler:^(id<MTLCommandBuffer> done) {
        if (done.status != MTLCommandBufferStatusCompleted) ++ledger->failed;
        else if (measured) ++ledger->complete;
        dispatch_semaphore_signal(ledger->slots);
    }];
    [command presentDrawable:drawable];
    [command commit];
    return YES;
}

- (void)draw:(CADisplayLink *)link
{
    (void)link;
    @autoreleasepool {
        const auto elapsed = CACurrentMediaTime() - _startedAt;
        if (_ledger->failed.load() || _nextFrame > ScreenProbe::MaxFrame) {
            [self stop:"command_error_or_bound"];
            return;
        }
        if (elapsed >= Warmup + MeasuredSeconds) {
            const BOOL marker = [self submit:ScreenProbe::EndCode];
            [self stop:marker ? "window_end" : "window_end_marker_missed"];
            return;
        }
        const BOOL measured = elapsed >= Warmup;
        ++_tick;
        if ([self submit:measured ? _nextFrame : ScreenProbe::WarmupCode]) {
            if (measured) ++_nextFrame;
        } else if (measured) {
            ++_skipped;
        }
    }
}
@end

@interface ScreenProbeController : UIViewController
@property(nonatomic, strong) ScreenProbeView *probe;
@end

@implementation ScreenProbeController
- (void)loadView
{
    self.view = [UIView new];
    self.view.backgroundColor = UIColor.blackColor;
    self.probe = [ScreenProbeView new];
    [self.view addSubview:self.probe];
}
- (void)viewDidLayoutSubviews
{
    [super viewDidLayoutSubviews];
    CGRect safe = UIEdgeInsetsInsetRect(self.view.bounds, self.view.safeAreaInsets);
    CGFloat side = floor(MIN(safe.size.width, safe.size.height) * 0.94);
    self.probe.frame = CGRectMake(CGRectGetMidX(safe) - side / 2, CGRectGetMidY(safe) - side / 2, side, side);
}
- (BOOL)prefersStatusBarHidden { return YES; }
@end

@interface ScreenProbeScene : UIResponder <UIWindowSceneDelegate>
@property(nonatomic, strong) UIWindow *window;
@end

@implementation ScreenProbeScene
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session
      options:(UISceneConnectionOptions *)options
{
    (void)session;
    (void)options;
    if (![scene isKindOfClass:UIWindowScene.class]) return;
    self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
    self.window.rootViewController = [ScreenProbeController new];
    [self.window makeKeyAndVisible];
}
- (void)sceneDidBecomeActive:(UIScene *)scene
{
    (void)scene;
    ScreenProbeController *controller = (ScreenProbeController *)self.window.rootViewController;
    [controller.view layoutIfNeeded];
    [controller.probe start];
}
- (void)sceneWillResignActive:(UIScene *)scene
{
    (void)scene;
    ScreenProbeController *controller = (ScreenProbeController *)self.window.rootViewController;
    [controller.probe stop:"inactive"];
}
@end

@interface ScreenProbeApp : UIResponder <UIApplicationDelegate>
@end
@implementation ScreenProbeApp
@end

int main(int argc, char **argv)
{
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass(ScreenProbeApp.class));
    }
}
