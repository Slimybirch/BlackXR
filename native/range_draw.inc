// The shooting range's objects (src/game/range_objects.cpp) drawn in the world, in each eye's own rendering, right after
// the world's first draw there: what the game draws later tests against their depth, and no rendering is ended for them.
// The see-through ones (bottles, panes) wait for the game's first blended draw past its solid world. One vertex buffer,
// one instanced draw a mesh. The wood, the paint tins and the concrete are the game's own (range_extra.h; the HD pack's when
// it's on); the light and the steel's grain are worked out in the shader.
// Included at the end of vulkan.cpp, inside namespace gpu.

namespace {

const char* const kRangeShader = R"(
struct PC {
    float4 r0, r1, r2, r3;  // the world to this eye's clip place
    float4 eye;             // the camera's place; w the night's dimming (1 none)
    float4 sun;             // toward the sky's light; w how much the sky lights by itself
    float4 rgb;             // the light's colour; w 1 with the wood's texture there
    //BOTH float4 l0, l1, l2, l3;
};
[[vk::push_constant]] ConstantBuffer<PC> pc;
Texture2D wood : register(t0);  // its grain up it (no [[vk::binding]]: vk_shader.cpp's shifts come on top of one)
Texture2D tin : register(t1);
Texture2D slab : register(t2);
Texture2D foot : register(t3);
SamplerState smp : register(s0);

struct VO {
    float4 pos : SV_Position;
    float3 wp : TEXCOORD0;
    float3 n : TEXCOORD1;
    float4 c : TEXCOORD2;
    float4 m : TEXCOORD3;
    float3 lp : TEXCOORD4;
    float4 extra : TEXCOORD5;
    float3 ln : TEXCOORD6;
    float2 uv : TEXCOORD7;
};

// p, n, c and m (gloss, metal, tint, grain) the mesh's; the rest the instance's: its rows, tint, extra (sun, seed, a mark's kind)
VO vs([[vk::location(0)]] float3 p : POSITION, [[vk::location(1)]] float4 n : NORMAL, [[vk::location(2)]] float4 c0 : COLOR0,
      [[vk::location(3)]] float4 m : COLOR1, [[vk::location(4)]] float4 i0 : TEXCOORD0, [[vk::location(5)]] float4 i1 : TEXCOORD1,
      [[vk::location(6)]] float4 i2 : TEXCOORD2, [[vk::location(7)]] float4 tint : TEXCOORD3, [[vk::location(8)]] float4 extra : TEXCOORD4, [[vk::location(9)]] float2 uv : TEXCOORD5/*VIEW*/) {
    VO o;
    float4 q = float4(p, 1);
    float3 w = float3(dot(i0, q), dot(i1, q), dot(i2, q));
    o.wp = w;
    o.n = float3(dot(i0.xyz, n.xyz), dot(i1.xyz, n.xyz), dot(i2.xyz, n.xyz));
    o.c = float4(c0.rgb * lerp(float3(1, 1, 1), tint.rgb, m.z), c0.a * tint.a);
    o.m = m;
    o.lp = p;
    o.ln = n.xyz;
    o.extra = extra;
    o.uv = uv;
    float4 c = float4(w, 1);
    o.pos = float4(dot(pc.r0, c), dot(pc.r1, c), dot(pc.r2, c), dot(pc.r3, c));
    //BOTH if (view_id) o.pos = float4(dot(pc.l0, c), dot(pc.l1, c), dot(pc.l2, c), dot(pc.l3, c));
    return o;
}

float Hash(float3 p) {
    p = frac(p * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return frac((p.x + p.y) * p.z);
}
float Noise(float3 p) {
    float3 i = floor(p), f = frac(p);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(lerp(Hash(i), Hash(i + float3(1, 0, 0)), f.x), lerp(Hash(i + float3(0, 1, 0)), Hash(i + float3(1, 1, 0)), f.x), f.y),
                lerp(lerp(Hash(i + float3(0, 0, 1)), Hash(i + float3(1, 0, 1)), f.x), lerp(Hash(i + float3(0, 1, 1)), Hash(i + float3(1, 1, 1)), f.x), f.y), f.z);
}

float3 Lit(float3 wp, float2 mat, float lit, float3 albedo, float3 n, out float shine) {
    float3 v = normalize(pc.eye.xyz - wp);
    if (dot(n, v) < 0) n = -n;
    float ndl = saturate(dot(n, pc.sun.xyz)) * lit;
    float3 h = normalize(pc.sun.xyz + v);
    float gloss = mat.x, metal = mat.y;
    float s = pow(saturate(dot(n, h)), exp2(2 + 8 * gloss)) * lit * (0.15 + gloss);
    float fresnel = pow(1 - saturate(dot(n, v)), 4);
    float up = n.y * 0.5 + 0.5;
    float3 sky = lerp(float3(0.62, 0.58, 0.54), float3(1.0, 1.02, 1.06), up) * pc.sun.w;
    shine = saturate(s + fresnel * gloss * 0.6);
    return albedo * (sky + pc.rgb.rgb * ndl) + (s * pc.rgb.rgb + fresnel * gloss * 0.35 * sky) * lerp(float3(1, 1, 1), albedo * 1.6, metal);
}

// the solid ones: steel, tin, paper, wood
float4 ps(VO i) : SV_Target {
    float3 a = i.c.rgb;
    float2 mat = i.m.xy;
    const float3 dx = ddx(i.lp), dy = ddy(i.lp);
    const float2 ux = ddx(i.uv), uy = ddy(i.uv);
    if (i.c.a < 0.4) {
        // the game's own mesh: its texture as it lays it (the colour's alpha says which; range_props.cpp)
        if (i.c.a > 0.2) a *= tin.SampleGrad(smp, i.uv, ux, uy).rgb;
        else a *= (i.c.a > 0.11 ? slab.SampleGrad(smp, i.uv, ux, uy) : foot.SampleGrad(smp, i.uv, ux, uy)).rgb * float3(0.50, 0.49, 0.42) *
                 (0.45 + 0.55 * saturate(i.lp.y * 0.36 + 1.35));  // (as dark to the ground as the ends the level lights)
    } else if (i.c.a < 0.9) {
        // a board (tools/range_models.py wood): the texture along its grain, on each face
        const float3 g = mat.y < 0.25 ? float3(1, 0, 0) : mat.y < 0.75 ? float3(0, 1, 0) : float3(0, 0, 1), n = step(0.5, abs(i.ln));
        const bool end = dot(n, g) > 0.5;
        const float3 u = end ? g.yzx : g, v = end ? g.zxy : 1 - g - n;
        const float2 at = i.m.w * float2(7.3, 3.7);
        mat.y = 0;
        if (pc.rgb.w < 0.5) a *= float3(0.40, 0.35, 0.285);
        else a *= wood.SampleGrad(smp, float2(dot(i.lp, v), dot(i.lp, u)) * 1.4 + at, float2(dot(dx, v), dot(dx, u)) * 1.4, float2(dot(dy, v), dot(dy, u)) * 1.4).rgb;
    } else if (i.m.w > 0.01) {
        // rolled steel's blotches, stretched up and down: one noise, its square the browner patches; none past
        // 12 m, where it's finer than a pixel (three noises on a bench underfoot cost the scene a sixth more)
        const float near_ = saturate(1.5 - distance(pc.eye.xyz, i.wp) * 0.125);
        if (near_ > 0) {
            const float g = Noise((i.lp + i.extra.y) * float3(34, 11, 34));
            a *= 1 + (g - 0.5) * 0.5 * i.m.w * near_;
            a = lerp(a, a * float3(1.10, 0.96, 0.84), g * g * i.m.w * near_ * (i.m.y > 0.5 ? 0.6 : 1));
        }
    }
    float shine;
    return float4(Lit(i.wp, mat, i.extra.x, a, normalize(i.n), shine) * pc.eye.w, 1);
}

// a bullet's mark on it: 1 the lead's splash, bright and ragged with a dark middle; 2 a hole in tin, 3 in wood, 4 concrete chipped
float4 psmark(VO i) : SV_Target {
    float2 q = i.lp.xy;
    float r = length(q), a = atan2(q.y, q.x);
    float3 seed = float3(i.extra.y * 3.1, 0, 0);
    float3 c;
    float o;
    if (i.extra.z > 3.5) {
        const float ray = Noise(seed + float3(cos(a) * 3.2, sin(a) * 3.2, 1.7)), edge = 0.45 + 0.55 * ray;
        o = 1 - smoothstep(edge * 0.8, edge, r);
        c = lerp(float3(0.05, 0.048, 0.042), float3(0.62, 0.60, 0.54), smoothstep(0.16, 0.34, r));
    } else if (i.extra.z > 2.5) {
        o = 1 - smoothstep(0.62, 0.95, r);
        c = lerp(float3(0.015, 0.012, 0.01), float3(0.36, 0.26, 0.17), smoothstep(0.5, 0.75, r));
    } else if (i.extra.z > 1.5) {
        o = 1 - smoothstep(0.72, 0.95, r);
        c = lerp(float3(0.02, 0.02, 0.02), float3(0.55, 0.55, 0.57), smoothstep(0.62, 0.72, r));
    } else {
        float ray = Noise(seed + float3(cos(a) * 3.2, sin(a) * 3.2, 1.7)) * 0.65 + Noise(seed + float3(cos(a) * 9, sin(a) * 9, 4)) * 0.35;
        float edge = 0.30 + 0.70 * ray;
        o = (1 - smoothstep(edge * 0.55, edge, r)) * 0.92;
        c = lerp(float3(0.30, 0.30, 0.31), float3(0.74, 0.74, 0.76), smoothstep(0.05, 0.26, r));
    }
    float shine;
    return float4(Lit(i.wp, float2(0.3, 0.5), i.extra.x, c, normalize(i.n), shine) * pc.eye.w, o);
}

// glass: what's behind it tinted, the sky and the light on it
float4 psglass(VO i) : SV_Target {
    float shine;
    float3 c = Lit(i.wp, i.m.xy, i.extra.x, i.c.rgb * 0.55, normalize(i.n), shine);
    return float4(c * pc.eye.w, saturate(i.c.a + shine * 0.7));
}
)";

}  // namespace

