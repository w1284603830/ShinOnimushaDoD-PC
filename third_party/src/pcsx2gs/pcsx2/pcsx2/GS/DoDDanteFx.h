#pragma once
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

// GS-space coordinates (before subtracting XYOFFSET), native GS depth and texel UV.
namespace dante_fx {
struct Vertex {float x,y,z,u,v;};
struct Quad {Vertex v[4]; float red,green,blue; float alpha=1.f; uint32_t blend=0;};
// blend: 0 legacy additive, 1 source alpha, 2 source-alpha additive.
inline constexpr unsigned maxQuads=768, atlasWidth=256, atlasHeight=512;
struct Batch {uint32_t sourceFrame=0, count=0; Quad quads[maxQuads]{};};
static_assert(sizeof(Vertex)==20u && sizeof(Quad)==100u && sizeof(Batch)==8u+maxQuads*100u);
inline constexpr size_t pixels=size_t(atlasWidth)*atlasHeight*4u;
inline std::mutex lock;
inline Batch incoming{};
inline std::array<uint8_t,pixels> atlas{};
inline std::atomic<bool> pending{false};
inline bool uploaded=false;
inline uint32_t atlasRevision=0;
inline std::atomic<bool> late{false};
inline unsigned waveAge=~0u;
inline std::string resolvedCapture;
inline bool captureDone[3]{};
inline uint32_t captureShot=~0u;
inline std::chrono::steady_clock::time_point last{};
// Preserve v3/v4 callers: their compact batch and 128-square atlas are
// translated to the v5 storage without changing their UVs or additive blend.
struct LegacyQuad {Vertex v[4];float red,green,blue;};
struct LegacyBatch {uint32_t sourceFrame,count;LegacyQuad quads[12];};
static_assert(sizeof(LegacyQuad)==92u && sizeof(LegacyBatch)==1112u);
inline void publish(const void* raw,unsigned size,const void* tex,unsigned bytes,unsigned age=~0u,bool isLate=false){
    if(!raw || (size!=sizeof(Batch) && size!=sizeof(LegacyBatch)))return;
    std::scoped_lock guard(lock);
    if(tex && (bytes==pixels || bytes==128u*128u*4u)){
        if(bytes==pixels)std::memcpy(atlas.data(),tex,pixels);
        else {atlas.fill(0);for(unsigned y=0;y<128;y++)std::memcpy(atlas.data()+y*atlasWidth*4u,static_cast<const uint8_t*>(tex)+y*512u,512u);}
        uploaded=true;++atlasRevision;
    }
    if(size==sizeof(Batch))std::memcpy(&incoming,raw,sizeof incoming);
    else {
        LegacyBatch src;std::memcpy(&src,raw,sizeof src);incoming={};
        incoming.sourceFrame=src.sourceFrame;incoming.count=src.count<=12?src.count:0;
        for(unsigned i=0;i<incoming.count;i++){
            auto& q=incoming.quads[i];const auto& old=src.quads[i];
            std::memcpy(q.v,old.v,sizeof q.v);q.red=old.red;q.green=old.green;q.blue=old.blue;
        }
    }
    if(incoming.count>maxQuads)incoming.count=0;
    waveAge=age;late.store(isLate,std::memory_order_relaxed);
    last=std::chrono::steady_clock::now();
    pending.store(uploaded && incoming.count!=0,std::memory_order_release);
}
}
