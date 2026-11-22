// SPDX-License-Identifier: BSD-2-Clause-Patent
#import <Foundation/Foundation.h>
#import <QuartzCore/CAMetalLayer.h>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>
#include "ScreenProbePacing.h"
#include "ScreenProbeRender.h"
#include "ScreenProbeWindow.h"

using ScreenProbe::Phase;
using ScreenProbe::SubmitResult;
using ScreenProbe::Window;

static CFTimeInterval fixtureTime = 52;
static uint64_t uptimeUs(CFTimeInterval instant) {return uint64_t(instant * 1000000);}

@interface FixtureDrawable : NSObject
@property(nonatomic, strong) id<MTLTexture> texture;
@end

@implementation FixtureDrawable
- (void)addPresentedHandler:(MTLDrawablePresentedHandler)handler
{
    assert(handler != nil);  // There is no presented callback on the offscreen texture.
}
@end

@interface FixtureLayer : NSObject
@property(nonatomic, strong) FixtureDrawable *drawable;
@property(nonatomic) CFTimeInterval delay;
@property(nonatomic) unsigned calls;
@end

@implementation FixtureLayer
- (id<CAMetalDrawable>)nextDrawable
{
    ++self.calls;
    fixtureTime += self.delay;
    return (id<CAMetalDrawable>)self.drawable;
}
@end

@interface FixtureCommand : NSObject
@property(nonatomic, strong) id<MTLCommandBuffer> real;
@property(nonatomic) BOOL rejectEncoder;
@property(nonatomic) CFTimeInterval encodeDelay;
@property(nonatomic) unsigned commits;
@property(nonatomic) unsigned presentRequests;
@end

@implementation FixtureCommand
- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)descriptor
{
    fixtureTime += self.encodeDelay;
    return self.rejectEncoder ? nil : [self.real renderCommandEncoderWithDescriptor:descriptor];
}
- (void)addCompletedHandler:(MTLCommandBufferHandler)handler
{
    [self.real addCompletedHandler:^(id<MTLCommandBuffer> command) {
        if (command.status != MTLCommandBufferStatusCompleted)
            fprintf(stderr, "Unfinished completion callback: %s status=%lu\n",
                    command.label.UTF8String ?: "(unnamed)", (unsigned long)command.status);
        handler(command);
    }];
}
- (void)presentDrawable:(id<MTLDrawable>)drawable
{
    assert(drawable != nil);
    ++self.presentRequests;
}
- (void)commit
{
    ++self.commits;
    [self.real commit];
}
@end

@interface FixtureQueue : NSObject
@property(nonatomic, strong) id<MTLCommandQueue> real;
@property(nonatomic, strong) FixtureCommand *latest;
@property(nonatomic) BOOL rejectEncoder;
@property(nonatomic) CFTimeInterval encodeDelay;
@property(nonatomic) unsigned calls;
@end

@implementation FixtureQueue
- (id<MTLCommandBuffer>)commandBuffer
{
    ++self.calls;
    self.latest = [FixtureCommand new];
    self.latest.real = [self.real commandBuffer];
    self.latest.real.label = [NSString stringWithFormat:@"fixture-command-%u", self.calls];
    self.latest.encodeDelay = self.encodeDelay;
    self.latest.rejectEncoder = self.rejectEncoder;
    assert(self.latest.real);
    return (id<MTLCommandBuffer>)self.latest;
}
@end

struct FrameLedger {
    dispatch_semaphore_t slots = dispatch_semaphore_create(2);
    std::atomic<unsigned> complete{0}, presented{0}, failed{0};
    std::atomic<bool> endPresented{false};
};

@interface ScreenProbeView : NSObject {
@public
    id<MTLCommandQueue> _queue;
    id<MTLRenderPipelineState> _pipeline;
    std::shared_ptr<FrameLedger> _ledger;
    CFTimeInterval _startedAt;
    Window _window;
    ScreenProbe::Pacing _pacing;
    unsigned _tick;
    uint32_t _runTag;
}
@property(nonatomic, strong) FixtureLayer *layer;
- (SubmitResult)submit:(unsigned)frame phase:(Phase)phase;
@end

@implementation ScreenProbeView
#define CACurrentMediaTime() fixtureTime
#include "submit.inc"
#undef CACurrentMediaTime
@end

