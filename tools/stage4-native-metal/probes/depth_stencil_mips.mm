// SPDX-License-Identifier: MIT
// Render a position-dependent depth and stencil pattern to every level of a Depth32Float_Stencil8
// pyramid, then read all levels back through sampled views. Loads a staged bundle directly, so the
// installed driver is not replaced.
//
//   xcrun clang++ -target arm64e-apple-macos27.0 -std=c++20 -fobjc-arc depth_stencil_mips.mm \
//     -framework Foundation -framework Metal -framework IOKit -o depth_stencil_mips
//   NATIVE_ADRENO_METAL_FORCE_PUBLISH=1 ./depth_stencil_mips /path/to/NativeAdrenoMetalV2.bundle
//   Repeat with NATIVE_METAL_FORCE_SYSMEM=1.
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <Metal/Metal.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <dlfcn.h>
#include <objc/runtime.h>

@protocol X1DeviceInit
- (instancetype)initWithAcceleratorPort:(io_service_t)port;
@end

static NSString *const kSource = @R"(
#include <metal_stdlib>
using namespace metal;
struct V { float4 p [[position]]; };
vertex V vs(uint i [[vertex_id]]) { return {float4(i == 1 ? 3.0 : -1.0, i == 2 ? 3.0 : -1.0, 0.5, 1.0)}; }
struct D { float d [[depth(any)]]; };
fragment D fs(V in [[stage_in]], constant uint &level [[buffer(0)]]) {
    uint2 c = uint2(in.p.xy);
    return {float(level * 1024 + (c.x * 7 + c.y * 13) % 1021) / 16384.0};
}
kernel void rd(depth2d<float, access::read> d [[texture(0)]], texture2d<uint, access::read> s [[texture(1)]],
               device float *od [[buffer(0)]], device uint *os [[buffer(1)]], constant uint2 &lw [[buffer(2)]],
               uint2 g [[thread_position_in_grid]]) {
    od[g.y * lw.y + g.x] = d.read(g, lw.x);
    os[g.y * lw.y + g.x] = s.read(g, lw.x).x;
}
)";

