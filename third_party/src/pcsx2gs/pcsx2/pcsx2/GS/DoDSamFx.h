#pragma once
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

// Samanosuke (SK2) effect pass: triangles in GS space (before XYOFFSET) with native
// GS depth, atlas texel UV and per-vertex PS2 colour (0x80 = 1.0). Separate from
// dante_fx so the Dante pass keeps its own layout. Each range names the source
// blend of the original Oni3 draw it replays:
//   0 ALPHA 0x44 (Cs-Cd)*As+Cd      1 ADD 0x48 Cs*As+Cd
//   2 BRIGHT 0x49 Cd*As+Cd (atlas page holds alpha in RGB; DST_COLOR, ONE)
//   3 MASK  write As into the screen copy's alpha only (source 0x68 into the copy)
// flags: 1 screen-space (x,y are 0..1 of the target), 4 no depth test,
//        8 refract: sample the screen copy at the vertex position plus (u,v) given
//          as fractions of the screen; 2 range draws into the screen copy (mask).
namespace sam_fx {
struct Vertex {float x,y,z,u,v;uint8_t r,g,b,a;};
struct Range {uint32_t first,count;uint8_t blend,flags,fix,pad;};
inline constexpr unsigned maxTris=3072,maxRanges=64,atlasWidth=1024,atlasHeight=512;
inline constexpr uint32_t magic=0x31584653u;   // "SFX1"
struct Batch {uint32_t magic=sam_fx::magic,sourceFrame=0,triCount=0,rangeCount=0;Range ranges[maxRanges]{};Vertex v[maxTris*3]{};};
static_assert(sizeof(Vertex)==24u && sizeof(Range)==12u);
inline constexpr size_t pixels=size_t(atlasWidth)*atlasHeight*4u;
enum Flag : uint8_t {Screen=1,ToCopy=2,NoDepth=4,Refract=8};
enum Blend : uint8_t {Alpha=0,Add=1,Bright=2,Mask=3};
inline std::mutex lock;
inline Batch incoming{};
inline std::vector<uint8_t> atlas;
inline std::atomic<bool> pending{false};
inline uint32_t atlasRevision=0;
inline std::chrono::steady_clock::time_point last{};
inline void publish(const void* raw,unsigned size,const void* tex,unsigned bytes){
    if(!raw || size!=sizeof(Batch))return;
    std::scoped_lock guard(lock);
    if(tex && bytes==pixels){atlas.assign(static_cast<const uint8_t*>(tex),static_cast<const uint8_t*>(tex)+pixels);++atlasRevision;}
    std::memcpy(&incoming,raw,sizeof incoming);
    if(incoming.magic!=magic || incoming.triCount>maxTris || incoming.rangeCount>maxRanges){incoming.triCount=0;incoming.rangeCount=0;}
    last=std::chrono::steady_clock::now();
    pending.store(!atlas.empty() && incoming.triCount!=0,std::memory_order_release);
}
}
