// SPDX-License-Identifier: BSD-2-Clause-Patent
// Compare one losslessly remuxed HEIC tile with its full-range NV12 reference.
#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
#include <stdio.h>
#include <string.h>

static BOOL matchesReference(CVPixelBufferRef image, NSData *reference)
{
    if (CVPixelBufferGetPixelFormatType(image) != kCVPixelFormatType_420YpCbCr8BiPlanarFullRange ||
        CVPixelBufferGetPlaneCount(image) != 2 || CVPixelBufferGetWidth(image) != 512 ||
        CVPixelBufferGetHeight(image) != 512 || reference.length != 512 * 768 ||
        CVPixelBufferLockBaseAddress(image, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess)
        return NO;

    BOOL matches = YES;
    const uint8_t *expected = reference.bytes;
    for (size_t plane = 0; plane < 2 && matches; ++plane) {
        size_t stride = CVPixelBufferGetBytesPerRowOfPlane(image, plane);
        size_t rows = plane ? 256 : 512;
        const uint8_t *pixels = CVPixelBufferGetBaseAddressOfPlane(image, plane);
        matches = pixels && stride >= 512 && CVPixelBufferGetHeightOfPlane(image, plane) == rows;
        for (size_t row = 0; row < rows && matches; ++row) {
            matches = memcmp(pixels + row * stride, expected, 512) == 0;
            expected += 512;
        }
    }
    CVPixelBufferUnlockBaseAddress(image, kCVPixelBufferLock_ReadOnly);
    return matches;
}

static BOOL decode(CMSampleBufferRef sample, NSData *reference)
{
    CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);
    if (!format || CMFormatDescriptionGetMediaSubType(format) != kCMVideoCodecType_HEVC ||
        CMSampleBufferGetNumSamples(sample) != 1) {
        fprintf(stderr, "unexpected sample format=%08x count=%ld\n", format ? (unsigned)CMFormatDescriptionGetMediaSubType(format) : 0, (long)CMSampleBufferGetNumSamples(sample));
        return NO;
    }
    NSDictionary *requireHardware = @{(__bridge id)kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder: @YES};
    NSDictionary *output = @{(__bridge id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarFullRange)};
    VTDecompressionSessionRef session = NULL;
    OSStatus status = VTDecompressionSessionCreate(NULL, format, (__bridge CFDictionaryRef)requireHardware,
                                                   (__bridge CFDictionaryRef)output, NULL, &session);
    if (status) {
        fprintf(stderr, "VTDecompressionSessionCreate %d\n", (int)status);
        return NO;
    }
    __block BOOL matched = NO;
    __block NSUInteger frames = 0;
    status = VTDecompressionSessionDecodeFrameWithOutputHandler(session, sample, 0, NULL,
        ^(OSStatus code, VTDecodeInfoFlags flags, CVImageBufferRef buffer, CMTime pts, CMTime duration) {
            (void)pts;
            (void)duration;
            ++frames;
            matched = !code && !(flags & kVTDecodeInfo_FrameDropped) && buffer && matchesReference(buffer, reference);
        });
    OSStatus waited = VTDecompressionSessionWaitForAsynchronousFrames(session);
    CFTypeRef hardware = NULL;
    OSStatus prop = VTSessionCopyProperty(session, kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder,
                                          NULL, &hardware);
    BOOL active = !prop && hardware && CFEqual(hardware, kCFBooleanTrue);
    printf("decode=%d wait=%d property=%d hardware=%d frames=%lu match=%d\n",
           (int)status, (int)waited, (int)prop, active, (unsigned long)frames, matched);
    if (hardware) CFRelease(hardware);
    VTDecompressionSessionInvalidate(session);
    CFRelease(session);
    return !status && !waited && active && frames == 1 && matched;
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        if (argc != 3) {
            fprintf(stderr, "usage: DecodeWallpaperTile single-hevc-tile.mov reference.nv12\n");
            return 2;
        }
        NSData *reference = [NSData dataWithContentsOfFile:@(argv[2])];
        if (reference.length != 512 * 768) return 2;
        AVURLAsset *asset = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:@(argv[1])] options:nil];
        AVAssetTrack *track = [asset tracksWithMediaType:AVMediaTypeVideo].firstObject;
        AVAssetReader *reader = [[AVAssetReader alloc] initWithAsset:asset error:NULL];
        if (!track || !reader) return 2;
        AVAssetReaderTrackOutput *compressed = [[AVAssetReaderTrackOutput alloc] initWithTrack:track outputSettings:nil];
        if (![reader canAddOutput:compressed]) return 2;
        [reader addOutput:compressed];
        if (![reader startReading]) return 2;
        NSUInteger pictures = 0;
        BOOL ok = YES;
        CMSampleBufferRef sample;
        while ((sample = [compressed copyNextSampleBuffer])) {
            if (CMSampleBufferGetNumSamples(sample) > 0) {
                ++pictures;
                ok = pictures == 1 && decode(sample, reference);
            }
            CFRelease(sample);
            if (!ok) break;
        }
        return ok && pictures == 1 && reader.status == AVAssetReaderStatusCompleted ? 0 : 1;
    }
}
