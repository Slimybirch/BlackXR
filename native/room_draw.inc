// The interrogation room drawn into the eyes while the game shows its menus, films or loading (native/room.h; the
// design in UPDATE_ROOM.md). Its meshes and textures are the prototype's (out/room, exported and packed by
// tools/pack_room.py into assets_room, embedded by tools/embed_room.py): our own geometry and art, no game data.
// A small forward renderer of its own: one pipeline layout (set 0 the eye's frame and the materials, set 1 a texture),
// push constants the eye's view-projection, the mesh's transform, its material; the lamp, the duct's light, the door's
// glow and the light over it, the TV's light while a film plays, a sky/ground ambient, fog and filmic tone mapping.
// Included at the end of vulkan.cpp (zlib is included there alone).
// (room.h and game/room_assets.h are included at the top of vulkan.cpp: this file sits inside namespace gpu)

namespace {

// a png as the packer wrote it (8-bit RGBA, not interlaced) into BGRA rows
bool RoomPng(const unsigned char* p, size_t n, std::vector<uint8_t>& out, uint32_t& w, uint32_t& h) {
    if (n < 33 || std::memcmp(p, "\x89PNG\r\n\x1a\n", 8)) return false;
    auto be = [](const unsigned char* q) { return uint32_t(q[0]) << 24 | uint32_t(q[1]) << 16 | uint32_t(q[2]) << 8 | q[3]; };
    std::vector<uint8_t> z;
    size_t at = 8;
    uint8_t depth = 0, type = 0, interlace = 0;
    w = h = 0;
    while (at + 12 <= n) {
        uint32_t len = be(p + at);
        const unsigned char* tag = p + at + 4;
        const unsigned char* d = p + at + 8;
        if (at + 12 + len > n) return false;
        if (!std::memcmp(tag, "IHDR", 4)) w = be(d), h = be(d + 4), depth = d[8], type = d[9], interlace = d[12];
        else if (!std::memcmp(tag, "IDAT", 4)) z.insert(z.end(), d, d + len);
        else if (!std::memcmp(tag, "IEND", 4)) break;
        at += 12 + len;
    }
    if (!w || !h || depth != 8 || type != 6 || interlace) return false;
    const size_t stride = size_t(w) * 4;
    std::vector<uint8_t> raw((stride + 1) * h);
    uLongf got = uLongf(raw.size());
    if (uncompress(raw.data(), &got, z.data(), uLong(z.size())) != Z_OK || got != raw.size()) return false;
    out.assign(stride * h, 0);
    std::vector<uint8_t> prev(stride, 0);
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t f = raw[y * (stride + 1)];
        uint8_t* row = &raw[y * (stride + 1) + 1];
        for (size_t x = 0; x < stride; x++) {
            const int a = x >= 4 ? row[x - 4] : 0, b = prev[x], c = x >= 4 ? prev[x - 4] : 0;
            int v = row[x];
            if (f == 1) v += a;
            else if (f == 2) v += b;
            else if (f == 3) v += (a + b) / 2;
            else if (f == 4) {
                const int pp = a + b - c, pa = std::abs(pp - a), pb = std::abs(pp - b), pc = std::abs(pp - c);
                v += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
            }
            row[x] = uint8_t(v);
        }
        std::memcpy(prev.data(), row, stride);
        for (uint32_t x = 0; x < w; x++) {  // RGBA to BGRA
            uint8_t* o = &out[y * stride + x * 4];
            o[0] = row[x * 4 + 2], o[1] = row[x * 4 + 1], o[2] = row[x * 4], o[3] = row[x * 4 + 3];
        }
    }
    return true;
}

const room_assets::File* RoomFile(const char* name) {
    for (const auto& f : room_assets::kFiles)
        if (!std::strcmp(f.name, name)) return &f;
    return nullptr;
}

const char* const kRoomShader = R"(
struct Frame {
    float4 cam;                        // room space; w: 1 output linear (an srgb image), 0 encode
    float4 lamp_pos, lamp_dir, lamp_col;  // w: cos outer, cos inner, intensity
    float4 duct_pos, duct_dir, duct_col;
    float4 door_pos, door_dir, door_col;
    float4 over_pos, over_dir, over_col;
    float4 tv_pos, tv_dir, tv_col;
    float4 sky, ground;                // rgb, w intensity
    float4 fog;                        // rgb, w density
    float4 ember;                      // rgb the ember's colour
    float4 stills;                     // x: the stills taken (a bit a slot)
};
[[vk::binding(0, 0)]] cbuffer FrameCB { Frame F; };
struct Material { float4 colour; float4 params; float4 rect; };  // params: roughness, metalness, flags, still; rect: its place
[[vk::binding(1, 0)]] cbuffer MaterialCB { Material M[256]; };
[[vk::binding(2, 0)]] Texture2D Stills;       // 4x4 slots of 256x192, the films' stills
[[vk::binding(3, 0)]] Texture2D<float> Shadow;  // the lamp's: each texel the nearest's depth under it
[[vk::binding(0, 1)]] Texture2D Tex;
[[vk::binding(1, 1)]] SamplerState Smp;
struct PC { float4 r0, r1, r2, r3; float4 m0, m1, m2; uint mat; uint pad; };
[[vk::push_constant]] ConstantBuffer<PC> pc;  // (a plain "PC pc" lands in $Global, a uniform at binding 4)

struct VO {
    float4 pos : SV_Position;
    float3 wp : TEXCOORD0;
    float3 n : TEXCOORD1;
    float2 uv : TEXCOORD2;
};

VO vs([[vk::location(0)]] float3 p : POSITION, [[vk::location(1)]] float3 n : NORMAL, [[vk::location(2)]] float2 uv : TEXCOORD0) {
    VO o;
    float4 q = float4(p, 1);
    float3 w = float3(dot(pc.m0, q), dot(pc.m1, q), dot(pc.m2, q));
    o.wp = w;
    o.n = float3(dot(pc.m0.xyz, n), dot(pc.m1.xyz, n), dot(pc.m2.xyz, n));
    o.uv = uv;
    float4 c = float4(w, 1);
    o.pos = float4(dot(pc.r0, c), dot(pc.r1, c), dot(pc.r2, c), dot(pc.r3, c));
    return o;
}

