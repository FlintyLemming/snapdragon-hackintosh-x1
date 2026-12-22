// SPDX-License-Identifier: MIT
// Check every ASTC LDR and sRGB 2D format: upload, copy, and read each level back through a shader.
//   constant blocks: one known color per block, checked against the CPU value
//   random blocks:   fixed-seed bits, checked against a dump made on another GPU
//
//   xcrun clang++ -target arm64e-apple-macos27.0 -std=c++20 -fobjc-arc astc_formats.mm \
//     -framework Foundation -framework Metal -framework IOKit -o astc_formats
//   ./astc_formats system ref.bin                      (Apple GPU, writes the reference)
//   NATIVE_ADRENO_METAL_FORCE_PUBLISH=1 ./astc_formats /path/to/NativeAdrenoMetalV2.bundle ref.bin
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <Metal/Metal.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

@protocol X1DeviceInit
- (instancetype)initWithAcceleratorPort:(io_service_t)port;
@end

static NSString *const kSource = @R"(
#include <metal_stdlib>
using namespace metal;
kernel void rd(texture2d<float, access::read> t [[texture(0)]], device float4 *o [[buffer(0)]],
               constant uint2 &lw [[buffer(1)]], uint2 g [[thread_position_in_grid]]) {
    o[g.y * lw.y + g.x] = t.read(g, lw.x);
}
kernel void smp(texture2d<float> t [[texture(0)]], device float4 *o [[buffer(0)]],
                constant uint2 &lw [[buffer(1)]], uint2 g [[thread_position_in_grid]]) {
    constexpr sampler s(filter::nearest, mip_filter::nearest, address::clamp_to_edge);
    float2 size(t.get_width(lw.x), t.get_height(lw.x));
    o[g.y * lw.y + g.x] = t.sample(s, (float2(g) + 0.5) / size, level(float(lw.x)));
}
)";