static bool finish(id<MTLCommandBuffer> cb, const char *what) {
    [cb commit];
    [cb waitUntilCompleted];
    if (cb.status == MTLCommandBufferStatusCompleted && !cb.error) return true;
    printf("FAIL %s status=%lu %s\n", what, (unsigned long)cb.status, cb.error.description.UTF8String);
    return false;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc != 2) return 2;
        NSBundle *bundle = [NSBundle bundleWithPath:@(argv[1])];
        NSError *err = nil;
        if (![bundle loadAndReturnError:&err]) { printf("FAIL load %s\n", err.description.UTF8String); return 1; }
        Class cls = bundle.principalClass;
        io_service_t port = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("XnuCpuMetalAccelerator"));
        id<MTLDevice> dev = (id<MTLDevice>)[(id<X1DeviceInit>)[cls alloc] initWithAcceleratorPort:port];
        if (!dev) { printf("FAIL device class=%s port=%u\n", class_getName(cls), port); return 1; }
        Dl_info di{};
        dladdr((__bridge const void *)cls, &di);
        printf("device=%s image=%s\n", dev.name.UTF8String, di.dli_fname);
        id<MTLLibrary> lib = [dev newLibraryWithSource:kSource options:nil error:&err];
        if (!lib) { printf("FAIL library %s\n", err.description.UTF8String); return 1; }
        MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = [lib newFunctionWithName:@"vs"];
        pd.fragmentFunction = [lib newFunctionWithName:@"fs"];
        pd.depthAttachmentPixelFormat = pd.stencilAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
        id<MTLRenderPipelineState> rps = [dev newRenderPipelineStateWithDescriptor:pd error:&err];
        id<MTLComputePipelineState> cps = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"rd"] error:&err];
        if (!rps || !cps) { printf("FAIL pipeline %s\n", err.description.UTF8String); return 1; }
        MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
        dd.depthCompareFunction = MTLCompareFunctionAlways;
        dd.depthWriteEnabled = YES;
        dd.frontFaceStencil.depthStencilPassOperation = MTLStencilOperationReplace;
        dd.backFaceStencil.depthStencilPassOperation = MTLStencilOperationReplace;
        id<MTLDepthStencilState> dss = [dev newDepthStencilStateWithDescriptor:dd];
        id<MTLCommandQueue> q = [dev newCommandQueue];

        unsigned long total = 0;
        struct { uint32_t w, h, n; } sizes[] = {{16, 16, 4}, {256, 256, 9}, {257, 257, 4}, {100, 40, 3}, {960, 600, 5}};
        for (auto &z : sizes) for (int order = 0; order < 2; ++order) @autoreleasepool {
            MTLTextureDescriptor *td = [MTLTextureDescriptor
                texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float_Stencil8 width:z.w height:z.h mipmapped:NO];
            td.mipmapLevelCount = z.n;
            td.storageMode = MTLStorageModePrivate;
            td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
            id<MTLTexture> t = [dev newTextureWithDescriptor:td];
            if (!t) { printf("FAIL texture %ux%u mips=%u\n", z.w, z.h, z.n); return 1; }
            // Both directions, so an overlap between any two levels or planes is overwritten and seen.
            for (uint32_t i = 0; i < z.n; ++i) {
                const uint32_t l = order ? z.n - 1 - i : i;
                const uint32_t w = std::max(1u, z.w >> l);
                MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
                rp.depthAttachment.texture = t; rp.depthAttachment.level = l;
                rp.depthAttachment.loadAction = MTLLoadActionClear; rp.depthAttachment.storeAction = MTLStoreActionStore;
                rp.stencilAttachment.texture = t; rp.stencilAttachment.level = l;
                rp.stencilAttachment.loadAction = MTLLoadActionClear; rp.stencilAttachment.storeAction = MTLStoreActionStore;
                rp.stencilAttachment.clearStencil = 0x10 + l;
                for (int pass = 0; pass < 2; ++pass) {
                    // Pass 0 clears and draws. Pass 1 loads, so a wrong LOAD location is visible too.
                    if (pass) rp.depthAttachment.loadAction = rp.stencilAttachment.loadAction = MTLLoadActionLoad;
                    id<MTLCommandBuffer> cb = [q commandBuffer];
                    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
                    if (!e) { printf("FAIL encoder level=%u %s\n", l, cb.error.description.UTF8String); return 1; }
                    [e setRenderPipelineState:rps];
                    [e setDepthStencilState:dss];
                    [e setFragmentBytes:&l length:4 atIndex:0];
                    if (!pass) {
                        [e setStencilReferenceValue:0x10 + l];
                        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                        [e setScissorRect:MTLScissorRect{0, 0, (w + 1) / 2, std::max(1u, z.h >> l)}];
                        [e setStencilReferenceValue:0x80 + l];
                        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                    }
                    [e endEncoding];
                    if (!finish(cb, "render")) return 1;
                }
            }
            id<MTLTexture> dv = [t newTextureViewWithPixelFormat:MTLPixelFormatDepth32Float textureType:MTLTextureType2D
                                                          levels:NSMakeRange(0, z.n) slices:NSMakeRange(0, 1)];
            id<MTLTexture> sv = [t newTextureViewWithPixelFormat:MTLPixelFormatX32_Stencil8 textureType:MTLTextureType2D
                                                          levels:NSMakeRange(0, z.n) slices:NSMakeRange(0, 1)];
            if (!dv || !sv) { printf("FAIL views\n"); return 1; }
            for (uint32_t l = 0; l < z.n; ++l) {
                const uint32_t w = std::max(1u, z.w >> l), h = std::max(1u, z.h >> l), lw[2] = {l, w};
                id<MTLBuffer> od = [dev newBufferWithLength:w * h * 4 options:MTLResourceStorageModeShared];
                id<MTLBuffer> os = [dev newBufferWithLength:w * h * 4 options:MTLResourceStorageModeShared];
                id<MTLCommandBuffer> cb = [q commandBuffer];
                id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
                [e setComputePipelineState:cps];
                [e setTexture:dv atIndex:0]; [e setTexture:sv atIndex:1];
                [e setBuffer:od offset:0 atIndex:0]; [e setBuffer:os offset:0 atIndex:1];
                [e setBytes:lw length:8 atIndex:2];
                [e dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
                [e endEncoding];
                if (!finish(cb, "read")) return 1;
                const float *pd = (const float *)od.contents; const uint32_t *ps = (const uint32_t *)os.contents;
                unsigned long badD = 0, badS = 0;
                for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) {
                    badD += std::fabs(pd[y * w + x] - float(l * 1024 + (x * 7 + y * 13) % 1021) / 16384.0f) > 1e-6f;
                    badS += ps[y * w + x] != (x < (w + 1) / 2 ? 0x80 + l : 0x10 + l);
                }
                if (badD || badS)
                    printf("BAD %ux%u order=%d level=%u (%ux%u) depth=%lu stencil=%lu first=%f/%x\n",
                           z.w, z.h, order, l, w, h, badD, badS, pd[0], ps[0]);
                total += badD + badS;
            }
            printf("checked %ux%u mips=%u order=%d\n", z.w, z.h, z.n, order);
        }
        printf("%s bad=%lu\n", total ? "FAIL" : "PASS", total);
        return total != 0;
    }
}