float3 Spot(float3 p, float3 n, float3 v, float rough, float4 lpos, float4 ldir, float4 lcol, float3 albedo, float spec) {
    float3 d = lpos.xyz - p;
    float dist2 = max(dot(d, d), 1e-4);
    float3 l = d * rsqrt(dist2);
    float cone = smoothstep(lpos.w, ldir.w, dot(-l, ldir.xyz));
    float ndl = max(dot(n, l), 0.0);
    float3 h = normalize(l + v);
    float shine = exp2(10.0 * (1.0 - rough) + 1.0);
    float s = spec * pow(max(dot(n, h), 0.0), shine) * (shine + 8.0) / 25.0;
    return lcol.rgb * lcol.w * cone * ndl / dist2 * (albedo + s);
}

// the lamp's shadow: its map seen straight down from the bulb (90 degrees), 3x3 taps
float LampShadow(float3 p, float ndl) {
#ifdef NO_SHADOW
    return 1.0;
#else
    float3 d = p - F.lamp_pos.xyz;
    float depth = -d.y;
    if (depth < 0.1) return 1.0;
    float2 uv = d.xz / depth * 0.5 + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0)) return 1.0;
    int2 c = int2(uv * 1024.0);
    float bias = 0.012 + 0.03 * (1.0 - ndl), lit = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
            lit += depth <= Shadow.Load(int3(clamp(c + int2(x, y), 0, 1023), 0)) + bias ? 1.0 : 0.0;
    return lit / 9.0;
#endif
}

float3 Aces(float3 x) {
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

float4 ps(VO i, bool front : SV_IsFrontFace) : SV_Target {
    Material m = M[pc.mat];
    uint flags = uint(m.params.z);
    float4 base = m.colour;
    if (flags & 16u) {
        float4 t = Tex.Sample(Smp, i.uv);
        base.rgb *= pow(t.rgb, 2.2);
        base.a *= t.a;
    }
#ifndef NO_STILLS
    if ((flags & 8u) && m.params.w >= 0.0) {
        // a print's or a dossier's picture: a still from the game's films once one's been taken for its slot
        uint s = uint(m.params.w);
        float2 l = (i.uv - m.rect.xy) / m.rect.zw;
        if (all(l >= 0.0) && all(l <= 1.0) && ((uint(F.stills.x) >> s) & 1u)) {
            float2 c = (float2(s % 4u, s / 4u) + clamp(l, 0.01, 0.99)) / 4.0;
            base.rgb = m.colour.rgb * pow(Stills.SampleLevel(Smp, c, 0).rgb, 2.2) * 0.9;
        }
    }
#endif
    float3 c;
    if (flags & 32u) {
        c = F.ember.rgb;                      // the cigarette's ember
    } else if (flags & 1u) {
        c = base.rgb;                         // unlit: the bulb, the window's glow, lights
    } else {
        float3 n = normalize(i.n);
        if (!front) n = -n;
        float3 v = normalize(F.cam.xyz - i.wp);
        float rough = m.params.x, metal = m.params.y;
        float3 albedo = base.rgb * (1.0 - metal * 0.6);
        float spec = lerp(0.04, 0.9, metal) + ((flags & 2u) ? 0.8 : 0.0);
        c = albedo * lerp(F.ground.rgb, F.sky.rgb, n.y * 0.5 + 0.5) * F.sky.w;
        c += Spot(i.wp, n, v, rough, F.lamp_pos, F.lamp_dir, F.lamp_col, albedo, spec) *
             LampShadow(i.wp, max(dot(n, normalize(F.lamp_pos.xyz - i.wp)), 0.0));
        c += Spot(i.wp, n, v, rough, F.duct_pos, F.duct_dir, F.duct_col, albedo, spec);
        c += Spot(i.wp, n, v, rough, F.door_pos, F.door_dir, F.door_col, albedo, spec);
        c += Spot(i.wp, n, v, rough, F.over_pos, F.over_dir, F.over_col, albedo, spec);
        c += Spot(i.wp, n, v, rough, F.tv_pos, F.tv_dir, F.tv_col, albedo, spec);
    }
    float dist = length(F.cam.xyz - i.wp);
    float f = exp(-(F.fog.w * dist) * (F.fog.w * dist));
    c = lerp(F.fog.rgb, c, f);
    c = Aces(c * 0.9);
    if (F.cam.w < 0.5) c = pow(c, 1.0 / 2.2);
    return float4(c, base.a);
}

// the lamp's shadow map: the depth under the bulb
float4 psd(VO i) : SV_Target {
    return float4(F.lamp_pos.y - i.wp.y, 0, 0, 1);
}
)";

}  // namespace

struct VulkanBackend::RoomGpu {
    struct Mesh {
        uint8_t part = 0, flags = 0;
        int16_t tex = -1, still = -1;
        float opacity = 1, colour[3] = {1, 1, 1}, rough = 1, metal = 0, rect[4] = {};
        room::Mat4 pivot;
        uint32_t first = 0, count = 0;
    };
    std::vector<Mesh> meshes;
    Buffer vb, ubo;
    std::vector<Image> tex;  // the textures, then a white one (index tex.size() - 1), then the arrow
    VkDescriptorSetLayout l0 = VK_NULL_HANDLE, l1 = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet frame[2] = {};
    std::vector<VkDescriptorSet> sets;
    VkPipeline opaque = VK_NULL_HANDLE, blend = VK_NULL_HANDLE;
    VkFormat pipe_fmt = VK_FORMAT_UNDEFINED;
    Image depth;
    bool ok = false, failed = false;
    VkDeviceSize frame_size = 0, mat_off = 0;
    int white = -1, arrow = -1, puff = -1;
    // the films' stills (4x4 slots, kept on disk), the lamp's shadow map, the smoke's square
    Image stills, shadow, shadow_depth;
    VkPipeline shadow_pipe = VK_NULL_HANDLE;
    int variant = 0;   // RoomPipelines: the shader's variant the driver took (1 no shadow, 2 no stills, 3 neither)
    std::string src;
    Buffer readback, sq;
    uint32_t mask = 0, next = 0;
    uint64_t save_at = 0;
    float ember[3] = {0, 0.8f, 0};
    std::chrono::steady_clock::time_point last;
};

