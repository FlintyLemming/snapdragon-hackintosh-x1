// SPDX-License-Identifier: MIT
// Check Metal views of Apple lossless-compressed IOSurfaces ('&BGA', '&RhA') allocated by CoreVideo:
// render a pattern through one view, read it through a second view, and compare every pixel. On a driver that
// stores them as linear rows (this project) also compare the CPU view at pitch = plane bytes-per-row / 16.
//
//   xcrun clang++ -target arm64e-apple-macos27.0 -std=c++20 -fobjc-arc lossless_surfaces.mm \
//     -framework Foundation -framework Metal -framework IOKit -framework IOSurface -framework CoreVideo -o lossless_surfaces
//   ./lossless_surfaces system                         (system driver; CPU comparison skipped)
//   NATIVE_ADRENO_METAL_FORCE_PUBLISH=1 ./lossless_surfaces /path/to/NativeAdrenoMetalV2.bundle
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
#include <cmath>
#include <cstdio>
#include <cstring>

@protocol X1DeviceInit
- (instancetype)initWithAcceleratorPort:(io_service_t)port;
@end

static NSString *const kSource = @R"(
#include <metal_stdlib>
using namespace metal;
vertex float4 vs(uint i [[vertex_id]]) { return float4(i == 1 ? 3.0 : -1.0, i == 2 ? 3.0 : -1.0, 0, 1); }
// All values are exact in both unorm8 (n/255) and, after the scale, half float.
fragment float4 fs(float4 p [[position]], constant float &scale [[buffer(0)]]) {
    uint2 g = uint2(p.xy);
    return float4(g.x & 255u, g.y & 255u, (g.x * 7u + g.y * 13u) & 255u, 255u) * scale;
}
kernel void rd(texture2d<float, access::read> t [[texture(0)]], device float4 *o [[buffer(0)]],
               uint2 g [[thread_position_in_grid]]) { o[g.y * t.get_width() + g.x] = t.read(g); }
)";

static float halfToFloat(uint16_t h) { __fp16 f; memcpy(&f, &h, 2); return f; }

