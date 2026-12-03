// Apply charge lighting to the original Rebellion draw. The diffuse texture,
// indices, depth, alpha and underlying GS draw remain those of the game.
namespace {
bool shadeRebellion(const GSLocalMemory& mem,const GIFRegTEX0& t,GSHWDrawConfig& draw,
                    bool fst,uint64_t state,std::vector<GSVertex>& scratch,int ox,int oy) {
    if (t.PSM!=PSMT8 || t.TW!=7 || t.TH!=6 || t.TFX!=TFX_MODULATE || !draw.verts || !draw.nverts)
        return false;
    // Index signature from the plugin's 128x64 unmodified Rebellion image.
    // These queries read indices, independent of the active CLUT and HD replacement.
    constexpr uint8_t sample[][3]={{17,4,157},{64,8,224},{100,10,202},{112,56,79},{33,23,67},{72,44,14},
        {13,61,0},{45,45,0},{95,11,194},{83,26,83},{9,21,14},{6,46,39}};
    for(const auto& s:sample)
        if(mem.ReadPixel8(s[0],s[1],t.TBP0,t.TBW)!=s[2])return false;
    const bool perPixel = (state & 256u) != 0;
    if(!perPixel)scratch.assign(draw.verts,draw.verts+draw.nverts);
    const float power=float(state & 255u)/255.f;
    unsigned changed=0;
    int x0=65535,y0=65535,x1=0,y1=0;
    for(unsigned i=0;i<draw.nverts;++i){
        const GSVertex& v=draw.verts[i];
        if(!fst && (!std::isfinite(v.RGBAQ.Q) || v.RGBAQ.Q==0.f))continue;
        const float y=fst?float(v.V)/16.f:(v.ST.T/v.RGBAQ.Q)*64.f;
        // Blade faces use texel rows 1..15. Skull, grip and guard start at 17.
        if(!(y>=-.1f && y<16.1f))continue;
        const float ridge=std::clamp(1.f-std::abs(y-8.f)/7.f,0.f,1.f);
        if(!perPixel){
        auto& c=scratch[i].RGBAQ;
        auto mix=[power](unsigned a,float b){return static_cast<u8>(std::clamp(float(a)+(b-float(a))*power,0.f,255.f)+.0f);};
        c.R=mix(c.R,224.f+25.f*ridge);
        c.G=mix(c.G,20.f+26.f*ridge);
        c.B=mix(c.B,15.f+15.f*ridge);
        }
        x0=std::min(x0,int(v.XYZ.X));y0=std::min(y0,int(v.XYZ.Y));
        x1=std::max(x1,int(v.XYZ.X));y1=std::max(y1,int(v.XYZ.Y));++changed;
    }
    if(!changed)return false;
    if(perPixel){
        draw.ps.rebellion_edge=1;
        if(draw.alpha_second_pass.enable)draw.alpha_second_pass.ps.rebellion_edge=1;
        draw.cb_ps.RebellionCharge=power;
        draw.cb_ps.RebellionTime=float(unsigned(state>>32)%240u)/60.f;
    }else draw.verts=scratch.data();
    draw.ps.tfx=TFX_MODULATE;
    if(draw.alpha_second_pass.enable)draw.alpha_second_pass.ps.tfx=TFX_MODULATE;
    static const bool trace=std::getenv("DOD_R12_FX_ANCHORS")!=nullptr;
    if(trace)std::fprintf(stderr,"[r12-native-blade] f=%u strength=%u vertices=%u/%u rect=%.1f,%.1f,%.1f,%.1f\n",
        unsigned(state>>32),unsigned(state&255u),changed,draw.nverts,(x0-ox)/16.f,(y0-oy)/16.f,(x1-ox)/16.f,(y1-oy)/16.f);
    return true;
}
}