struct VulkanBackend::RangeGpu {
    Buffer vb, ib;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipes[8][3] = {};  // by the picture's samples (1, 2, 4, 8), then the same for both eyes' one pass: solid, marks, glass
    VkPipeline* pipe = pipes[0];
    uint32_t samples = 1;
    bool both = false;
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    bool ok = false, failed = false;
    Tex tex[range::kPictures];          // the game's (range::GetPicture)
    bool there[range::kPictures] = {};
    range::Instance inst[range::kMaxInstances];  // this frame's, the same for every eye
    uint8_t mesh[range::kMaxInstances];
    int count = 0;
    uint64_t taken = ~0ull;             // the present they were taken for
    struct Eye {
        uint64_t frame = ~0ull;         // the solid ones drawn in it
        bool glass = false;             // the glass still to draw
        const Target* rt = nullptr;     // where
        const Target* ds = nullptr;
        Alloc at{};
        uint32_t gen = 0;
        float pc[44];  // (the last 16 the right eye's matrix, in both's one pass)
    } eye[3];
};

namespace {
int RangeGroup(uint8_t m) {
    using namespace range_models;
    if (m == kSplash) return 1;
    if (m == kBottle || (m >= kBottleShard0 && m < kBottleShard0 + kBottleShards) || m == kPane ||
        (m >= kPaneShard0 && m < kPaneShard0 + kPaneShards)) return 2;
    return 0;
}
}  // namespace

