// Samanosuke SK2 effect pass (GS/DoDSamFx.h). Drawn where the Dante pass draws:
// against the world depth buffer, just before the HUD. Each range replays one
// source layer of the Oni3 Kuga tier-3 magic with that layer's PS2 blend.
void GSRendererHW::DrawSamEffects(GSTexture* target, GSTexture* depth, float scale, float ox, float oy)
{
    using namespace sam_fx;
    const auto frame = g_perfmon.GetFrame();
    if (m_samFxFrame == frame || !target) return;
    static Batch batch; // GS thread only
    {
        std::scoped_lock guard(lock);
        if (atlas.empty() || !incoming.triCount || std::chrono::steady_clock::now() - last > std::chrono::milliseconds(180)) return;
        if (!m_samFxTexture) {
            m_samFxTexture.reset(g_gs_device->CreateTexture(atlasWidth, atlasHeight, 1, GSTexture::Format::Color));
            m_samFxAtlasRevision = 0;
        }
        if (!m_samFxTexture) return;
        if (m_samFxAtlasRevision != atlasRevision) {
            if (!m_samFxTexture->Update(GSVector4i(0, 0, atlasWidth, atlasHeight), atlas.data(), atlasWidth * 4u)) {
                m_samFxTexture.reset(); return;
            }
            m_samFxAtlasRevision = atlasRevision;
        }
        std::memcpy(&batch, &incoming, sizeof batch);
    }
    m_samFxFrame = frame;
    // DOD_SAM_FX_SAVE=<dir>: save the target before/after for a few busy frames (diagnosis).
    static const char* saveDir = std::getenv("DOD_SAM_FX_SAVE");
    static unsigned saved = 0;
    std::string savePath;
    if (saveDir && *saveDir && saved < 8 && batch.triCount > 150 && (batch.sourceFrame % 7) == 0) {
        savePath = std::string(saveDir) + "/samfx_" + std::to_string(batch.sourceFrame);
        target->Save(savePath + "_before.png"); ++saved;
    }
    const GSVector4i area = target->GetRect();
    const float W = float(area.z) / scale, H = float(area.w) / scale;
    const float dispH = std::min(H, W * 0.7f);   // 640x448 class frame inside the target
    struct P {float x, y, z, u, v, r, g, b, a;};
    static thread_local std::vector<GSVertex> verts;
    static thread_local std::vector<u16> idx;
    GSTexture* copy = nullptr;
    auto lerp = [](const P& a, const P& b, float t) {
        return P{a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.z + t * (b.z - a.z), a.u + t * (b.u - a.u), a.v + t * (b.v - a.v),
                 a.r + t * (b.r - a.r), a.g + t * (b.g - a.g), a.b + t * (b.b - a.b), a.a + t * (b.a - a.a)};
    };
    unsigned drawnTris = 0;
    auto submit = [&](GSTexture* rt, GSTexture* ds, GSTexture* tex, const Range& range) {
        if (idx.empty()) return;
        drawnTris += unsigned(idx.size() / 3);
        auto& draw = BeginHLEHardwareDraw(rt, ds, scale, tex, tex == m_samFxTexture.get() ? 1.f : scale, GSVector4i(0, 0, 1, 1));
        draw.verts = verts.data(); draw.indices = idx.data(); draw.nverts = u32(verts.size()); draw.nindices = u32(idx.size());
        draw.cb_vs.max_depth = 0xffffffffu;
        if (ds && !(range.flags & NoDepth)) {draw.depth.ztst = ZTST_GEQUAL; draw.depth.zwe = 0;}
        draw.ps.tfx = tex ? TFX_MODULATE : TFX_NONE; draw.ps.no_color1 = 1; draw.sampler.biln = 1;
        draw.colormask.wrgba = 7;
        switch (range.blend) {
        case Add:
            draw.blend = GSHWDrawConfig::BlendState(true, GSDevice::SRC_ALPHA, GSDevice::CONST_ONE, GSDevice::OP_ADD,
                GSDevice::CONST_ZERO, GSDevice::CONST_ONE, false, 0);
            break;
        case Bright:   // Cd*As+Cd: the vertex/atlas RGB carries As
            draw.blend = GSHWDrawConfig::BlendState(true, GSDevice::DST_COLOR, GSDevice::CONST_ONE, GSDevice::OP_ADD,
                GSDevice::CONST_ZERO, GSDevice::CONST_ONE, false, 0);
            break;
        case Mask:     // write As into the copy's alpha only
            draw.blend = GSHWDrawConfig::BlendState();
            draw.colormask.wrgba = 8;
            break;
        default:
            draw.blend = GSHWDrawConfig::BlendState(true, GSDevice::SRC_ALPHA, GSDevice::INV_SRC_ALPHA, GSDevice::OP_ADD,
                GSDevice::CONST_ZERO, GSDevice::CONST_ONE, false, 0);
            break;
        }
        EndHLEHardwareDraw();
    };
    for (unsigned ri = 0; ri < batch.rangeCount; ri++) {
        const Range& range = batch.ranges[ri];
        if (range.first > batch.triCount || range.count > batch.triCount - range.first || range.blend > Mask) continue;
        const bool toCopy = (range.flags & ToCopy) != 0, refract = (range.flags & Refract) != 0;
        if ((toCopy || refract) && !copy) {
            copy = g_gs_device->CreateRenderTarget(target->GetWidth(), target->GetHeight(), target->GetFormat(), false);
            if (!copy) continue;
            g_gs_device->CopyRect(target, copy, target->GetRect(), 0, 0);
            // The copy's alpha starts empty; mask ranges write it.
            verts.assign(4, GSVertex{}); idx = {0, 1, 2, 1, 3, 2};
            const u16 X0 = 0, Y0 = 0, X1 = u16(std::clamp(W * 16.f, 0.f, 65535.f)), Y1 = u16(std::clamp(H * 16.f, 0.f, 65535.f));
            verts[0].XYZ.X = X0; verts[0].XYZ.Y = Y0; verts[1].XYZ.X = X1; verts[1].XYZ.Y = Y0;
            verts[2].XYZ.X = X0; verts[2].XYZ.Y = Y1; verts[3].XYZ.X = X1; verts[3].XYZ.Y = Y1;
            for (auto& v : verts) {v.RGBAQ.Q = 1.f;}
            Range clear{0, 0, Mask, NoDepth, 0, 0};
            submit(copy, nullptr, nullptr, clear);
        }
        verts.clear(); idx.clear();
        const bool screen = (range.flags & Screen) != 0;
        for (unsigned t = 0; t < range.count; t++) {
            const Vertex* tv = &batch.v[(range.first + t) * 3u];
            std::array<P, 12> poly{}, clipped{};
            bool finite = true;
            for (int i = 0; i < 3; i++) {
                const Vertex& s = tv[i];
                float x = s.x, y = s.y;
                if (screen) {x = ox + s.x * W; y = oy + s.y * H;}
                poly[i] = P{x, y, s.z, s.u, s.v, float(s.r), float(s.g), float(s.b), float(s.a)};
                finite = finite && std::isfinite(x) && std::isfinite(y) && std::isfinite(s.z) && std::isfinite(s.u) && std::isfinite(s.v);
            }
            if (!finite) continue;
            int n = 3;
            for (int edge = 0; edge < 4 && n > 0; edge++) {
                auto dist = [&](const P& v) {
                    switch (edge) {
                    case 0: return v.x - ox; case 1: return v.y - oy;
                    case 2: return ox + W - v.x; default: return oy + H - v.y;
                    }
                };
                int count = 0; P a = poly[n - 1]; float da = dist(a);
                for (int i = 0; i < n; i++) {
                    const P& b = poly[i]; const float db = dist(b);
                    if ((da >= 0) != (db >= 0)) clipped[count++] = lerp(a, b, da / (da - db));
                    if (db >= 0) clipped[count++] = b;
                    a = b; da = db;
                }
                n = count; poly = clipped;
            }
            if (n < 3 || verts.size() + n > 60000) continue;
            const u16 base = u16(verts.size());
            for (int i = 1; i + 1 < n; i++) {idx.push_back(base); idx.push_back(u16(base + i)); idx.push_back(u16(base + i + 1));}
            for (int i = 0; i < n; i++) {
                const P& a = poly[i]; GSVertex v{};
                v.XYZ.X = u16(std::clamp((a.x - ox) * 16.f, 0.f, 65535.f)); v.XYZ.Y = u16(std::clamp((a.y - oy) * 16.f, 0.f, 65535.f));
                v.XYZ.Z = u32(std::clamp(a.z, 0.f, 16777215.f));
                if (refract) {
                    const float su = std::clamp((a.x - ox) + a.u * W, 0.f, W - 0.5f), sv = std::clamp((a.y - oy) + a.v * dispH, 0.f, H - 0.5f);
                    v.U = u16(su * 16.f); v.V = u16(sv * 16.f);
                } else {
                    v.U = u16(std::clamp(a.u, 0.f, float(atlasWidth) - .01f) * 16.f); v.V = u16(std::clamp(a.v, 0.f, float(atlasHeight) - .01f) * 16.f);
                }
                v.RGBAQ.R = u8(std::clamp(a.r, 0.f, 255.f)); v.RGBAQ.G = u8(std::clamp(a.g, 0.f, 255.f));
                v.RGBAQ.B = u8(std::clamp(a.b, 0.f, 255.f)); v.RGBAQ.A = u8(std::clamp(a.a, 0.f, 255.f)); v.RGBAQ.Q = 1.f;
                verts.push_back(v);
            }
        }
        if (toCopy) submit(copy, nullptr, m_samFxTexture.get(), range);
        else if (refract) submit(target, depth, copy, range);
        else submit(target, (range.flags & NoDepth) ? nullptr : depth, m_samFxTexture.get(), range);
    }
    if (copy) g_gs_device->Recycle(copy);
    if (!savePath.empty()) target->Save(savePath + "_after.png");
    static const bool trace = std::getenv("DOD_SAM_FX_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "[sam-fx] guest=%u tris=%u ranges=%u copy=%d drawn=%u ox=%.1f oy=%.1f W=%.1f H=%.1f scale=%.2f\n",
        batch.sourceFrame, batch.triCount, batch.rangeCount, copy != nullptr, drawnTris, ox, oy, W, H, scale);
}