int main(int argc, const char **argv)
{
    if (argc != 3) return 2;
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        NSError *error = nil;
        NSString *shader = [NSString stringWithContentsOfFile:@(argv[1])
                                                     encoding:NSUTF8StringEncoding error:&error];
        id<MTLLibrary> library = shader ? [device newLibraryWithSource:shader options:nil error:&error] : nil;
        if (!library) {
            fprintf(stderr, "Host Metal pipeline unavailable: %s\n",
                    error.localizedDescription.UTF8String ?: "no device");
            return 3;
        }
        auto *configuration = [MTLRenderPipelineDescriptor new];
        configuration.vertexFunction = [library newFunctionWithName:@"zorn193_vertex"];
        configuration.fragmentFunction = [library newFunctionWithName:@"zorn193_fragment"];
        configuration.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
        auto *textureDesc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
            width:ScreenProbe::Side height:ScreenProbe::Side mipmapped:NO];
        textureDesc.storageMode = MTLStorageModeShared;
        textureDesc.usage = MTLTextureUsageRenderTarget;
        auto *drawable = [FixtureDrawable new];
        drawable.texture = [device newTextureWithDescriptor:textureDesc];
        auto *queue = [FixtureQueue new];
        queue.real = [device newCommandQueue];
        auto *probe = [ScreenProbeView new];
        probe.layer = [FixtureLayer new];
        probe.layer.drawable = drawable;
        probe->_pipeline = [device newRenderPipelineStateWithDescriptor:configuration error:&error];
        probe->_queue = (id<MTLCommandQueue>)queue;
        probe->_ledger = std::make_shared<FrameLedger>();
        probe->_startedAt = 50;
        probe->_runTag = 0x01234567;
        assert(probe->_pipeline && queue.real && drawable.texture);

        const auto slots = probe->_ledger->slots;
        auto takeBoth = [&] {
            assert(!dispatch_semaphore_wait(slots, DISPATCH_TIME_NOW));
            assert(!dispatch_semaphore_wait(slots, DISPATCH_TIME_NOW));
            assert(dispatch_semaphore_wait(slots, DISPATCH_TIME_NOW));
        };
        auto giveBoth = [&] {dispatch_semaphore_signal(slots); dispatch_semaphore_signal(slots);};
        auto checkRestored = [&] {takeBoth(); giveBoth();};
        takeBoth();
        assert([probe submit:7 phase:Phase::Measure] == SubmitResult::Busy && probe.layer.calls == 0);
        giveBoth();

        probe.layer.drawable = nil;
        assert([probe submit:7 phase:Phase::Measure] == SubmitResult::NoDrawable && queue.calls == 0);
        checkRestored();

        probe.layer.drawable = drawable;
        queue.rejectEncoder = YES;
        assert([probe submit:7 phase:Phase::Measure] == SubmitResult::EncodeFailed && !queue.latest.commits);
        checkRestored();

        queue.rejectEncoder = NO;
        probe.layer.delay = 11;
        assert([probe submit:7 phase:Phase::Measure] == SubmitResult::Deadline && queue.calls == 1);
        checkRestored();

        probe.layer.delay = 0;
        fixtureTime = 52;
        queue.encodeDelay = 11;
        assert([probe submit:7 phase:Phase::Measure] == SubmitResult::Deadline);
        assert(!queue.latest.presentRequests && !queue.latest.commits && !probe->_ledger->complete.load());
        checkRestored();

        fixtureTime = 52;
        queue.encodeDelay = 0;
        assert([probe submit:7 phase:Phase::Measure] == SubmitResult::Submitted);
        assert(queue.latest.presentRequests == 1 && queue.latest.commits == 1);
        const auto limit = dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC);
        assert(!dispatch_semaphore_wait(slots, limit) && !dispatch_semaphore_wait(slots, limit));
        assert(dispatch_semaphore_wait(slots, DISPATCH_TIME_NOW));
        giveBoth();
        if (queue.latest.real.status != MTLCommandBufferStatusCompleted || probe->_ledger->complete.load() != 1)
            fprintf(stderr, "Metal status=%lu completed=%u failed=%u detail=%s\n",
                    (unsigned long)queue.latest.real.status, probe->_ledger->complete.load(),
                    probe->_ledger->failed.load(), queue.latest.real.error.localizedDescription.UTF8String ?: "(none)");
        assert(queue.latest.real.status == MTLCommandBufferStatusCompleted && probe->_ledger->complete.load() == 1);
        assert(!probe->_ledger->presented.load() && !probe->_ledger->failed.load());
        assert(probe->_pacing.drawableCalls == 5);
        constexpr size_t side = ScreenProbe::Side;
        std::vector<uint8_t> pixels(side*side*4), gray(side*side);
        [drawable.texture getBytes:pixels.data() bytesPerRow:side*4
                         fromRegion:MTLRegionMake2D(0,0,side,side) mipmapLevel:0];
        for (size_t i=0;i<gray.size();++i)
            gray[i]=uint8_t((19*pixels[4*i]+183*pixels[4*i+1]+54*pixels[4*i+2])>>8);
        FILE *path=fopen(argv[2],"wbx");
        if (!path) return 4;
        const auto written=fwrite(gray.data(),1,gray.size(),path);
        if (fclose(path) || written != gray.size()) return 5;
        printf("PASS six ScreenProbe submit branches; actual offscreen GPU completion on %s\n",device.name.UTF8String);
    }
}
