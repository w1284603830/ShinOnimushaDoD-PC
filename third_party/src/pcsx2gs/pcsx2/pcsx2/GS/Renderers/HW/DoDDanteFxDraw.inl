// Draw against the original world depth buffer, before the HUD. Coordinates come
// from the guest camera and weapon matrices, and are independent of window size.
void GSRendererHW::EndDanteScene(GSTextureCache::Target* rt,const char* event){
    const bool danteDue=dante_fx::late.load(std::memory_order_relaxed)&&dante_fx::pending.load(std::memory_order_acquire)&&m_danteFxFrame!=g_perfmon.GetFrame();
    const bool samDue=sam_fx::pending.load(std::memory_order_acquire)&&m_samFxFrame!=g_perfmon.GetFrame();
    if((!danteDue&&!samDue)||!rt||!rt->m_texture)return;
    for(const auto& t:m_danteTargets) {
        if(t.color!=rt->m_TEX0.TBP0 || g_perfmon.GetFrame()-t.frame>2)continue;
        auto* ds=g_texture_cache->GetTargetWithSharedBits(t.zbuf,t.zformat);
        if(ds && ds->m_TEX0.TBP0==t.zbuf && ds->m_texture && ds->GetScale()==rt->GetScale() &&
            ds->m_texture->GetSize()==rt->m_texture->GetSize())
            {if(danteDue)DrawDanteEffects(rt->m_texture,ds->m_texture,rt->GetScale(),t.ox,t.oy,event);
             if(samDue)DrawSamEffects(rt->m_texture,ds->m_texture,rt->GetScale(),t.ox,t.oy);}
        break;
    }
}
void GSRendererHW::DrawDanteEffects(GSTexture* target, GSTexture* depth, float scale,float ox,float oy,const char* event)
{
    using namespace dante_fx;
    const auto frame = g_perfmon.GetFrame();
    if (m_danteFxFrame == frame) return;
    Batch batch;unsigned age=~0u;
    {
        std::scoped_lock guard(lock);
        if (!uploaded || !incoming.count || std::chrono::steady_clock::now() - last > std::chrono::milliseconds(180)) return;
        if (!m_danteFxTexture) {
            m_danteFxTexture.reset(g_gs_device->CreateTexture(atlasWidth,atlasHeight,1,GSTexture::Format::Color));
            m_danteFxAtlasRevision=0;
        }
        if (!m_danteFxTexture) return;
        if (m_danteFxAtlasRevision!=atlasRevision) {
            if (!m_danteFxTexture->Update(GSVector4i(0,0,atlasWidth,atlasHeight),atlas.data(),atlasWidth*4u)) {
                m_danteFxTexture.reset(); return;
            }
            m_danteFxAtlasRevision=atlasRevision;
        }
        batch=incoming;age=waveAge;
    }

    const GSVector4i area=target->GetRect();
    // A clipped quad has at most eight vertices. Keep twelve as a bound and
    // preserve submission order when switching additive/alpha materials.
    // Reused by the GS thread; every submitted entry is assigned below.
    // Keep the larger effect batches off the render thread's call stack.
    static thread_local std::array<GSVertex,maxQuads*12u> vertices{};
    static thread_local std::array<u16,maxQuads*30u> indices{};
    struct DrawRange {unsigned first,count,blend;};
    static thread_local std::array<DrawRange,maxQuads> ranges{};unsigned rangeCount=0;
    unsigned nv=0, ni=0;
    for(unsigned j=0;j<batch.count;j++) {
        const Quad& q=batch.quads[j];
        if(!std::isfinite(q.red)||!std::isfinite(q.green)||!std::isfinite(q.blue)||!std::isfinite(q.alpha)||q.blend>2u)continue;
        bool finite=true;for(const auto& v:q.v)finite=finite && std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.u) && std::isfinite(v.v);
        if(!finite)continue;
        std::array<Vertex,12> poly{}, clipped{};
        std::copy(q.v,q.v+4,poly.begin()); int n=4;
        for(int edge=0;edge<4 && n>0;edge++) {
            auto distance=[&](const Vertex& v){
                switch(edge) {
                case 0:return v.x-ox; case 1:return v.y-oy;
                case 2:return ox+float(area.z)/scale-v.x;
                default:return oy+float(area.w)/scale-v.y;
                }
            };
            int count=0;Vertex a=poly[n-1];float da=distance(a);
            for(int i=0;i<n;i++) {
                const Vertex& b=poly[i];const float db=distance(b);
                if((da>=0)!=(db>=0)) {
                    const float t=da/(da-db);
                    clipped[count++]={a.x+t*(b.x-a.x),a.y+t*(b.y-a.y),a.z+t*(b.z-a.z),a.u+t*(b.u-a.u),a.v+t*(b.v-a.v)};
                }
                if(db>=0)clipped[count++]=b;
                a=b;da=db;
            }
            n=count;poly=clipped;
        }
        if(n<3)continue;
        const unsigned firstIndex=ni;
        for(int i=1;i+1<n;i++){indices[ni++]=u16(nv);indices[ni++]=u16(nv+i);indices[ni++]=u16(nv+i+1);}
        if(rangeCount && ranges[rangeCount-1].blend==q.blend)ranges[rangeCount-1].count+=ni-firstIndex;
        else ranges[rangeCount++]={firstIndex,ni-firstIndex,q.blend};
        auto channel=[](float value){return u8(std::clamp(value,0.f,1.f)*128.f);};
        const float opacity=std::clamp(q.alpha,0.f,1.f),tint=q.blend?1.f:opacity;
        for(int i=0;i<n;i++){
            const auto& a=poly[i];auto& v=vertices[nv++];
            v.XYZ.X=u16(std::clamp((a.x-ox)*16.f,0.f,65535.f));v.XYZ.Y=u16(std::clamp((a.y-oy)*16.f,0.f,65535.f));
            v.XYZ.Z=u32(std::clamp(a.z,0.f,16777215.f));
            v.U=u16(std::clamp(a.u,0.f,float(atlasWidth)-.01f)*16.f);v.V=u16(std::clamp(a.v,0.f,float(atlasHeight)-.01f)*16.f);
            v.RGBAQ.R=channel(q.red*tint);v.RGBAQ.G=channel(q.green*tint);v.RGBAQ.B=channel(q.blue*tint);v.RGBAQ.A=channel(opacity);v.RGBAQ.Q=1.f;
        }
    }
    if(!ni)return;
    std::string cap;
    const char* dir=std::getenv("DOD_R4_FX_CAPTURE_DIR");
    if(dir && *dir && age<35 && late.load(std::memory_order_relaxed)) {
        const uint32_t birth=batch.sourceFrame-age;
        if(captureShot!=birth){captureShot=birth;std::fill(std::begin(captureDone),std::end(captureDone),false);}
        const unsigned band=(age>=16)?2:(age>=7)?1:0;
        if(!captureDone[band]){
            captureDone[band]=true;cap=std::string(dir)+"/wave_"+std::to_string(birth)+"_"+std::to_string(age);
            target->Save(cap+"_before.png");
        }
    }
    for(unsigned i=0;i<rangeCount;i++){
        const auto& range=ranges[i];
        auto& draw=BeginHLEHardwareDraw(target,depth,scale,m_danteFxTexture.get(),1.f,GSVector4i(0,0,1,1));
        draw.verts=vertices.data();draw.indices=indices.data()+range.first;draw.nverts=nv;draw.nindices=range.count;
        draw.cb_vs.max_depth=0xffffffffu;draw.depth.ztst=ZTST_GEQUAL;draw.depth.zwe=0;
        draw.ps.tfx=TFX_MODULATE;draw.colormask.wrgba=7;draw.ps.no_color1=1;draw.sampler.biln=1;
        // 0 retains the legacy atlas's pre-scaled additive RGB. Source PS2
        // ALPHA=0x44 is standard alpha (1), 0x48 is source-alpha additive (2).
        // The latter must include texture alpha, not only the effect opacity.
        draw.blend=GSHWDrawConfig::BlendState(true,range.blend?GSDevice::SRC_ALPHA:GSDevice::CONST_ONE,
            range.blend==1u?GSDevice::INV_SRC_ALPHA:GSDevice::CONST_ONE,GSDevice::OP_ADD,GSDevice::CONST_ZERO,GSDevice::CONST_ONE,false,0);
        EndHLEHardwareDraw();
    }
    if(!cap.empty()){
        target->Save(cap+"_after.png");
        resolvedCapture=cap+"_screen.png";
        std::fprintf(stderr,"[dante-r4-screen] guest=%u age=%u event=%s ox=%.2f oy=%.2f verts=%u\n",batch.sourceFrame,age,event,ox,oy,nv);
    }
    m_danteFxFrame=frame;
    static const bool trace=std::getenv("DOD_R3_TRACE")!=nullptr;
    if(trace)std::fprintf(stderr,"[dante-fx] guest=%u quads=%u verts=%u depth=yes\n",batch.sourceFrame,batch.count,nv);
}