bool VulkanBackend::RangeLoad(VkFormat color, uint32_t samples, bool both) {
    RangeGpu& r = *range_;
    namespace mdl = range_models;
    if (!r.vb.buf) {
        // ours, then the disc's
        const range::Extra& x = range::Extras();
        const size_t xv = x.verts.size() * sizeof(mdl::Vertex), xi = x.idx.size() * sizeof(uint16_t);
        if (!CreateBuffer(r.vb, sizeof(mdl::kVerts) + xv, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true) || !r.vb.mem.map ||
            !CreateBuffer(r.ib, sizeof(mdl::kIndices) + xi, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true) || !r.ib.mem.map) return false;
        std::memcpy(r.vb.mem.map, mdl::kVerts, sizeof(mdl::kVerts));
        std::memcpy(r.ib.mem.map, mdl::kIndices, sizeof(mdl::kIndices));
        if (xv) std::memcpy(static_cast<uint8_t*>(static_cast<void*>(r.vb.mem.map)) + sizeof(mdl::kVerts), x.verts.data(), xv);
        if (xi) std::memcpy(static_cast<uint8_t*>(static_cast<void*>(r.ib.mem.map)) + sizeof(mdl::kIndices), x.idx.data(), xi);
        VkPushConstantRange pr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, both_ok_ ? uint32_t(sizeof(RangeGpu::Eye::pc)) : 112u};
        VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        plc.setLayoutCount = 1, plc.pSetLayouts = &set_layout_;  // (the game's draws': the wood and the others its textures)
        plc.pushConstantRangeCount = 1, plc.pPushConstantRanges = &pr;
        if (vkCreatePipelineLayout(dev_, &plc, nullptr, &r.layout) != VK_SUCCESS) return false;
    }
    r.samples = samples, r.both = both;
    r.pipe = r.pipes[(samples >= 8 ? 3 : samples >= 4 ? 2 : samples >= 2 ? 1 : 0) + (both ? 4 : 0)];
    if (r.ok && r.fmt == color && r.pipe[0] && r.pipe[1] && r.pipe[2]) return true;  // (the scope's view and the eyes' in turn)
    std::string two = kRangeShader;
    for (const char* mark : {"//BOTH ", "/*VIEW*/"})
        for (size_t p; both && (p = two.find(mark)) != std::string::npos;) two.replace(p, std::strlen(mark), mark[1] == '*' ? ", uint view_id : SV_ViewID" : "");
    static const char* const kPs[3] = {"ps", "psmark", "psglass"};
    uint64_t h = 0;
    VkShaderModule vs = Module(both ? two : kRangeShader, "vs", vkshader::Stage::Vertex, h);
    for (int g = 0; g < 3; g++) {
        if (r.pipe[g] && r.fmt == color) continue;  // (MSAA switched back to what it was)
        VkShaderModule fs = Module(both ? two : kRangeShader, kPs[g], vkshader::Stage::Pixel, h);
        if (!vs || !fs) return LOGR("range: its shaders didn't compile (vs %d, %s %d)", vs != 0, kPs[g], fs != 0), false;
        VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT, st[0].module = vs, st[0].pName = "main";  // (vkshader names every entry main)
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT, st[1].module = fs, st[1].pName = "main";
        VkVertexInputBindingDescription vb[2] = {{0, sizeof(mdl::Vertex), VK_VERTEX_INPUT_RATE_VERTEX},
                                                 {1, sizeof(range::Instance), VK_VERTEX_INPUT_RATE_INSTANCE}};
        VkVertexInputAttributeDescription va[10] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 0, VK_FORMAT_R8G8B8A8_SNORM, 12}, {2, 0, VK_FORMAT_R8G8B8A8_UNORM, 16},
            {3, 0, VK_FORMAT_R8G8B8A8_UNORM, 20}, {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0}, {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16},
            {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32}, {7, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 48}, {8, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 64},
            {9, 0, VK_FORMAT_R32G32_SFLOAT, 24}};
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount = 2, vi.pVertexBindingDescriptions = vb;
        vi.vertexAttributeDescriptionCount = 10, vi.pVertexAttributeDescriptions = va;
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.cullMode = VK_CULL_MODE_NONE, rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, rs.lineWidth = 1;
        // (a mark lies on its plate: nearer by a hair at any distance)
        if (g == 1) rs.depthBiasEnable = VK_TRUE, rs.depthBiasConstantFactor = -4, rs.depthBiasSlopeFactor = -1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VkSampleCountFlagBits(samples);
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = VK_TRUE, ds.depthWriteEnable = g == 0, ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        VkPipelineColorBlendAttachmentState ba{};
        ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;  // (the game's glow reads the alpha)
        ba.blendEnable = g != 0;
        ba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA, ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO, ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.colorBlendOp = ba.alphaBlendOp = VK_BLEND_OP_ADD;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1, cb.pAttachments = &ba;
        VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dy.dynamicStateCount = 2, dy.pDynamicStates = dyn;
        VkPipelineRenderingCreateInfoKHR ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
        ri.colorAttachmentCount = 1, ri.pColorAttachmentFormats = &color, ri.depthAttachmentFormat = depth_fmt_;
        ri.stencilAttachmentFormat = HasStencil(depth_fmt_) ? depth_fmt_ : VK_FORMAT_UNDEFINED;
        ri.viewMask = both ? 3 : 0;
        VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, dynamic_ ? &ri : nullptr};
        if (!dynamic_) pi.renderPass = Pass(color, depth_fmt_, false, samples);
        pi.stageCount = 2, pi.pStages = st, pi.pVertexInputState = &vi, pi.pInputAssemblyState = &ia, pi.pViewportState = &vp;
        pi.pRasterizationState = &rs, pi.pMultisampleState = &ms, pi.pDepthStencilState = &ds, pi.pColorBlendState = &cb;
        pi.pDynamicState = &dy, pi.layout = r.layout;
        if (fovea_ok_) pi.flags |= VK_PIPELINE_CREATE_RENDERING_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR;
        if (VkResult e = vkCreateGraphicsPipelines(dev_, cache_, 1, &pi, nullptr, &r.pipe[g]); e != VK_SUCCESS)
            return LOGR("range: pipeline %s failed (%d)", kPs[g], int(e)), false;
    }
    for (int i = 0; i < range::kPictures; i++) {
        range::Picture p;
        if (r.there[i] || !range::GetPicture(i, p)) continue;
        TextureDesc d;
        d.format = 0x0C, d.width = p.w, d.height = p.h, d.levels = p.levels;
        r.there[i] = CreateTexture(r.tex[i], d, Format(d.format), ~0ull);
        if (r.there[i]) UploadTexture(r.tex[i], d, Format(d.format), p.texels, nullptr);
        else LOGR("range: picture %d not made", i);
    }
    r.fmt = color;
    LOGR("range: its renderer ready: %zu meshes, %zu vertices, %zu triangles", std::size(mdl::kMeshes), std::size(mdl::kVerts), std::size(mdl::kIndices) / 3);
    return true;
}