static const uint32_t kDims[14][2] = {{4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {8, 5}, {8, 6},
                                      {8, 8}, {10, 5}, {10, 6}, {10, 8}, {10, 10}, {12, 10}, {12, 12}};

static bool finish(id<MTLCommandBuffer> cb, const char *what) {
    [cb commit];
    [cb waitUntilCompleted];
    if (cb.status == MTLCommandBufferStatusCompleted && !cb.error) return true;
    printf("FAIL %s status=%lu %s\n", what, (unsigned long)cb.status, cb.error.description.UTF8String);
    return false;
}

// LDR void-extent block: a constant color with no extent coordinates.
static void constantBlock(uint8_t *b, const uint8_t c[4]) {
    memset(b, 0xFF, 8);
    b[0] = 0xFC;
    b[1] = 0xFD;
    for (int i = 0; i < 4; ++i) b[8 + 2 * i] = b[9 + 2 * i] = c[i];
}

static float toLinear(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc != 3) return 2;
        const bool host = !strcmp(argv[1], "system");
        id<MTLDevice> dev = nil;
        NSError *err = nil;
        if (host) {
            dev = MTLCreateSystemDefaultDevice();
        } else {
            NSBundle *bundle = [NSBundle bundleWithPath:@(argv[1])];
            if (![bundle loadAndReturnError:&err]) { printf("FAIL load %s\n", err.description.UTF8String); return 1; }
            io_service_t port = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("XnuCpuMetalAccelerator"));
            dev = (id<MTLDevice>)[(id<X1DeviceInit>)[bundle.principalClass alloc] initWithAcceleratorPort:port];
        }
        if (!dev) { printf("FAIL device\n"); return 1; }
        printf("device=%s\n", dev.name.UTF8String);
        id<MTLLibrary> lib = [dev newLibraryWithSource:kSource options:nil error:&err];
        id<MTLComputePipelineState> pso[2] = {};
        for (int i = 0; i < 2 && lib; ++i)
            pso[i] = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:i ? @"smp" : @"rd"] error:&err];
        if (!pso[0] || !pso[1]) { printf("FAIL pipeline %s\n", err.description.UTF8String); return 1; }
        id<MTLCommandQueue> q = [dev newCommandQueue];
        FILE *ref = fopen(argv[2], host ? "wb" : "rb");
        if (!ref) { printf("FAIL open %s\n", argv[2]); return 1; }

        std::mt19937 rng(20261221);
        unsigned long undefinedBlocks = 0, shown = 0, constantBad = 0, copyBad = 0, refBad = 0, refTotal = 0, readSampleBad = 0;
        float maxError[2] = {};
        const uint32_t sizes[][3] = {{512, 512, 1}, {257, 131, 5}};
        for (int srgb = 0; srgb < 2; ++srgb) for (int f = 0; f < 14; ++f) for (auto &z : sizes)
        for (int random = 0; random < 2; ++random) @autoreleasepool {
            const uint32_t bw = kDims[f][0], bh = kDims[f][1];
            // Adreno's sRGB decode is off by up to 0.0037, the same as for its RGBA8Unorm_sRGB textures.
            const float tolerance = srgb ? 4e-3f : 1e-3f;
            MTLTextureDescriptor *td = [MTLTextureDescriptor
                texture2DDescriptorWithPixelFormat:(MTLPixelFormat)((srgb ? 186 : 204) + f + (f >= 5))
                                             width:z[0] height:z[1] mipmapped:NO];
            td.mipmapLevelCount = z[2];
            td.usage = MTLTextureUsageShaderRead;
            td.storageMode = host ? MTLStorageModeShared : MTLStorageModeManaged;
            id<MTLTexture> a = [dev newTextureWithDescriptor:td];
            td.storageMode = MTLStorageModePrivate;
            id<MTLTexture> b = [dev newTextureWithDescriptor:td], c = [dev newTextureWithDescriptor:td];
            if (!a || !b || !c) { printf("FAIL texture srgb=%d %ux%u\n", srgb, bw, bh); return 1; }
            unsigned long bad0 = constantBad + copyBad, ref0 = refBad;
            for (uint32_t l = 0; l < z[2]; ++l) {
                const uint32_t w = std::max(1u, z[0] >> l), h = std::max(1u, z[1] >> l);
                const uint32_t nx = (w + bw - 1) / bw, ny = (h + bh - 1) / bh, row = nx * 16, pad = (row + 63) & ~63u;
                std::vector<uint8_t> blocks(row * ny), colors(nx * ny * 4);
                for (auto &v : colors) v = (uint8_t)rng();
                for (uint32_t i = 0; i < nx * ny; ++i) {
                    if (random) for (int k = 0; k < 16; ++k) blocks[i * 16 + k] = (uint8_t)rng();
                    else constantBlock(&blocks[i * 16], &colors[i * 4]);
                }
                // a: CPU upload in two pieces split on a block edge. b: buffer copy. c: texture copy of b.
                const uint32_t cut = (ny / 2) * bh;
                if (cut) [a replaceRegion:MTLRegionMake2D(0, 0, w, cut) mipmapLevel:l withBytes:blocks.data() bytesPerRow:row];
                [a replaceRegion:MTLRegionMake2D(0, cut, w, h - cut) mipmapLevel:l
                       withBytes:blocks.data() + (cut / bh) * row bytesPerRow:row];
                id<MTLBuffer> up = [dev newBufferWithLength:pad * ny options:MTLResourceStorageModeShared];
                id<MTLBuffer> down = [dev newBufferWithLength:pad * ny options:MTLResourceStorageModeShared];
                for (uint32_t y = 0; y < ny; ++y) memcpy((uint8_t *)up.contents + y * pad, &blocks[y * row], row);
                id<MTLCommandBuffer> cb = [q commandBuffer];
                id<MTLBlitCommandEncoder> e = [cb blitCommandEncoder];
                const MTLSize size = MTLSizeMake(w, h, 1);
                const MTLOrigin o = MTLOriginMake(0, 0, 0);
                [e copyFromBuffer:up sourceOffset:0 sourceBytesPerRow:pad sourceBytesPerImage:pad * ny sourceSize:size
                        toTexture:b destinationSlice:0 destinationLevel:l destinationOrigin:o];
                [e copyFromTexture:b sourceSlice:0 sourceLevel:l sourceOrigin:o sourceSize:size
                         toTexture:c destinationSlice:0 destinationLevel:l destinationOrigin:o];
                [e copyFromTexture:c sourceSlice:0 sourceLevel:l sourceOrigin:o sourceSize:size
                          toBuffer:down destinationOffset:0 destinationBytesPerRow:pad destinationBytesPerImage:pad * ny];
                [e endEncoding];
                if (!finish(cb, "copy")) return 1;
                for (uint32_t y = 0; y < ny; ++y)
                    copyBad += memcmp((uint8_t *)down.contents + y * pad, &blocks[y * row], row) != 0;

                std::vector<float> first;
                for (int pass = 0; pass < 3; ++pass) { // read a, sample b, read c
                    id<MTLBuffer> out = [dev newBufferWithLength:w * h * 16 options:MTLResourceStorageModeShared];
                    const uint32_t lw[2] = {l, w};
                    cb = [q commandBuffer];
                    id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
                    [ce setComputePipelineState:pso[pass == 1]];
                    [ce setTexture:(pass == 0 ? a : pass == 1 ? b : c) atIndex:0];
                    [ce setBuffer:out offset:0 atIndex:0];
                    [ce setBytes:lw length:8 atIndex:1];
                    [ce dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
                    [ce endEncoding];
                    if (!finish(cb, "read")) return 1;
                    const float *p = (const float *)out.contents;
                    if (!pass) first.assign(p, p + w * h * 4);
                    for (uint32_t i = 0; pass && i < w * h * 4; ++i) readSampleBad += std::fabs(p[i] - first[i]) > 1e-3f;
                }
                if (!random) for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) for (int k = 0; k < 4; ++k) {
                    float want = colors[((y / bh) * nx + x / bw) * 4 + k] / 255.0f;
                    if (srgb && k < 3) want = toLinear(want);
                    const float d = std::fabs(first[(y * w + x) * 4 + k] - want);
                    maxError[srgb] = std::max(maxError[srgb], d);
                    constantBad += !(d <= tolerance);
                } else if (host) {
                    fwrite(first.data(), 4, first.size(), ref);
                } else {
                    std::vector<float> r(first.size());
                    if (fread(r.data(), 4, r.size(), ref) != r.size()) { printf("FAIL short reference\n"); return 1; }
                    for (uint32_t y = 0; y < ny; ++y) for (uint32_t x = 0; x < nx; ++x) {
                        // Magenta in the reference marks a texel with a reserved or HDR encoding, which an LDR
                        // format does not define. Adreno decodes those differently, so count them apart.
                        bool diff = false, undefined = false;
                        for (uint32_t j = y * bh; j < std::min(h, (y + 1) * bh); ++j)
                            for (uint32_t i = x * bw; i < std::min(w, (x + 1) * bw); ++i) {
                                const float *want = &r[(j * w + i) * 4], *got = &first[(j * w + i) * 4];
                                const bool magenta = want[0] == 1 && want[1] == 0 && want[2] == 1 && want[3] == 1;
                                bool d = false;
                                for (int k = 0; k < 4; ++k) d |= !(std::fabs(want[k] - got[k]) <= tolerance);
                                undefined |= d && magenta;
                                if (d && !magenta && !diff && shown++ < 5)
                                    printf("diff %ux%u srgb=%d ref=%.4f,%.4f,%.4f,%.4f got=%.4f,%.4f,%.4f,%.4f\n", bw, bh, srgb,
                                           want[0], want[1], want[2], want[3], got[0], got[1], got[2], got[3]);
                                diff |= d && !magenta;
                            }
                        undefinedBlocks += undefined;
                        refBad += diff;
                        ++refTotal;
                    }
                }
            }
            if (constantBad + copyBad != bad0 || refBad != ref0)
                printf("BAD srgb=%d %ux%u size=%ux%u random=%d constant+copy=%lu ref=%lu\n", srgb, bw, bh, z[0], z[1],
                       random, constantBad + copyBad - bad0, refBad - ref0);
        }
        fclose(ref);
        printf("max constant error ldr=%.5f srgb=%.5f; %lu random blocks have undefined LDR texels\n",
               maxError[0], maxError[1], undefinedBlocks);
        const bool ok = !(constantBad + copyBad + refBad + readSampleBad);
        printf("%s constant=%lu copy=%lu read-vs-sample=%lu random-blocks=%lu/%lu\n", ok ? "PASS" : "FAIL",
               constantBad, copyBad, readSampleBad, refBad, refTotal);
        return !ok;
    }
}
