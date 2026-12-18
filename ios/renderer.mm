// Consume the same recorded Direct3D calls as Android, with a Metal backend.
// MojoShader converts shader model 3 tokens into Metal Shading Language.
#if !__has_feature(objc_arc)
#error "OpenSA2 Metal resources require Objective-C ARC"
#endif
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include "renderer.h"
#include "texcodec.h"
#include "mojoshader.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <unordered_map>
#include <map>
#include <vector>
#include <cstring>

namespace {
using U = uint32_t;
using Bytes = std::vector<uint8_t>;
using Tex = id<MTLTexture>;
using Pipeline = id<MTLRenderPipelineState>;
struct Attribute {
    int slot, usage, index;
};
struct Shader {
    id<MTLFunction> fn;
    std::vector<Attribute> attributes;
    std::vector<U> constants;
    std::vector<U> samplers;
};
struct Element {
    uint16_t stream, offset;
    uint8_t type, method, usage, index;
};
struct Float4 {
    float v[4];
};
struct Viewport {
    U x, y, w, h;
    float zn, zf;
};
using Key = std::array<U, 9>;
id<MTLDevice> device;
id<MTLCommandQueue> queue;
id<MTLCommandBuffer> cmd;
id<MTLRenderCommandEncoder> encoder;
id<CAMetalDrawable> drawable;
CAMetalLayer *layer;
Tex depth, white;
U depthSurface;
// A guest depth surface can be used both for the scaled drawable and for
// native-size offscreen targets. Keep the two physical textures distinct.
std::unordered_map<U, std::unordered_map<uint64_t, Tex>> depthBySurface;
std::unordered_map<U, Tex> textures;
std::unordered_map<U, Shader> shaders;
std::unordered_map<U, std::vector<Element>> decls;
std::unordered_map<U, Bytes> buffers;
std::unordered_map<U, U> surfaces;
std::unordered_map<U, id<MTLDepthStencilState>> depths;
std::unordered_map<U, id<MTLSamplerState>> samplers;
std::map<Key, Pipeline> pipelines;
U vs, ps, decl, vbo, ibo, stride, offset, back, target;
U boundTextures[16], wrap[16][2], state[256];
Float4 vc[256], fc[256];
Viewport viewport{0, 0, 1280, 720, 0, 1};
U scissor[4] = {0, 0, 1280, 720};
MTLClearColor clearColor = MTLClearColorMake(0, 0, 0, 1);
double clearZ = 1;
bool clearC = true, clearD = true;
U draws;
int shortSideLimit = 720;
bool drawBack = true;
struct BoundState {
    Pipeline pipeline = nil;
    MTLViewport viewport{};
    MTLScissorRect scissor{};
    U depthKey = ~0u, cull = ~0u, alpha = ~0u;
    float pointSize = -1;
    U vsId = ~0u, psId = ~0u;
    Tex texture[16]{};
    id<MTLSamplerState> sampler[16]{};
    bool defaults = false;
};
BoundState bound;
bool constantsDirty[2] = {true, true};
float defaultVertex[4] = {1, 1, 1, 1};

// Combine transient vertex and index uploads into shared pages. Metal retains
// each page until its command buffer completes.
id<MTLBuffer> page;
size_t cursor;
size_t upload(const void *data, size_t n) {
    if (!page || cursor + n > page.length) {
        page = [device newBufferWithLength:std::max<size_t>(1 << 20, n) options:MTLResourceStorageModeShared];
        cursor = 0;
    }
    const size_t pos = cursor;
    if (page)
        memcpy((uint8_t *)page.contents + pos, data, n);
    cursor = (cursor + n + 15) & ~size_t(15);
    return pos;
}
template <class T> T read(const Sa2Blob *b) {
    T v{};
    if (b && b->len >= sizeof(T))
        memcpy(&v, b->data, sizeof v);
    return v;
}
Tex texture(U w, U h, const uint8_t *bgra = nullptr, bool render = false) {
    if (!w || !h || w > 8192 || h > 8192)
        return nil;
    auto d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                width:w
                                                               height:h
                                                            mipmapped:NO];
    d.usage = render ? (MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead) : MTLTextureUsageShaderRead;
    Tex t = [device newTextureWithDescriptor:d];
    if (bgra)
        [t replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:bgra bytesPerRow:w * 4];
    return t;
}
void loadFile(const Sa2Record &r) {
    auto info = read<sa2s_desc_file_texture>(r.blob(SA2S_BLOB_DESC));
    auto file = r.blob(SA2S_BLOB_FILE);
    if (!info.object || !file)
        return;
    Bytes pixels;
    tex::DdsInfo d;
    U w, h;
    std::string err;
    if (tex::parse_dds(file->data, file->len, &d)) {
        w = d.w;
        h = d.h;
        if (!w || !h || w > 8192 || h > 8192 ||
            uint64_t(d.data_offset) + tex::level_bytes(w, h, d.fmt) > file->len ||
            !tex::decode_level_sampled(file->data + d.data_offset, w, h, d.fmt, tex::level_pitch(w, d.fmt),
                                       &pixels))
            return;
    } else if (!tex::decode_png(file->data, file->len, &pixels, &w, &h, &err))
        return;
    textures[info.object] = texture(w, h, pixels.data());
}
void unlock(const Sa2Record &r) {
    auto b = r.blob(SA2S_BLOB_LOCKED);
    auto l = read<sa2s_lock_info>(r.blob(SA2S_BLOB_LOCK));
    if (!b || !l.object || l.level)
        return;
    if (!l.pitch) {
        if (uint64_t(l.offset) + b->len > 64u * 1024 * 1024)
            return;
        auto &v = buffers[l.object];
        if (v.size() < l.offset + b->len)
            v.resize(l.offset + b->len);
        memcpy(v.data() + l.offset, b->data, b->len);
        return;
    }
    U w = l.has_rect ? l.rect[2] - l.rect[0] : l.width, h = l.has_rect ? l.rect[3] - l.rect[1] : l.height;
    if (!w || !h || w > 8192 || h > 8192 || tex::level_pitch(w, l.format) > l.pitch ||
        uint64_t(tex::level_rows(h, l.format) - 1) * l.pitch + tex::level_pitch(w, l.format) > b->len)
        return;
    Bytes pixels;
    if (!tex::decode_level_sampled(b->data, w, h, l.format, l.pitch, &pixels))
        return;
    U key = l.container ? l.container : l.object;
    Tex old = textures[key];
    if (l.has_rect && old && l.rect[0] >= 0 && l.rect[1] >= 0 && l.rect[2] <= old.width &&
        l.rect[3] <= old.height)
        [old replaceRegion:MTLRegionMake2D(l.rect[0], l.rect[1], w, h)
               mipmapLevel:0
                 withBytes:pixels.data()
               bytesPerRow:w * 4];
    else
        textures[key] = texture(w, h, pixels.data());
}
void shader(U key, const Sa2Blob *b) {
    if (!key || !b)
        return;
    const auto *p =
        MOJOSHADER_parse("metal", "game", b->data, b->len, nullptr, 0, nullptr, 0, nullptr, nullptr, nullptr);
    if (!p->output) {
        if (p->error_count)
            fprintf(stderr, "MSL: %s\n", p->errors[0].error);
        MOJOSHADER_freeParseData(p);
        return;
    }
    Shader &s = shaders[key];
    s = Shader{};
    NSString *source =
        [@"#include <metal_stdlib>\n" stringByAppendingString:[NSString stringWithUTF8String:p->output]];
    // D3D loop register aL is scalar in Metal.
    source = [source stringByReplacingOccurrencesOfString:@"aL.x" withString:@"aL"];
    if (p->shader_type == MOJOSHADER_TYPE_VERTEX) {
        // Point-list particles require an explicit raster size on Metal.
        source = [source
            stringByReplacingOccurrencesOfString:@"float4 o0 [[position]];"
                                      withString:@"float4 o0 [[position]]; float diameter [[point_size]];"];
        source = [source
            stringByReplacingOccurrencesOfString:@"vertex game_Output game ("
                                      withString:
                                          @"vertex game_Output game (constant float &psize [[buffer(4)]],"];
        source = [source stringByReplacingOccurrencesOfString:@"return output;"
                                                   withString:@"output.diameter=psize; return output;"];
    }
    if (p->shader_type == MOJOSHADER_TYPE_PIXEL) {
        // Fixed-function D3D9 alpha test runs after the pixel shader.
        source = [source
            stringByReplacingOccurrencesOfString:@"fragment game_Output game ("
                                      withString:
                                          @"fragment game_Output game (constant uint2 &test [[buffer(3)]],"];
        source = [source stringByReplacingOccurrencesOfString:@"]],\n) {" withString:@"]]\n) {"];
        source = [source
            stringByReplacingOccurrencesOfString:@"return output;"
                                      withString:@"uint alpha=uint(saturate(output.oC0.a)*255.0f+0.5f);"
                                                  "uint ref=test.y; bool "
                                                  "pass[]={true,false,alpha<ref,alpha==ref,alpha<=ref,alpha>"
                                                  "ref,alpha!=ref,alpha>=ref,true};"
                                                  "if(!pass[test.x]) discard_fragment(); return output;"];
    }
    NSError *error = nil;
    id<MTLLibrary> lib = [device newLibraryWithSource:source options:nil error:&error];
    if (!lib)
        NSLog(@"Shader %x: %@", key, error);
    s.fn = [lib newFunctionWithName:@"game"];
    for (int j = 0; j < p->uniform_count; j++) {
        auto &c = p->uniforms[j];
        if (c.constant)
            continue;
        for (int k = 0; k < std::max(1, c.array_count); k++)
            s.constants.push_back((c.index + k) & 255);
    }
    for (int j = 0; j < p->attribute_count; j++) {
        auto &a = p->attributes[j];
        s.attributes.push_back({atoi(a.name + 1), a.usage, a.index});
    }
    for (int j = 0; j < p->sampler_count; j++)
        s.samplers.push_back(p->samplers[j].index);
    MOJOSHADER_freeParseData(p);
    pipelines.clear();
}
MTLBlendFactor factor(U n) {
    static const MTLBlendFactor factors[] = {MTLBlendFactorZero,
                                             MTLBlendFactorZero,
                                             MTLBlendFactorOne,
                                             MTLBlendFactorSourceColor,
                                             MTLBlendFactorOneMinusSourceColor,
                                             MTLBlendFactorSourceAlpha,
                                             MTLBlendFactorOneMinusSourceAlpha,
                                             MTLBlendFactorDestinationAlpha,
                                             MTLBlendFactorOneMinusDestinationAlpha,
                                             MTLBlendFactorDestinationColor,
                                             MTLBlendFactorOneMinusDestinationColor,
                                             MTLBlendFactorSourceAlphaSaturated};
    return n < 12 ? factors[n] : MTLBlendFactorOne;
}
Pipeline pipeline(U pitch) {
    Key k = {vs, ps, decl, pitch, state[27], state[19], state[20], state[171], state[168]};
    if (auto it = pipelines.find(k); it != pipelines.end())
        return it->second;
    if (!shaders[vs].fn || !shaders[ps].fn || !pitch)
        return nil;
    auto d = [MTLRenderPipelineDescriptor new];
    d.vertexFunction = shaders[vs].fn;
    d.fragmentFunction = shaders[ps].fn;
    d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    auto c = d.colorAttachments[0];
    c.pixelFormat = MTLPixelFormatBGRA8Unorm;
    c.blendingEnabled = state[27] != 0;
    c.sourceRGBBlendFactor = c.sourceAlphaBlendFactor = factor(state[19]);
    c.destinationRGBBlendFactor = c.destinationAlphaBlendFactor = factor(state[20]);
    c.rgbBlendOperation = (MTLBlendOperation)std::clamp<int>(int(state[171]) - 1, 0, 4);
    c.writeMask = (MTLColorWriteMask)(((state[168] & 1) << 3) | ((state[168] & 2) << 1) |
                                      ((state[168] & 4) >> 1) | ((state[168] & 8) >> 3));
    auto vd = [MTLVertexDescriptor vertexDescriptor];
    // Metal rejects any nonzero layout stride without a referencing
    // attribute, even if the buffer is bound to the encoder.
    bool hasVertexData = false, hasDefault = false;
    for (auto a : shaders[vs].attributes) {
        auto at = vd.attributes[a.slot];
        at.bufferIndex = 2;
        at.format = MTLVertexFormatFloat4;
        for (auto e : decls[decl]) {
            if (e.usage != a.usage || e.index != a.index || e.stream != 0 || e.type > 4)
                continue;
            if (e.offset + (e.type == 4 ? 4u : 4u * (e.type + 1)) > pitch)
                continue;
            at.bufferIndex = 1;
            at.offset = e.offset;
            at.format = e.type == 4 ? MTLVertexFormatUChar4Normalized_BGRA
                                    : (MTLVertexFormat)(MTLVertexFormatFloat + e.type);
            break;
        }
        if (at.bufferIndex == 1)
            hasVertexData = true;
        else
            hasDefault = true;
    }
    if (hasVertexData)
        vd.layouts[1].stride = pitch;
    if (hasDefault) {
        vd.layouts[2].stride = 16;
        vd.layouts[2].stepFunction = MTLVertexStepFunctionConstant;
        vd.layouts[2].stepRate = 0;
    }
    d.vertexDescriptor = vd;
    NSError *err = nil;
    if (getenv("OPENSA2_DIAGNOSTICS"))
        fprintf(stderr, "pipeline vs=%x ps=%x decl=%x stride=%u\n", vs, ps, decl, pitch);
    auto p = [device newRenderPipelineStateWithDescriptor:d error:&err];
    if (!p)
        NSLog(@"Pipeline %x/%x: %@", vs, ps, err);
    return pipelines[k] = p;
}
void finishPass() {
    if (encoder) {
        [encoder endEncoding];
        encoder = nil;
    }
}
Tex activeTarget() {
    if (!target || target == back)
        return nil;
    const auto surface = surfaces.find(target);
    const auto it = textures.find(surface == surfaces.end() ? target : surface->second);
    return it == textures.end() ? nil : it->second;
}
bool begin() {
    if (encoder)
        return true;
    Tex t = activeTarget();
    if (!t && !drawBack) {
        clearC = clearD = false;
        return false;
    }
    if (!cmd)
        cmd = [queue commandBuffer];
    if (!t) {
        if (!drawable) {
            // Keep UIKit controls at native scale. Limit the fill cost of
            // the 3D surface on Retina displays without distorting its aspect.
            CGSize points = layer.bounds.size;
            CGFloat shortSide = std::min(points.width, points.height);
            if (shortSide > 0) {
                CGFloat scale = std::min(layer.contentsScale, CGFloat(shortSideLimit) / shortSide);
                CGSize pixels = CGSizeMake(round(points.width * scale), round(points.height * scale));
                if (!CGSizeEqualToSize(layer.drawableSize, pixels))
                    layer.drawableSize = pixels;
            }
            drawable = [layer nextDrawable];
        }
        t = drawable.texture;
    }
    if (!t)
        return false;
    const uint64_t extent = (uint64_t(t.width) << 32) | t.height;
    auto &attachments = depthBySurface[depthSurface];
    depth = attachments[extent];
    if (!depth) {
        auto dd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                                                                     width:t.width
                                                                    height:t.height
                                                                 mipmapped:NO];
        dd.storageMode = MTLStorageModePrivate;
        dd.usage = MTLTextureUsageRenderTarget;
        depth = [device newTextureWithDescriptor:dd];
        if (!depth)
            return false;
        attachments[extent] = depth;
        clearD = true;
    }
    auto p = [MTLRenderPassDescriptor renderPassDescriptor];
    auto c = p.colorAttachments[0];
    c.texture = t;
    c.clearColor = clearColor;
    c.loadAction = clearC ? MTLLoadActionClear : MTLLoadActionLoad;
    c.storeAction = MTLStoreActionStore;
    auto z = p.depthAttachment;
    z.texture = depth;
    z.clearDepth = clearZ;
    z.loadAction = clearD ? MTLLoadActionClear : MTLLoadActionLoad;
    z.storeAction = MTLStoreActionStore;
    encoder = [cmd renderCommandEncoderWithDescriptor:p];
    bound = BoundState{};
    clearC = clearD = false;
    return encoder != nil;
}
void uniforms(Shader &s, Float4 *bank, bool vert) {
    U &last = vert ? bound.vsId : bound.psId;
    U shaderId = vert ? vs : ps;
    if (last != shaderId || constantsDirty[!vert]) {
        last = shaderId;
        constantsDirty[!vert] = false;
        Float4 regs[256];
        U n = 0;
        for (auto j : s.constants)
            if (n < 256)
                regs[n++] = bank[j];
        if (n) {
            if (vert)
                [encoder setVertexBytes:regs length:n * 16 atIndex:0];
            else
                [encoder setFragmentBytes:regs length:n * 16 atIndex:0];
        }
    }
    for (U j : s.samplers) {
        if (j >= 16)
            continue;
        U key = wrap[j][0] * 16 + wrap[j][1];
        auto &sample = samplers[key];
        if (!sample) {
            auto desc = [MTLSamplerDescriptor new];
            desc.minFilter = desc.magFilter = MTLSamplerMinMagFilterLinear;
            auto mode = [](U v) {
                // D3DTADDRESS_BORDER uses transparent black for the game's
                // projected shadows. Repeating the map tiles the silhouette.
                return v == 4   ? MTLSamplerAddressModeClampToZero
                       : v == 3 ? MTLSamplerAddressModeClampToEdge
                       : v == 2 ? MTLSamplerAddressModeMirrorRepeat
                                : MTLSamplerAddressModeRepeat;
            };
            desc.sAddressMode = mode(wrap[j][0]);
            desc.tAddressMode = mode(wrap[j][1]);
            sample = [device newSamplerStateWithDescriptor:desc];
        }
        Tex t = textures[boundTextures[j]] ?: white;
        if (bound.texture[j] != t) {
            [encoder setFragmentTexture:t atIndex:j];
            bound.texture[j] = t;
        }
        if (bound.sampler[j] != sample) {
            [encoder setFragmentSamplerState:sample atIndex:j];
            bound.sampler[j] = sample;
        }
    }
}
void draw(const Sa2Record &r) {
    bool indexed = r.slot == 82 || r.slot == 84, up = r.slot >= 83;
    U kind = r.arg(0), prims = r.arg(!indexed ? (up ? 1 : 2) : (up ? 3 : 5));
    if (!prims || prims > 1000000 || kind < 1 || kind > 6)
        return;
    U count = kind == 1   ? prims
              : kind == 2 ? prims * 2
              : kind == 3 ? prims + 1
              : kind == 4 ? prims * 3
                          : prims + 2;
    U pitch = up ? r.arg(indexed ? 7 : 3) : stride;
    if (!pitch || pitch > 2048)
        return;
    auto vb = r.blob(1, indexed ? 6 : 2), ib = r.blob(1, 4);
    if (up && (!vb || (indexed && !ib)))
        return;
    auto &buf = buffers[vbo];
    auto &indices = buffers[ibo];
    size_t off = up ? 0 : offset + uint64_t(r.arg(1)) * pitch;
    if (!up && off >= buf.size())
        return;
    const uint8_t *data = up ? vb->data : buf.data() + off;
    size_t bytes = up ? vb->len : buf.size() - off;
    if (!bytes || (!indexed && bytes < uint64_t(pitch) * count))
        return;
    // Bound the vertex upload by the range this draw can actually read.
    // Preserve native indices for Metal except for D3D triangle fans.
    const U indexSize = up && indexed && r.arg(5) == 102 ? 4 : 2;
    const uint8_t *src = nullptr;
    U vertices = count;
    if (indexed) {
        size_t pos = up ? 0 : size_t(r.arg(4)) * indexSize;
        if (pos + size_t(indexSize) * count > (up ? ib->len : indices.size()))
            return;
        src = up ? ib->data : indices.data() + pos;
        U largest = 0;
        for (U j = 0; j < count; ++j) {
            U index = 0;
            memcpy(&index, src + j * indexSize, indexSize);
            largest = std::max(largest, index);
        }
        if (largest >= bytes / pitch) return;
        vertices = largest + 1;
    }
    bytes = size_t(vertices) * pitch;
    auto p = pipeline(pitch);
    if (!p || !begin())
        return;
    auto &v = viewport;
    double sx = depth.width / 1280., sy = depth.height / 720.;
    double ox = 0, oy = 0;
    if (target && target != back)
        sx = sy = 1;
    else {
        sx = sy = std::min(sx, sy);
        ox = (depth.width - 1280 * sx) / 2;
        oy = (depth.height - 720 * sy) / 2;
    }
    MTLViewport vp = {ox + v.x * sx, oy + v.y * sy, v.w * sx, v.h * sy, v.zn, v.zf};
    if (memcmp(&bound.viewport, &vp, sizeof vp)) {
        [encoder setViewport:vp];
        bound.viewport = vp;
    }
    float diameter = 1;
    if (kind == 1) {
        memcpy(&diameter, &state[154], 4);
        diameter = std::isfinite(diameter) ? std::clamp<float>(diameter * sx, 1, 64) : 1;
    }
    if (bound.pointSize != diameter) {
        [encoder setVertexBytes:&diameter length:sizeof diameter atIndex:4];
        bound.pointSize = diameter;
    }
    MTLScissorRect rect = {0, 0, depth.width, depth.height};
    if (state[174]) {
        U left = ox + scissor[0] * sx, top = oy + scissor[1] * sy,
          right = std::min<U>(U(depth.width), ox + scissor[2] * sx),
          bottom = std::min<U>(U(depth.height), oy + scissor[3] * sy);
        if (left >= right || top >= bottom)
            return;
        rect = {left, top, right - left, bottom - top};
    }
    if (memcmp(&bound.scissor, &rect, sizeof rect)) {
        [encoder setScissorRect:rect];
        bound.scissor = rect;
    }
    if (bound.pipeline != p) {
        [encoder setRenderPipelineState:p];
        bound.pipeline = p;
    }
    const bool useDepth = depthSurface && state[7];
    U zkey = (useDepth ? state[23] : 8) + (state[14] && useDepth ? 16 : 0);
    if (bound.depthKey != zkey) {
        bound.depthKey = zkey;
        auto &z = depths[zkey];
        if (!z) {
            auto d = [MTLDepthStencilDescriptor new];
            d.depthWriteEnabled = zkey >= 16;
            d.depthCompareFunction = (MTLCompareFunction)std::clamp<int>((zkey & 15) - 1, 0, 7);
            z = [device newDepthStencilStateWithDescriptor:d];
        }
        [encoder setDepthStencilState:z];
    }
    if (bound.cull != state[22]) {
        bound.cull = state[22];
        [encoder setCullMode:state[22] == 1   ? MTLCullModeNone
                             : state[22] == 2 ? MTLCullModeFront
                                              : MTLCullModeBack];
    }
    U test[] = {state[15] ? std::min(state[25], 8u) : 0u, state[24] & 255};
    const U alpha = (test[0] << 8) | test[1];
    if (bound.alpha != alpha) {
        [encoder setFragmentBytes:test length:sizeof test atIndex:3];
        bound.alpha = alpha;
    }
    uniforms(shaders[vs], vc, true);
    uniforms(shaders[ps], fc, false);
    if (!bound.defaults) {
        [encoder setVertexBytes:defaultVertex length:16 atIndex:2];
        bound.defaults = true;
    }
    if (bytes <= 4096)
        [encoder setVertexBytes:data length:bytes atIndex:1];
    else {
        size_t pos = upload(data, bytes);
        if (!page)
            return;
        [encoder setVertexBuffer:page offset:pos atIndex:1];
    }
    MTLPrimitiveType type = kind == 6 ? MTLPrimitiveTypeTriangle : (MTLPrimitiveType)(kind - 1);
    if (indexed || kind == 6) {
        std::vector<U> fan;
        U width = indexSize;
        if (kind == 6) {
            width = 4;
            count = prims * 3;
            fan.reserve(count);
            for (U j = 0; j < count; j++) {
                U index = j % 3 ? j / 3 + j % 3 : 0;
                U n = index;
                if (src) {
                    n = 0;
                    memcpy(&n, src + index * indexSize, indexSize);
                }
                fan.push_back(n);
            }
            src = reinterpret_cast<const uint8_t *>(fan.data());
        }
        size_t indexOffset = upload(src, size_t(count) * width);
        if (!page)
            return;
        [encoder drawIndexedPrimitives:type
                            indexCount:count
                             indexType:(width == 2 ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32)
                           indexBuffer:page
                     indexBufferOffset:indexOffset];
    } else
        [encoder drawPrimitives:type vertexStart:0 vertexCount:count];
    draws++;
}
} // namespace
bool metalStart(SDL_Window *window) {
    auto view = SDL_Metal_CreateView(window);
    if (!view)
        return false;
    layer = (__bridge CAMetalLayer *)SDL_Metal_GetLayer(view);
    device = MTLCreateSystemDefaultDevice();
    layer.device = device;
    layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer.opaque = YES;
    queue = [device newCommandQueue];
    U solid = ~0u;
    white = texture(1, 1, (uint8_t *)&solid);
    state[154] = 0x3f800000;
    state[25] = 8;
    state[7] = state[14] = 1;
    state[19] = 2;
    state[20] = 1;
    state[22] = 3;
    state[23] = 4;
    state[168] = 15;
    state[171] = 1;
    return queue && layer;
}
void metalConfigureFrame(int shortSide, bool drawBackBuffer) {
    shortSideLimit = shortSide;
    drawBack = drawBackBuffer;
}
void metalRecord(const Sa2Record &r) {
    auto arg = [&](int n) { return r.arg(n); };
    auto out = [&](int n) { return read<U>(r.blob(2, n)); };
    if (r.kind == SA2S_D3DX) {
        if (r.entry == 1)
            loadFile(r);
        if (r.entry == 2 && out(7))
            textures[out(7)] = texture(arg(1), arg(2), nullptr, true);
        return;
    }
    if (r.kind != SA2S_CALL)
        return;
    if (r.slot == 2 && !r.eax) {
        textures.erase(r.self);
        buffers.erase(r.self);
        surfaces.erase(r.self);
        depthBySurface.erase(r.self);
        return;
    }
    if (r.blob(6)) {
        unlock(r);
        return;
    }
    if (r.type == 0 && r.slot == 16) {
        auto desc = read<sa2s_desc_device>(r.blob(5));
        back = desc.render_target;
        depthSurface = desc.depth_stencil;
        return;
    }
    if (r.type == 2 && r.slot == 18) {
        surfaces[out(1)] = r.self;
        return;
    }
    if (r.type != 1)
        return;
    auto b = r.blob(1);
    switch (r.slot) {
    case 23:
        if (out(6))
            textures[out(6)] = texture(arg(0), arg(1), nullptr, true);
        break;
    case 28:
        if (out(6))
            textures[out(6)] = texture(arg(0), arg(1), nullptr, true);
        break;
    case 37:
        if (!arg(0) && arg(1) && !r.eax) {
            if (target != arg(1)) {
                finishPass();
                target = arg(1);
            }
            // D3D9 resets both rectangles even on a redundant bind. The
            // previous viewport may cover just a fraction of a shadow map.
            Tex t = activeTarget();
            U w = t ? U(t.width) : 1280u, h = t ? U(t.height) : 720u;
            viewport = {0, 0, w, h, 0, 1};
            scissor[0] = scissor[1] = 0;
            scissor[2] = w;
            scissor[3] = h;
        }
        break;
    case 39:
        if (depthSurface != arg(0)) {
            finishPass();
            depthSurface = arg(0);
        }
        break;
    case 43: {
        finishPass();
        U c = arg(3);
        if (arg(2) & 1) {
            clearC = true;
            clearColor = MTLClearColorMake((c >> 16 & 255) / 255., (c >> 8 & 255) / 255., (c & 255) / 255.,
                                           (target && target != back) ? (c >> 24) / 255. : 1.);
        }
        if (arg(2) & 2) {
            clearD = true;
            U bits = arg(4);
            float z;
            memcpy(&z, &bits, 4);
            clearZ = z;
        }
        // A later SetRenderTarget may precede the very first draw.
        // Consume this clear on the attachment that was active at the call.
        begin();
        break;
    }
    case 47:
        viewport = read<Viewport>(b);
        break;
    case 57:
        if (arg(0) < 256)
            state[arg(0)] = arg(1);
        break;
    case 65:
        if (arg(0) < 16)
            boundTextures[arg(0)] = arg(1);
        break;
    case 69:
        if (arg(0) < 16 && arg(1) >= 1 && arg(1) <= 2)
            wrap[arg(0)][arg(1) - 1] = arg(2);
        break;
    case 75:
        if (b && b->len >= 16)
            memcpy(scissor, b->data, 16);
        break;
    case 81:
    case 82:
    case 83:
    case 84:
        // Preserve resource updates, state and offscreen passes across frames.
        if (drawBack || (target && target != back))
            draw(r);
        else
            clearC = clearD = false;
        break;
    case 86:
        if (b && out(1)) {
            auto &d = decls[out(1)];
            d.resize(b->len / 8);
            memcpy(d.data(), b->data, d.size() * 8);
            pipelines.clear();
        }
        break;
    case 87:
        decl = arg(0);
        break;
    case 91:
    case 106:
        shader(out(1), b);
        break;
    case 92:
        vs = arg(0);
        break;
    case 94:
    case 109:
        if (b && arg(0) < 256 && b->len <= (256 - arg(0)) * 16) {
            auto dst = (r.slot == 94 ? vc : fc) + arg(0);
            if (memcmp(dst, b->data, b->len)) {
                memcpy(dst, b->data, b->len);
                constantsDirty[r.slot != 94] = true;
            }
        }
        break;
    case 100:
        if (!arg(0)) {
            vbo = arg(1);
            offset = arg(2);
            stride = arg(3);
        }
        break;
    case 104:
        ibo = arg(0);
        break;
    case 107:
        ps = arg(0);
        break;
    }
}
static std::atomic<uint64_t> renderedFrames;
uint64_t metalRenderedFrames() { return renderedFrames.load(std::memory_order_relaxed); }
void metalPresent() {
    if (drawBack && !drawable) {
        target = back;
        begin();
    }
    finishPass();
    if (drawable)
        [cmd presentDrawable:drawable];
    const bool visible = drawable != nil && draws != 0;
    [cmd addCompletedHandler:^(id<MTLCommandBuffer> c) {
      if (c.error)
          NSLog(@"GPU %@", c.error);
      else if (visible && c.status == MTLCommandBufferStatusCompleted)
          renderedFrames.fetch_add(1, std::memory_order_relaxed);
    }];
    [cmd commit];
    cmd = nil;
    page = nil;
    drawable = nil;
    clearC = clearD = true;
    static U frame;
    if (++frame % 300 == 60)
        fprintf(stderr, "Metal frame %u, %u draws, %zu textures, GPU %.1f MB\n", frame, draws,
                textures.size(), double(device.currentAllocatedSize) / (1024 * 1024));
    draws = 0;
}