// after a world draw of the lists (its matrices still at hand): the solid ones once an eye a frame, on the eye's own
// picture (not the game's shadow maps and small copies)
void VulkanBackend::RangeSolid(const float* eye_m, const float* eye_m2, const State& s, GuestExtent size, Target* rt, Target* ds) {
    if (!range::Drawing() || !rt || !ds || rt->w != ds->w || rt->h != ds->h || rt->gw != guest_w_) return;
    if (!range_) range_ = new RangeGpu();
    RangeGpu& r = *range_;
    RangeGpu::Eye& e = r.eye[std::clamp(eye_, 0, 2)];
    if (r.failed || e.frame == presents_) return;
    const uint32_t samples = RendSamples(&rt->img, &ds->img);
    if ((!r.ok || r.samples != samples || r.both != rt->img.both) && !(r.ok = RangeLoad(rt->img.fmt, samples, rt->img.both))) {
        r.failed = true;
        LOGR("range: not drawn");
        return;
    }
    if (r.fmt != rt->img.fmt) return;
    e.frame = presents_;
    e.glass = false;
    if (r.taken != presents_) r.taken = presents_, r.count = range::DrawList(r.inst, r.mesh, range::kMaxInstances);
    if (!r.count) return;
    const VkDeviceSize bytes = VkDeviceSize(r.count) * sizeof(range::Instance);
    e.at = Upload(bytes, 16);
    if (!e.at.cpu) return;
    std::memcpy(e.at.cpu, r.inst, size_t(bytes));
    e.gen = upload_gen_;
    // the world -> the view -> this eye's clip place, as LightKeep has it
    const float* V = s.transforms[kTsView].data();
    const auto& v = s.viewport;
    float pc[16], vpc[16], vc[16], m[16];
    Transpose(s.transforms[kTsProjection].data(), pc);
    const float vpm[16] = {float(v.w) / size.w, 0, 0, 0, 0, float(v.h) / size.h, 0, 0, 0, 0, v.max_z - v.min_z, 0,
                           (2.0f * v.x + v.w) / size.w - 1, 1 - (2.0f * v.y + v.h) / size.h, v.min_z, 1};
    Transpose(vpm, vpc);
    Transpose(V, vc);
    Mul4(vpc, pc, m);
    if (rt->img.both) {
        float m2[16];
        Mul4(eye_m2, m, m2);
        Mul4(m2, vc, m2);
        std::memcpy(e.pc + 28, m2, 64);
    }
    Mul4(eye_m, m, m);
    Mul4(m, vc, m);
    std::memcpy(e.pc, m, 64);
    for (int i = 0; i < 3; i++) e.pc[16 + i] = -(V[12] * V[i * 4] + V[13] * V[i * 4 + 1] + V[14] * V[i * 4 + 2]);
    const float night = ::game::OnslaughtNight();
    e.pc[19] = night > 0 ? night : 1.0f;
    float rgb[3], shade;
    ::game::SkyLight(e.pc + 20, rgb, shade);
    e.pc[23] = 0.42f;  // (the streets' own shade in the simulator's pictures: 0.62 stood out)
    for (int i = 0; i < 3; i++) e.pc[24 + i] = rgb[i] * 1.3f;
    e.pc[27] = r.there[0] ? 1.0f : 0.0f;
    e.rt = rt, e.ds = ds;
    for (int i = 0; i < r.count; i++) e.glass |= RangeGroup(r.mesh[i]) == 2;
    RangeEmit(0);
}