namespace {
constexpr uint32_t kStillW = 256, kStillH = 192, kStillsW = kStillW * 4, kStillsH = kStillH * 4, kShadowSize = 1024;
constexpr int kStillSlots = 14, kPuffs = 12, kPuffMat = 240;
constexpr uint32_t kMatFloats = 12;
std::filesystem::path StillsFile() { return app::ExeDir() / "room_stills.bin"; }
}  // namespace

bool VulkanBackend::RoomLoad() {
    RoomGpu& r = *room_;
    // the meshes: inflate, then the records (tools/pack_room.py)
    const room_assets::File* mf = RoomFile("meshes.z");
    if (!mf) return false;
    std::vector<uint8_t> raw(48u << 20);
    uLongf got = uLongf(raw.size());
    if (uncompress(raw.data(), &got, mf->data, uLong(mf->size)) != Z_OK) return false;
    raw.resize(got);
    if (raw.size() < 8 || std::memcmp(raw.data(), "BXRM", 4)) return false;
    uint32_t count;
    std::memcpy(&count, &raw[4], 4);
    size_t at = 8;
    std::vector<float> verts;
    for (uint32_t i = 0; i < count; i++) {
        if (at + 116 > raw.size()) return false;
        RoomGpu::Mesh m;
        const uint8_t* p = &raw[at];
        m.part = p[0], m.flags = p[1];
        std::memcpy(&m.tex, p + 2, 2), std::memcpy(&m.still, p + 4, 2);
        std::memcpy(&m.opacity, p + 8, 4), std::memcpy(m.colour, p + 12, 12);
        std::memcpy(&m.rough, p + 24, 4), std::memcpy(&m.metal, p + 28, 4), std::memcpy(m.rect, p + 32, 16);
        std::memcpy(m.pivot.m, p + 48, 64);
        uint32_t n;
        std::memcpy(&n, p + 112, 4);
        at += 116;
        if (at + size_t(n) * 32 > raw.size()) return false;
        m.first = uint32_t(verts.size() / 8), m.count = n;
        const float* f = reinterpret_cast<const float*>(&raw[at]);
        verts.insert(verts.end(), f, f + size_t(n) * 8);
        at += size_t(n) * 32;
        r.meshes.push_back(m);
    }
    // the ember's place: the middle of its mesh in the room
    for (const RoomGpu::Mesh& m : r.meshes) {
        if (m.part != 4 || !m.count) continue;
        float c[3] = {};
        for (uint32_t v = 0; v < m.count; v++)
            for (int k = 0; k < 3; k++) c[k] += verts[(m.first + v) * 8 + k] / float(m.count);
        for (int k = 0; k < 3; k++) r.ember[k] = m.pivot.m[k] * c[0] + m.pivot.m[4 + k] * c[1] + m.pivot.m[8 + k] * c[2] + m.pivot.m[12 + k];
        break;
    }
    if (!CreateBuffer(r.vb, verts.size() * 4, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true) || !r.vb.mem.map) return false;
    std::memcpy(r.vb.mem.map, verts.data(), verts.size() * 4);
    // the textures, a white one for the untextured, the folder's down arrow
    for (int i = 0;; i++) {
        char name[16];
        std::snprintf(name, sizeof name, "tex%02d.png", i);
        const room_assets::File* tf = RoomFile(name);
        if (!tf) break;
        std::vector<uint8_t> px;
        uint32_t w, h;
        r.tex.emplace_back();
        if (!RoomPng(tf->data, tf->size, px, w, h) || !PixelImage(r.tex.back(), px, w * 4, w, h)) {
            LOGR("room: %s unreadable", name);
            return false;
        }
    }
    {
        std::vector<uint8_t> px(4 * 4, 255);
        r.tex.emplace_back();
        if (!PixelImage(r.tex.back(), px, 16, 4, 4)) return false;
        r.white = int(r.tex.size()) - 1;
        const uint32_t n = 64;
        std::vector<uint8_t> ar(n * n * 4, 0);
        for (uint32_t y = 0; y < n; y++)
            for (uint32_t x = 0; x < n; x++) {
                float dx = x + 0.5f - n / 2.0f, dy = y + 0.5f - n / 2.0f, d = std::sqrt(dx * dx + dy * dy);
                uint8_t* o = &ar[(y * n + x) * 4];
                bool tri = dy > -7 && dy < 9 && std::fabs(dx) < (9 - dy) * 0.9f;
                if (d < 30) o[0] = o[1] = o[2] = 22, o[3] = 220;
                if (d >= 26 && d < 30) o[0] = 200, o[1] = 220, o[2] = 230, o[3] = 255;
                if (d < 26 && tri) o[0] = 200, o[1] = 220, o[2] = 230, o[3] = 255;
            }
        r.tex.emplace_back();
        if (!PixelImage(r.tex.back(), ar, n * 4, n, n)) return false;
        r.arrow = int(r.tex.size()) - 1;
        // the smoke's puff: a soft round cloud, a little uneven
        std::vector<uint8_t> pf(n * n * 4, 255);
        for (uint32_t y = 0; y < n; y++)
            for (uint32_t x = 0; x < n; x++) {
                float dx = (x + 0.5f) / n * 2 - 1, dy = (y + 0.5f) / n * 2 - 1, d2 = dx * dx + dy * dy;
                float wob = 0.8f + 0.2f * std::sin(dx * 7.3f + dy * 3.1f) * std::sin(dy * 5.7f - dx * 2.3f);
                pf[(y * n + x) * 4 + 3] = uint8_t(std::clamp(std::exp(-d2 * 3.5f) * wob * (d2 < 1 ? 1.0f : 0.0f), 0.0f, 1.0f) * 255);
            }
        r.tex.emplace_back();
        if (!PixelImage(r.tex.back(), pf, n * 4, n, n)) return false;
        r.puff = int(r.tex.size()) - 1;
    }
    // the stills (from the last runs, if any), the lamp's shadow map and its depth, the stills' copy to save
    if (!CreateImage(r.stills, kBgra, kStillsW, kStillsH, 1, 1, 1,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                         VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_VIEW_TYPE_2D) ||
        !CreateImage(r.shadow, VK_FORMAT_R32_SFLOAT, kShadowSize, kShadowSize, 1, 1, 1,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_VIEW_TYPE_2D) ||
        !CreateImage(r.shadow_depth, depth_fmt_, kShadowSize, kShadowSize, 1, 1, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                     VK_IMAGE_VIEW_TYPE_2D) ||
        !CreateBuffer(r.readback, VkDeviceSize(kStillsW) * kStillsH * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true) || !r.readback.mem.map)
        return false;
    {
        const size_t bytes = size_t(kStillsW) * kStillsH * 4;
        std::ifstream f(StillsFile(), std::ios::binary);
        uint32_t head[3] = {};
        std::vector<uint8_t> px(bytes);
        if (f.read(reinterpret_cast<char*>(head), 12) && head[0] == 0x53525842u && f.read(reinterpret_cast<char*>(px.data()), bytes)) {
            Alloc a = Upload(bytes, 16);
            if (a.cpu) {
                std::memcpy(a.cpu, px.data(), bytes);
                Transition(r.stills, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                VkBufferImageCopy c{a.off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {kStillsW, kStillsH, 1}};
                vkCmdCopyBufferToImage(Cb(), a.buf, r.stills.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
                r.mask = head[1] & ((1u << kStillSlots) - 1), r.next = head[2] % kStillSlots;
                int taken = 0;
                for (int k = 0; k < kStillSlots; k++) taken += (r.mask >> k) & 1;
                LOGR("room: the papers' stills from last time (%d)", taken);
            }
        }
        Transition(r.stills, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Transition(r.shadow, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    // descriptors: set 0 the frame (per eye) and the materials, set 1 a texture and the sampler
    VkDescriptorSetLayoutBinding b0[4] = {{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
                                          {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
                                          {2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
                                          {3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT}};
    VkDescriptorSetLayoutBinding b1[2] = {{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
                                          {1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT}};
    VkDescriptorSetLayoutCreateInfo lc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    lc.bindingCount = 4, lc.pBindings = b0;
    if (vkCreateDescriptorSetLayout(dev_, &lc, nullptr, &r.l0) != VK_SUCCESS) return false;
    lc.bindingCount = 2, lc.pBindings = b1;
    if (vkCreateDescriptorSetLayout(dev_, &lc, nullptr, &r.l1) != VK_SUCCESS) return false;
    VkPushConstantRange pr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 120};
    VkDescriptorSetLayout ls[2] = {r.l0, r.l1};
    VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plc.setLayoutCount = 2, plc.pSetLayouts = ls, plc.pushConstantRangeCount = 1, plc.pPushConstantRanges = &pr;
    if (vkCreatePipelineLayout(dev_, &plc, nullptr, &r.layout) != VK_SUCCESS) return false;
    const uint32_t ntex = uint32_t(r.tex.size());
    VkDescriptorPoolSize ps[3] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, ntex + 4},
                                  {VK_DESCRIPTOR_TYPE_SAMPLER, ntex}};
    VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pc.maxSets = 2 + ntex, pc.poolSizeCount = 3, pc.pPoolSizes = ps;
    if (vkCreateDescriptorPool(dev_, &pc, nullptr, &r.pool) != VK_SUCCESS) return false;
    // the uniform buffer: the two eyes' frames, then the materials (one a mesh, 256 at most)
    const VkDeviceSize align = std::max<VkDeviceSize>(256, props_.limits.minUniformBufferOffsetAlignment);
    r.frame_size = (sizeof(float) * 4 * 21 + align - 1) / align * align;
    r.mat_off = r.frame_size * 2;
    const VkDeviceSize mat_bytes = 256 * kMatFloats * 4;
    if (!CreateBuffer(r.ubo, r.mat_off + mat_bytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true) || !r.ubo.mem.map) return false;
    float* mats = reinterpret_cast<float*>(r.ubo.mem.map + r.mat_off);
    std::memset(mats, 0, mat_bytes);
    for (size_t i = 0; i < r.meshes.size() && i < kPuffMat; i++) {
        const RoomGpu::Mesh& m = r.meshes[i];
        float* o = mats + i * kMatFloats;
        uint32_t flags = (m.flags & 1) | (m.flags & 2) | (m.flags & 8) | (m.tex >= 0 ? 16u : 0u) | (m.part == 4 ? 32u : 0u);
        float op = m.flags & 2 ? 0.22f : m.opacity;
        o[0] = m.colour[0], o[1] = m.colour[1], o[2] = m.colour[2], o[3] = op;
        o[4] = m.rough, o[5] = m.metal, o[6] = float(flags), o[7] = m.still >= 0 && m.still < kStillSlots ? float(m.still) : -1.0f;
        o[8] = m.rect[0], o[9] = m.rect[1], o[10] = std::max(m.rect[2], 1e-4f), o[11] = std::max(m.rect[3], 1e-4f);
    }
    {  // the down arrow's material and the smoke's puffs: unlit, their textures (the puffs' alpha set each frame)
        float* o = mats + 255 * kMatFloats;
        o[0] = o[1] = o[2] = o[3] = 1, o[4] = 1, o[5] = 0, o[6] = float(1u | 16u), o[7] = -1;
        for (int i = 0; i < kPuffs; i++) {
            float* p = mats + (kPuffMat + i) * kMatFloats;
            p[0] = 0.42f, p[1] = 0.44f, p[2] = 0.47f, p[3] = 0, p[4] = 1, p[6] = float(1u | 16u), p[7] = -1;
        }
    }
    VkDescriptorSetLayout l0s[2] = {r.l0, r.l0};
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = r.pool, ai.descriptorSetCount = 2, ai.pSetLayouts = l0s;
    if (vkAllocateDescriptorSets(dev_, &ai, r.frame) != VK_SUCCESS) return false;
    for (int e = 0; e < 2; e++) {
        VkDescriptorBufferInfo fb{r.ubo.buf, r.frame_size * e, r.frame_size}, mb{r.ubo.buf, r.mat_off, mat_bytes};
        VkDescriptorImageInfo si{VK_NULL_HANDLE, r.stills.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo hi{VK_NULL_HANDLE, r.shadow.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w[4] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
        w[0].dstSet = r.frame[e], w[0].dstBinding = 0, w[0].descriptorCount = 1, w[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, w[0].pBufferInfo = &fb;
        w[1] = w[0], w[1].dstBinding = 1, w[1].pBufferInfo = &mb;
        w[2] = w[0], w[2].dstBinding = 2, w[2].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, w[2].pBufferInfo = nullptr, w[2].pImageInfo = &si;
        w[3] = w[2], w[3].dstBinding = 3, w[3].pImageInfo = &hi;
        vkUpdateDescriptorSets(dev_, 4, w, 0, nullptr);
    }
    r.sets.resize(ntex);
    std::vector<VkDescriptorSetLayout> l1s(ntex, r.l1);
    ai.descriptorSetCount = ntex, ai.pSetLayouts = l1s.data();
    if (vkAllocateDescriptorSets(dev_, &ai, r.sets.data()) != VK_SUCCESS) return false;
    for (uint32_t i = 0; i < ntex; i++) {
        VkDescriptorImageInfo ii{VK_NULL_HANDLE, r.tex[i].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo si{linear_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
        w[0].dstSet = r.sets[i], w[0].dstBinding = 0, w[0].descriptorCount = 1, w[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, w[0].pImageInfo = &ii;
        w[1] = w[0], w[1].dstBinding = 1, w[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER, w[1].pImageInfo = &si;
        vkUpdateDescriptorSets(dev_, 2, w, 0, nullptr);
    }
    LOGR("room: %zu meshes (%zu vertices), %u textures", r.meshes.size(), verts.size() / 8, ntex);
    return true;
}

bool VulkanBackend::RoomPipelines(VkFormat color) {
    RoomGpu& r = *room_;
    if (r.opaque && r.pipe_fmt == color) return true;
    // (a driver that refuses the full shader: tried again without the lamp's shadow, then without the stills;
    // the room drawn plainer rather than not at all, and the log says which it took)
    static const char* const kVariants[] = {"", "#define NO_SHADOW\n", "#define NO_STILLS\n",
                                            "#define NO_SHADOW\n#define NO_STILLS\n"};
    for (int v = r.variant; v < 4; v++) {
        r.src = std::string(kVariants[v]) + kRoomShader;
        r.variant = v;
        if (RoomPipeline(color)) {
            if (v) LOGR("room: drawn with its shader's variant %d (%s)", v, v == 1 ? "no shadow" : v == 2 ? "no stills" : "neither");
            r.pipe_fmt = color;
            return true;
        }
        for (VkPipeline* p : {&r.opaque, &r.blend, &r.shadow_pipe})
            if (*p) vkDestroyPipeline(dev_, *p, nullptr), *p = VK_NULL_HANDLE;
    }
    return false;
}

bool VulkanBackend::RoomPipeline(VkFormat color) {
    RoomGpu& r = *room_;
    uint64_t hv = 0, hp = 0;
    VkShaderModule vs = Module(r.src, "vs", vkshader::Stage::Vertex, hv);
    VkShaderModule fs = Module(r.src, "ps", vkshader::Stage::Pixel, hp);
    if (!vs || !fs) return LOGR("room: its shaders (vs %d, ps %d) didn't compile", vs != 0, fs != 0), false;
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                             {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT, st[0].module = vs, st[0].pName = "vs";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT, st[1].module = fs, st[1].pName = "ps";
    VkVertexInputBindingDescription vb{0, 32, VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription va[3] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12},
                                               {2, 0, VK_FORMAT_R32G32_SFLOAT, 24}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 1, vi.pVertexBindingDescriptions = &vb;
    vi.vertexAttributeDescriptionCount = 3, vi.pVertexAttributeDescriptions = va;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.cullMode = VK_CULL_MODE_NONE, rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_TRUE, ds.depthWriteEnable = VK_TRUE, ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState ba{};
    ba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1, cb.pAttachments = &ba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 2, dy.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfoKHR ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
    ri.colorAttachmentCount = 1, ri.pColorAttachmentFormats = &color, ri.depthAttachmentFormat = depth_fmt_;
    ri.stencilAttachmentFormat = HasStencil(depth_fmt_) ? depth_fmt_ : VK_FORMAT_UNDEFINED;
    VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, dynamic_ ? &ri : nullptr};
    if (!dynamic_) pi.renderPass = Pass(color, depth_fmt_);
    pi.stageCount = 2, pi.pStages = st, pi.pVertexInputState = &vi, pi.pInputAssemblyState = &ia, pi.pViewportState = &vp;
    pi.pRasterizationState = &rs, pi.pMultisampleState = &ms, pi.pDepthStencilState = &ds, pi.pColorBlendState = &cb;
    pi.pDynamicState = &dy, pi.layout = r.layout;
    if (VkResult e = vkCreateGraphicsPipelines(dev_, cache_, 1, &pi, nullptr, &r.opaque); e != VK_SUCCESS)
        return LOGR("room: the opaque pipeline failed (%d, colour %d, depth %d, dynamic %d)", int(e), int(color), int(depth_fmt_), int(dynamic_)), false;
    // the see-through: glass, the papers' worn edges: blended over, no depth written
    ba.blendEnable = VK_TRUE;
    ba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA, ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.colorBlendOp = ba.alphaBlendOp = VK_BLEND_OP_ADD;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO, ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ds.depthWriteEnable = VK_FALSE;
    if (VkResult e = vkCreateGraphicsPipelines(dev_, cache_, 1, &pi, nullptr, &r.blend); e != VK_SUCCESS)
        return LOGR("room: the blend pipeline failed (%d)", int(e)), false;
    // the lamp's shadow map: the opaque's vertices, its depth out as a float
    if (!r.shadow_pipe) {
        uint64_t hd = 0;
        VkShaderModule ds_fs = Module(r.src, "psd", vkshader::Stage::Pixel, hd);
        if (!ds_fs) return LOGR("room: its shadow shader didn't compile"), false;
        st[1].module = ds_fs, st[1].pName = "psd";
        ba.blendEnable = VK_FALSE;
        ds.depthWriteEnable = VK_TRUE;
        const VkFormat sf = VK_FORMAT_R32_SFLOAT;
        ri.pColorAttachmentFormats = &sf;
        if (!dynamic_) pi.renderPass = Pass(sf, depth_fmt_);
        if (VkResult e = vkCreateGraphicsPipelines(dev_, cache_, 1, &pi, nullptr, &r.shadow_pipe); e != VK_SUCCESS)
            return LOGR("room: the shadow pipeline failed (%d)", int(e)), false;
    }
    return true;
}

// an eye's image: the room seen from that eye (index the swapchain image, eye 0 left 1 right)
bool VulkanBackend::DrawRoom(uint32_t index, int eye) {
    if (!room_) room_ = new RoomGpu();
    RoomGpu& r = *room_;
    if (r.failed) return false;
    if (!r.ok) {
        r.ok = RoomLoad();
        if (!r.ok) {
            r.failed = true;
            LOGR("room: couldn't load its meshes or textures: the plain theater screen instead");
            return false;
        }
    }
    const VkExtent2D ext = xr::ImageExtent(index);
    if (!RoomPipelines(swap_fmt_)) {
        r.failed = true;
        LOGR("room: its pipelines failed (the shader?): the plain theater screen instead");
        return false;
    }
    if (!r.depth || r.depth.w != ext.width || r.depth.h != ext.height) {
        if (r.depth) Retire(r.depth);
        if (!CreateImage(r.depth, depth_fmt_, ext.width, ext.height, 1, 1, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                         VK_IMAGE_VIEW_TYPE_2D)) {
            r.failed = true;
            return false;
        }
    }
    xr::EyeView ev;
    if (!xr::RenderEye(eye, ev)) return false;
    // the eye's view-projection, from the room's space: projection * view(local) * room-to-local
    const room::Mat4& to_local = room::ToLocal();
    const float* q = ev.quat;
    // the eye's rotation (local from eye), then the view: its inverse
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float R[9] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w),
                  2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w),
                  2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};  // columns
    room::Mat4 view = room::Identity();
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) view.m[j * 4 + i] = R[i * 3 + j];  // transposed
    for (int i = 0; i < 3; i++) view.m[12 + i] = -(view.m[i] * ev.pos[0] + view.m[4 + i] * ev.pos[1] + view.m[8 + i] * ev.pos[2]);
    // vulkan's clip space: y down, depth 0..1; the fov's tangents
    const float l = ev.tan[0], rt = ev.tan[1], u = ev.tan[2], d = ev.tan[3], n = 0.03f, fz = 40.0f;
    room::Mat4 proj{};
    proj.m[0] = 2 / (rt - l), proj.m[8] = (rt + l) / (rt - l);
    proj.m[5] = 2 / (d - u), proj.m[9] = (d + u) / (d - u);
    proj.m[10] = -fz / (fz - n), proj.m[14] = -fz * n / (fz - n);
    proj.m[11] = -1;
    const room::Mat4 vp = room::Mul(proj, room::Mul(view, to_local));
    // the frame's lights, in the room (the prototype's CONFIG)
    float cam_local[3] = {ev.pos[0], ev.pos[1], ev.pos[2]}, cam[3];
    {
        // local to room: the inverse of a rigid transform
        const float* m = to_local.m;
        float t[3] = {cam_local[0] - m[12], cam_local[1] - m[13], cam_local[2] - m[14]};
        for (int i = 0; i < 3; i++) cam[i] = m[i * 4] * t[0] + m[i * 4 + 1] * t[1] + m[i * 4 + 2] * t[2];
    }
    const float dim = room::Dim();
    float tvc[3];
    room::TvColour(tvc);
    const float ember = room::Ember();
    auto norm = [](float a, float b, float c, float* o) { float k = 1 / std::sqrt(a * a + b * b + c * c); o[0] = a * k, o[1] = b * k, o[2] = c * k; };
    float f[84] = {};
    auto put = [&](int slot, float a, float b, float c, float e) { f[slot * 4] = a, f[slot * 4 + 1] = b, f[slot * 4 + 2] = c, f[slot * 4 + 3] = e; };
    const bool srgb = swap_fmt_ == VK_FORMAT_R8G8B8A8_SRGB || swap_fmt_ == VK_FORMAT_B8G8R8A8_SRGB;
    put(0, cam[0], cam[1], cam[2], srgb ? 1.0f : 0.0f);
    // the lamp: warm, harsh, down on the table (angle 0.72, penumbra 0.35)
    put(1, 0, 2.23f, 0, std::cos(0.72f));
    put(2, 0, -1, 0, std::cos(0.72f * 0.65f));
    put(3, 1.0f, 0.76f, 0.48f, 2.6f * (1 - dim * 0.96f));
    // the duct's cold light past the fan
    put(4, 0, 4.5f, 0, std::cos(0.45f));
    put(5, 0, -1, 0, std::cos(0.45f * 0.4f));
    put(6, 0.74f, 0.83f, 0.9f, 0.55f * (1 - dim * 0.6f));
    // the orange glow beyond the door, through its window, into the room
    {
        float dir[3];
        norm(-0.1f, 0.2f - 1.68f, 2.5f, dir);
        put(7, 0.25f, 1.68f, -4.18f, std::cos(0.32f));
        put(8, dir[0], dir[1], dir[2], std::cos(0.32f * 0.2f));
        put(9, 1.0f, 0.54f, 0.16f, 3.2f);
        norm(0, 1.0f - 3.15f, -0.6f, dir);
        put(10, 0.25f, 3.15f, -3.18f, std::cos(0.5f));
        put(11, dir[0], dir[1], dir[2], std::cos(0.5f * 0.3f));
        put(12, 0.81f, 0.84f, 0.86f, 1.1f);
    }
    // the TV's picture light, toward the player, while a film plays
    {
        float dir[3];
        norm(-0.92f, 0.9f - 1.31f, 0.78f + 1.2f, dir);
        put(13, 0.92f, 1.31f, -1.1f, std::cos(1.1f));
        put(14, dir[0], dir[1], dir[2], std::cos(1.1f * 0.2f));
        put(15, tvc[0], tvc[1], tvc[2], 3.0f * dim);
    }
    put(16, 0.53f, 0.6f, 0.67f, 0.16f * (1 - dim * 0.7f));  // sky
    put(17, 0.13f, 0.11f, 0.09f, 0);                       // ground
    put(18, 0.027f, 0.031f, 0.039f, 0.085f);               // fog
    put(19, 1.0f, 0.3f + 0.12f * ember, 0.05f, 0);         // ember
    put(20, float(r.mask), 0, 0, 0);                       // the stills taken
    std::memcpy(r.ubo.mem.map + r.frame_size * eye, f, sizeof f);
    // the stills taken lately: to disk a few frames after their copy (room_stills.bin: magic, mask, next, BGRA)
    if (r.save_at && presents_ >= r.save_at) {
        r.save_at = 0;
        std::ofstream o(StillsFile(), std::ios::binary | std::ios::trunc);
        const uint32_t head[3] = {0x53525842u, r.mask, r.next};
        o.write(reinterpret_cast<const char*>(head), 12);
        o.write(reinterpret_cast<const char*>(r.readback.mem.map), std::streamsize(kStillsW) * kStillsH * 4);
        if (!o) LOGR("room: couldn't save the papers' stills");
    }
    struct Push {
        float vp[16];  // rows
        float m[12];   // rows of the 3x4
        uint32_t mat, pad;
    };
    auto push = [&](VkCommandBuffer c, const room::Mat4& proj_m, const room::Mat4& model, uint32_t mat) {
        Push p{};
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) p.vp[i * 4 + j] = proj_m.m[j * 4 + i];
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 4; j++) p.m[i * 4 + j] = model.m[j * 4 + i];
        p.mat = mat;
        vkCmdPushConstants(c, r.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof p, &p);
    };
    VkDeviceSize off = 0;
    EndRender("to the room");
    if (eye == 0) {
        // the lamp's shadow map: straight down from the bulb, 90 degrees; the lit, opaque meshes into it
        const float ly = 2.23f, sn = 0.1f, sf = 6.0f, A = sf / (sf - sn), B = -sf * sn / (sf - sn);
        room::Mat4 lvp{};  // rows: x, z, A*depth + B, depth (= ly - y)
        lvp.m[0] = 1;
        lvp.m[9] = 1;
        lvp.m[6] = -A, lvp.m[14] = A * ly + B;
        lvp.m[7] = -1, lvp.m[15] = ly;
        Transition(r.shadow, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        Transition(r.shadow_depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        VkCommandBuffer sc = Cb();
        VkClearValue sclear[2];
        sclear[0].color = {{100, 0, 0, 0}};
        sclear[1].depthStencil = {1, 0};
        const VkExtent2D sext{kShadowSize, kShadowSize};
        VkRenderingAttachmentInfoKHR sca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR};
        sca.imageView = r.shadow.attach ? r.shadow.attach : r.shadow.view, sca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        sca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, sca.storeOp = VK_ATTACHMENT_STORE_OP_STORE, sca.clearValue = sclear[0];
        VkRenderingAttachmentInfoKHR sda{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR};
        sda.imageView = r.shadow_depth.attach, sda.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        sda.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, sda.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, sda.clearValue = sclear[1];
        VkRenderingInfoKHR sri{VK_STRUCTURE_TYPE_RENDERING_INFO_KHR};
        sri.renderArea = {{0, 0}, sext}, sri.layerCount = 1, sri.colorAttachmentCount = 1, sri.pColorAttachments = &sca;
        sri.pDepthAttachment = &sda;
        if (HasStencil(depth_fmt_)) sri.pStencilAttachment = &sda;
        if (dynamic_) {
            begin_rendering_(sc, &sri);
        } else {
            VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            bi.renderPass = Pass(VK_FORMAT_R32_SFLOAT, depth_fmt_, true);
            bi.framebuffer = Framebuffer(VK_FORMAT_R32_SFLOAT, depth_fmt_, sca.imageView, r.shadow_depth.attach, kShadowSize, kShadowSize);
            bi.renderArea = sri.renderArea, bi.clearValueCount = 2, bi.pClearValues = sclear;
            vkCmdBeginRenderPass(sc, &bi, VK_SUBPASS_CONTENTS_INLINE);
        }
        VkViewport svp{0, 0, float(kShadowSize), float(kShadowSize), 0, 1};
        VkRect2D ssc{{0, 0}, sext};
        vkCmdSetViewport(sc, 0, 1, &svp);
        vkCmdSetScissor(sc, 0, 1, &ssc);
        vkCmdBindPipeline(sc, VK_PIPELINE_BIND_POINT_GRAPHICS, r.shadow_pipe);
        vkCmdBindVertexBuffers(sc, 0, 1, &r.vb.buf, &off);
        vkCmdBindDescriptorSets(sc, VK_PIPELINE_BIND_POINT_GRAPHICS, r.layout, 0, 1, &r.frame[0], 0, nullptr);
        vkCmdBindDescriptorSets(sc, VK_PIPELINE_BIND_POINT_GRAPHICS, r.layout, 1, 1, &r.sets[r.white], 0, nullptr);
        for (size_t i = 0; i < r.meshes.size() && i < kPuffMat; i++) {
            const RoomGpu::Mesh& m = r.meshes[i];
            if ((m.flags & 3) || m.opacity < 0.99f || m.part == 4) continue;  // the unlit, the glass, the ember
            push(sc, lvp, m.part ? room::PartMatrix(m.part, m.pivot) : room::Identity(), uint32_t(i));
            vkCmdDraw(sc, m.count, 1, m.first, 0);
        }
        if (dynamic_) end_rendering_(sc);
        else vkCmdEndRenderPass(sc);
        Transition(r.shadow, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    // the pass: the eye's image (cleared to the fog's colour) and the room's depth
    VkCommandBuffer cb = Cb();
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = swap_images_[index];
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &b);
    Transition(r.depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    VkClearValue clear[2];
    clear[0].color = {{0.008f, 0.009f, 0.011f, 1}};
    clear[1].depthStencil = {1, 0};
    VkRenderingAttachmentInfoKHR ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR};
    ca.imageView = swap_views_[index], ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE, ca.clearValue = clear[0];
    VkRenderingAttachmentInfoKHR da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR};
    da.imageView = r.depth.attach, da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, da.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, da.clearValue = clear[1];
    VkRenderingInfoKHR ri{VK_STRUCTURE_TYPE_RENDERING_INFO_KHR};
    ri.renderArea = {{0, 0}, ext}, ri.layerCount = 1, ri.colorAttachmentCount = 1, ri.pColorAttachments = &ca;
    ri.pDepthAttachment = &da;
    if (HasStencil(depth_fmt_)) ri.pStencilAttachment = &da;
    if (dynamic_) {
        begin_rendering_(cb, &ri);
    } else {
        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        bi.renderPass = Pass(swap_fmt_, depth_fmt_, true);
        bi.framebuffer = Framebuffer(swap_fmt_, depth_fmt_, swap_views_[index], r.depth.attach, ext.width, ext.height);
        bi.renderArea = ri.renderArea, bi.clearValueCount = 2, bi.pClearValues = clear;
        vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
    }
    VkViewport vpt{0, 0, float(ext.width), float(ext.height), 0, 1};
    VkRect2D sc{{0, 0}, ext};
    vkCmdSetViewport(cb, 0, 1, &vpt);
    vkCmdSetScissor(cb, 0, 1, &sc);
    vkCmdBindVertexBuffers(cb, 0, 1, &r.vb.buf, &off);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, r.layout, 0, 1, &r.frame[eye], 0, nullptr);
    for (int pass = 0; pass < 2; pass++) {
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pass ? r.blend : r.opaque);
        int bound = -2;
        for (size_t i = 0; i < r.meshes.size() && i < kPuffMat; i++) {
            const RoomGpu::Mesh& m = r.meshes[i];
            const bool see = (m.flags & 2) || m.opacity < 0.99f;
            if (see != (pass == 1)) continue;
            const int t = m.tex >= 0 && m.tex < r.white ? m.tex : r.white;
            if (t != bound) {
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, r.layout, 1, 1, &r.sets[t], 0, nullptr);
                bound = t;
            }
            push(cb, vp, m.part ? room::PartMatrix(m.part, m.pivot) : room::Identity(), uint32_t(i));
            vkCmdDraw(cb, m.count, 1, m.first, 0);
        }
        // the folder's down arrow (a quad of two triangles from the first mesh's... drawn as a textured square)
        room::Mat4 at;
        float size;
        if (pass == 1 && room::DownButton(at, size) && r.arrow >= 0) {
            // scale a unit square: the arrow's mesh is the first plane-like mesh? simpler: a dedicated 6-vertex square
            Buffer& sq = r.sq;
            if (!sq.buf) {
                const float v[48] = {-0.5f, -0.5f, 0, 0, 0, 1, 0, 1, 0.5f, -0.5f, 0, 0, 0, 1, 1, 1, 0.5f, 0.5f, 0, 0, 0, 1, 1, 0,
                                     -0.5f, -0.5f, 0, 0, 0, 1, 0, 1, 0.5f, 0.5f, 0, 0, 0, 1, 1, 0, -0.5f, 0.5f, 0, 0, 0, 1, 0, 0};
                if (CreateBuffer(sq, sizeof v, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true) && sq.mem.map) std::memcpy(sq.mem.map, v, sizeof v);
            }
            if (sq.buf && sq.mem.map) {
                room::Mat4 s = room::Identity();
                s.m[0] = s.m[5] = size;
                vkCmdBindVertexBuffers(cb, 0, 1, &sq.buf, &off);
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, r.layout, 1, 1, &r.sets[r.arrow], 0, nullptr);
                push(cb, vp, room::Mul(at, s), 255);
                vkCmdDraw(cb, 6, 1, 0, 0);
                vkCmdBindVertexBuffers(cb, 0, 1, &r.vb.buf, &off);
            }
        }
        // the cigarette's smoke: soft puffs rising and spreading from the ember, turned to the eye
        if (pass == 1 && r.sq.buf && r.puff >= 0 && r.meshes.size() <= size_t(kPuffMat)) {
            const float t = room::Time();
            float* mats = reinterpret_cast<float*>(r.ubo.mem.map + r.mat_off);
            vkCmdBindVertexBuffers(cb, 0, 1, &r.sq.buf, &off);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, r.layout, 1, 1, &r.sets[r.puff], 0, nullptr);
            for (int i = 0; i < kPuffs; i++) {
                float ph = t / 5.0f + float(i) / kPuffs;
                ph -= std::floor(ph);
                const float p[3] = {r.ember[0] + (0.03f + 0.04f * std::sin(t * 0.7f + i * 1.7f)) * ph,
                                    r.ember[1] + 0.01f + 0.55f * std::pow(ph, 0.8f),
                                    r.ember[2] + 0.03f * std::cos(t * 0.5f + i) * ph};
                const float size = 0.015f + 0.16f * ph;
                const float fade = std::min(1.0f, ph / 0.08f) * std::pow(1 - ph, 1.5f);
                mats[(kPuffMat + i) * kMatFloats + 3] = 0.16f * fade;
                const float yaw = std::atan2(cam[0] - p[0], cam[2] - p[2]), spin = t * 0.2f + i * 2.1f;
                room::Mat4 m = room::Identity();
                const float cy = std::cos(yaw), sy = std::sin(yaw), cs = std::cos(spin) * size, ss = std::sin(spin) * size;
                // turned to the eye (about y), spun in its own plane, sized
                m.m[0] = cy * cs, m.m[1] = ss, m.m[2] = -sy * cs;
                m.m[4] = -cy * ss, m.m[5] = cs, m.m[6] = sy * ss;
                m.m[8] = sy, m.m[9] = 0, m.m[10] = cy;
                m.m[12] = p[0], m.m[13] = p[1], m.m[14] = p[2];
                push(cb, vp, m, uint32_t(kPuffMat + i));
                vkCmdDraw(cb, 6, 1, 0, 0);
            }
            vkCmdBindVertexBuffers(cb, 0, 1, &r.vb.buf, &off);
        }
    }
    if (dynamic_) end_rendering_(cb);
    else vkCmdEndRenderPass(cb);
    return true;
}

// a still from the story film on the TV now (room::StillDue) into the next of the papers' slots, then copied out
// to be saved: the game's own frame, its middle (the films' black bars cut off)
void VulkanBackend::RoomCapture(Target* t) {
    if (!room_ || !room_->ok || !t || !t->img.image || !room::StillDue()) return;
    RoomGpu& r = *room_;
    int slot = -1;
    for (int k = 0; k < kStillSlots && slot < 0; k++)
        if (!((r.mask >> k) & 1)) slot = k;
    if (slot < 0) slot = int(r.next), r.next = (r.next + 1) % kStillSlots;
    const VkRect2D to{{int32_t((slot % 4) * kStillW), int32_t((slot / 4) * kStillH)}, {kStillW, kStillH}};
    const float uv[4] = {0.125f, 0.125f, 0.75f, 0.75f};
    if (Image* from = Flat(*t)) Blit(r.stills, to, *from, uv, {});
    EndRender("room still");
    r.mask |= 1u << slot;
    Transition(r.stills, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy c{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {kStillsW, kStillsH, 1}};
    vkCmdCopyImageToBuffer(Cb(), r.stills.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, r.readback.buf, 1, &c);
    Transition(r.stills, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    r.save_at = presents_ + 8;
    LOGR("room: a still from the film for the papers (slot %d)", slot);
}
