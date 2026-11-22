// SPDX-License-Identifier: BSD-2-Clause-Patent
// Render the app's actual command encoder to a readable texture on macOS.
#import <Foundation/Foundation.h>
#include <cstdio>
#include <vector>
#include "ScreenProbeRender.h"

int main(int argc, const char **argv)
{
    if (argc != 3) return 2;
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        NSError *error = nil;
        NSString *source = [NSString stringWithContentsOfFile:@(argv[1])
                                                    encoding:NSUTF8StringEncoding error:&error];
        id<MTLLibrary> library = source ? [device newLibraryWithSource:source options:nil error:&error] : nil;
        if (!library) {
            fprintf(stderr, "Metal device or library unavailable: %s\n",
                    error.localizedDescription.UTF8String ?: "no device");
            return 3;
        }
        MTLRenderPipelineDescriptor *descriptor = [MTLRenderPipelineDescriptor new];
        descriptor.vertexFunction = [library newFunctionWithName:@"zorn193_vertex"];
        descriptor.fragmentFunction = [library newFunctionWithName:@"zorn193_fragment"];
        descriptor.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
        id<MTLRenderPipelineState> pipeline = [device newRenderPipelineStateWithDescriptor:descriptor error:&error];
        id<MTLCommandQueue> queue = [device newCommandQueue];
        MTLTextureDescriptor *textureDescriptor = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
            width:ScreenProbe::Side height:ScreenProbe::Side mipmapped:NO];
        textureDescriptor.storageMode = MTLStorageModeShared;
        textureDescriptor.usage = MTLTextureUsageRenderTarget;
        id<MTLTexture> texture = [device newTextureWithDescriptor:textureDescriptor];
        if (!pipeline || !queue || !texture) return 4;
        std::vector<uint8_t> pixels(ScreenProbe::Side * ScreenProbe::Side * 4);
        std::vector<uint8_t> gray(pixels.size() / 4);
        FILE *output = fopen(argv[2], "wbx");
        if (!output) return 5;
        const unsigned ids[] = {0, 1, 1, 2, 7, ScreenProbe::MaxFrame, ScreenProbe::EndCode};
        for (unsigned frame : ids) {
            MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture = texture;
            pass.colorAttachments[0].loadAction = MTLLoadActionClear;
            pass.colorAttachments[0].storeAction = MTLStoreActionStore;
            pass.colorAttachments[0].clearColor = MTLClearColorMake(0.01, 0.01, 0.01, 1.0);
            id<MTLCommandBuffer> command = [queue commandBuffer];
            id<MTLRenderCommandEncoder> encoder = [command renderCommandEncoderWithDescriptor:pass];
            if (!encoder) { fclose(output); return 6; }
            ScreenProbe::draw(encoder, pipeline, frame, frame);
            [encoder endEncoding];
            dispatch_semaphore_t completion = dispatch_semaphore_create(0);
            [command addCompletedHandler:^(__unused id<MTLCommandBuffer> done) {
                dispatch_semaphore_signal(completion);
            }];
            [command commit];
            if (dispatch_semaphore_wait(completion, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) ||
                command.status != MTLCommandBufferStatusCompleted) {
                fclose(output);
                return 7;
            }
            [texture getBytes:pixels.data() bytesPerRow:ScreenProbe::Side * 4
                   fromRegion:MTLRegionMake2D(0, 0, ScreenProbe::Side, ScreenProbe::Side) mipmapLevel:0];
            for (size_t i = 0; i < gray.size(); ++i)
                gray[i] = uint8_t((19 * pixels[4*i] + 183 * pixels[4*i+1] + 54 * pixels[4*i+2]) >> 8);
            if (fwrite(gray.data(), 1, gray.size(), output) != gray.size()) {
                fclose(output);
                return 8;
            }
        }
        if (fclose(output)) return 9;
        printf("Metal renderer: %s; frame IDs: 0 1 1 2 7 4094 4095\n", device.name.UTF8String);
    }
}