static void expected(uint32_t x, uint32_t y, float scale, float out[4]) {
    out[0] = (x & 255u) * scale; out[1] = (y & 255u) * scale;
    out[2] = ((x * 7u + y * 13u) & 255u) * scale; out[3] = 255u * scale;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc != 2) { fprintf(stderr, "usage: %s system | <bundle>\n", argv[0]); return 2; }
        const bool system = !strcmp(argv[1], "system");
        id<MTLDevice> dev = nil;
        if (system) {
            dev = MTLCreateSystemDefaultDevice();
        } else {
            NSBundle *bundle = [NSBundle bundleWithPath:@(argv[1])];
            NSError *e = nil;
            if (![bundle loadAndReturnError:&e]) { fprintf(stderr, "load: %s\n", e.description.UTF8String); return 1; }
            io_service_t port = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOAccelerator"));
            dev = (id<MTLDevice>)[(id<X1DeviceInit>)[bundle.principalClass alloc] initWithAcceleratorPort:port];
        }
        if (!dev) { fprintf(stderr, "no device\n"); return 1; }
        printf("device: %s\n", dev.name.UTF8String);
        NSError *e = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:kSource options:nil error:&e];
        id<MTLComputePipelineState> rd = lib ? [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"rd"] error:&e] : nil;
        if (!rd) { fprintf(stderr, "compile: %s\n", e.description.UTF8String); return 1; }
        id<MTLCommandQueue> q = [dev newCommandQueue];

        const uint32_t sizes[][2] = {{384, 256}, {256, 256}, {704, 256}, {896, 256}, {288, 448},
                                     {85, 85},   {446, 367}, {484, 128}, {1, 1},     {17, 33},   {1920, 1200}};
        const struct { OSType cc; MTLPixelFormat fmt; uint32_t bpp; float scale; const char *name; } formats[] = {
            {'&BGA', MTLPixelFormatBGRA8Unorm, 4, 1.f / 255.f, "&BGA"},
            {'&RhA', MTLPixelFormatRGBA16Float, 8, 1.f / 64.f, "&RhA"}, // up to 3.98, so extended range is covered
        };
        unsigned failures = 0;
        for (const auto &f : formats) {
            MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
            pd.vertexFunction = [lib newFunctionWithName:@"vs"];
            pd.fragmentFunction = [lib newFunctionWithName:@"fs"];
            pd.colorAttachments[0].pixelFormat = f.fmt;
            id<MTLRenderPipelineState> ps = [dev newRenderPipelineStateWithDescriptor:pd error:&e];
            if (!ps) { fprintf(stderr, "pipeline: %s\n", e.description.UTF8String); return 1; }
            for (const auto &sz : sizes) {
                const uint32_t w = sz[0], h = sz[1];
                CVPixelBufferRef pb = nullptr;
                NSDictionary *attrs = @{(id)kCVPixelBufferIOSurfacePropertiesKey : @{},
                                        (id)kCVPixelBufferMetalCompatibilityKey : @YES};
                CVPixelBufferCreate(nullptr, w, h, f.cc, (__bridge CFDictionaryRef)attrs, &pb);
                IOSurfaceRef s = pb ? CVPixelBufferGetIOSurface(pb) : nullptr;
                if (!s) { printf("%s %ux%u: no surface\n", f.name, w, h); ++failures; continue; }
                MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f.fmt width:w height:h mipmapped:NO];
                td.storageMode = MTLStorageModeShared;
                td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
                id<MTLTexture> dst = [dev newTextureWithDescriptor:td iosurface:s plane:0];
                td.usage = MTLTextureUsageShaderRead;
                id<MTLTexture> src = [dev newTextureWithDescriptor:td iosurface:s plane:0];
                if (!dst || !src) {
                    printf("%s %ux%u: texture NIL\n", f.name, w, h); ++failures; CVPixelBufferRelease(pb); continue;
                }
                id<MTLCommandBuffer> cb = [q commandBuffer];
                MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
                rp.colorAttachments[0].texture = dst;
                rp.colorAttachments[0].loadAction = MTLLoadActionClear;
                rp.colorAttachments[0].storeAction = MTLStoreActionStore;
                id<MTLRenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:rp];
                [re setRenderPipelineState:ps];
                [re setFragmentBytes:&f.scale length:4 atIndex:0];
                [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                [re endEncoding];
                [cb commit]; [cb waitUntilCompleted];
                id<MTLBuffer> out = [dev newBufferWithLength:(NSUInteger)w * h * 16 options:MTLResourceStorageModeShared];
                id<MTLCommandBuffer> cb2 = [q commandBuffer];
                id<MTLComputeCommandEncoder> ce = [cb2 computeCommandEncoder];
                [ce setComputePipelineState:rd]; [ce setTexture:src atIndex:0]; [ce setBuffer:out offset:0 atIndex:0];
                [ce dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
                [ce endEncoding];
                [cb2 commit]; [cb2 waitUntilCompleted];
                const bool ran = cb.status == MTLCommandBufferStatusCompleted && cb2.status == MTLCommandBufferStatusCompleted;

                unsigned long gpuBad = 0, cpuBad = 0;
                const float *o = (const float *)out.contents;
                IOSurfaceLock(s, kIOSurfaceLockReadOnly, nullptr);
                const uint8_t *base = (const uint8_t *)IOSurfaceGetBaseAddressOfPlane(s, 0);
                const size_t pitch = IOSurfaceGetBytesPerRowOfPlane(s, 0) / 16;
                const bool fits = pitch >= (size_t)w * f.bpp && pitch * h <= IOSurfaceGetAllocSize(s);
                for (uint32_t y = 0; y < h; ++y)
                    for (uint32_t x = 0; x < w; ++x) {
                        float want[4], cpu[4] = {};
                        expected(x, y, f.scale, want);
                        bool g = true, c = true;
                        if (!system && fits) {
                            const uint8_t *p = base + y * pitch + x * f.bpp;
                            for (int k = 0; k < 4; ++k) {
                                uint16_t hv;
                                if (f.bpp == 8) { memcpy(&hv, p + k * 2, 2); cpu[k] = halfToFloat(hv); }
                                else cpu[k] = p[k == 0 ? 2 : k == 2 ? 0 : k] / 255.f;
                            }
                        }
                        for (int k = 0; k < 4; ++k) {
                            g &= std::fabs(o[(y * w + x) * 4 + k] - want[k]) < 1e-4f;
                            c &= std::fabs(cpu[k] - want[k]) < 1e-4f;
                        }
                        gpuBad += !g; cpuBad += !system && !c;
                    }
                IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, nullptr);
                const bool ok = ran && !gpuBad && (system || (fits && !cpuBad));
                failures += !ok;
                printf("%s %ux%u pitch=%zu: run=%d gpu_bad=%lu cpu_bad=%s%lu %s\n", f.name, w, h, pitch, ran, gpuBad,
                       system ? "(skipped)" : "", cpuBad, ok ? "OK" : "FAIL");
                CVPixelBufferRelease(pb);
            }
        }
        printf("%s: %u failure(s)\n", failures ? "FAIL" : "PASS", failures);
        return failures != 0;
    }
}