// the glass, before the draw about to be made in the same picture
void VulkanBackend::RangeGlass(Target* rt, Target* ds) {
    if (!range_) return;
    RangeGpu::Eye& e = range_->eye[std::clamp(eye_, 0, 2)];
    if (!e.glass || e.frame != presents_ || rt != e.rt || ds != e.ds) return;
    e.glass = false;
    if (e.gen != upload_gen_) return;  // (the upload ring started over: one frame without it)
    RangeEmit(2);
}

void VulkanBackend::RangeEmit(int group) {
    RangeGpu& r = *range_;
    RangeGpu::Eye& e = r.eye[std::clamp(eye_, 0, 2)];
    VkImageView views[4] = {};
    for (int k = 0; group == 0 && k < 4; k++) {
        const int i = k == 1 && range::BoxShown() ? 4 : k;  // (onslaught's box: its crates' picture where the tins' is)
        if (!r.there[i]) continue;
        const Image* hd = r.tex[i].hash && hd::On() ? HdFor(r.tex[i].hash) : nullptr;
        views[k] = hd ? hd->view : r.tex[i].img.view;
    }
    VkSamplerCreateInfo sd{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sd.minFilter = sd.magFilter = VK_FILTER_LINEAR, sd.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR, sd.maxLod = VK_LOD_CLAMP_NONE;
    sd.addressModeU = sd.addressModeV = sd.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT, sd.maxAnisotropy = 1;
    if (const uint32_t an = app::Get().aniso; an > 1 && feats_.samplerAnisotropy)
        sd.anisotropyEnable = VK_TRUE, sd.maxAnisotropy = std::min(float(an), props_.limits.maxSamplerAnisotropy);
    const VkSampler one = Sampler(sd), samplers[4] = {one, one, one, one};
    const VkDescriptorSet set = Set(views, samplers);
    if (!set) return;
    BeginRender(const_cast<Image*>(&e.rt->img), const_cast<Image*>(&e.ds->img));  // (the same: nothing ends)
    // (the glass may come after the world's rendering, whose samples were its own)
    if (const uint32_t n = RendSamples(&e.rt->img, &e.ds->img); n != r.samples && !(r.ok = RangeLoad(r.fmt, n, r.both))) return;
    SetViewport(0, 0, float(e.rt->w), float(e.rt->h));
    SetScissor(0, 0, int32_t(e.rt->w), int32_t(e.rt->h));
    const VkBuffer b[2] = {r.vb.buf, e.at.buf};
    const VkDeviceSize o[2] = {0, e.at.off};
    vkCmdBindVertexBuffers(Cb(), 0, 2, b, o);
    vkCmdBindIndexBuffer(Cb(), r.ib.buf, 0, VK_INDEX_TYPE_UINT16);
    for (int g = group; g <= (group == 0 ? 1 : 2); g++) {
        bool bound = false;
        for (int i = 0, n; i < r.count; i += n) {
            for (n = 1; i + n < r.count && r.mesh[i + n] == r.mesh[i];) n++;
            if (RangeGroup(r.mesh[i]) != g) continue;
            if (!bound) {
                bound = true;
                vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, r.pipe[g]);
                const uint32_t none[2] = {};
                vkCmdBindDescriptorSets(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, r.layout, 0, 1, &set, 2, none);
                vkCmdPushConstants(Cb(), r.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, r.both ? sizeof(e.pc) : 112, e.pc);
            }
            constexpr int own = range_models::kStaticMeshes;
            const bool ours = r.mesh[i] < own;
            const auto& mesh = ours ? range_models::kMeshes[r.mesh[i]] : range::Extras().mesh[r.mesh[i] - own];
            vkCmdDrawIndexed(Cb(), mesh.count, uint32_t(n), mesh.first + (ours ? 0 : uint32_t(std::size(range_models::kIndices))),
                             ours ? 0 : int32_t(std::size(range_models::kVerts)), uint32_t(i));
            range_draws_++;
        }
    }
}
