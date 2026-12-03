#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <vector>
namespace dodplugin {
struct Span { uint64_t at; std::vector<uint8_t> bytes; };
// altBytes (2026-11-11, Tensou): the optional third bank, the same member with Samanosuke's
// Tensou weapon; an empty altBytes serves bytes (the Kuga bank) in that bank.
struct VirtualMember {uint32_t index=0,relative=0;std::vector<uint8_t> bytes,nativeBytes,altBytes;
    const std::vector<uint8_t>& payload(uint8_t bank) const;size_t reserved() const;};
struct VirtualRegion {uint32_t begin=0,end=0,source=0;int32_t member=-1;};
struct VirtualArchive {bool valid=false;uint64_t original=0,at=0;uint32_t originalSize=0,size=0;std::vector<VirtualMember> members;std::vector<VirtualRegion> regions;std::vector<uint8_t> header;};
enum class ResourceBank : uint8_t { Dante, Native, Alt };
inline const std::vector<uint8_t>& VirtualMember::payload(uint8_t bank) const{
    if(bank==uint8_t(ResourceBank::Native))return nativeBytes;
    if(bank==uint8_t(ResourceBank::Alt) && !altBytes.empty())return altBytes;
    return bytes;
}
inline size_t VirtualMember::reserved() const{return (std::max)({bytes.size(),nativeBytes.size(),altBytes.size()});}
inline bool altBankReady=false;
inline std::atomic<ResourceBank> selectedResourceBank{ResourceBank::Dante};
inline bool resourceBanksReady=false;
// Caller switches only after the native resource-release boundary. Both banks
// share one AFS directory and member layout, so the cached index stays valid.
inline bool setResourceBank(ResourceBank bank){if(!resourceBanksReady)return false;selectedResourceBank.store(bank,std::memory_order_release);return true;}
inline ResourceBank resourceBank(){return selectedResourceBank.load(std::memory_order_acquire);}
inline VirtualArchive virtualArchive;
inline std::vector<Span> spans;
inline std::filesystem::path source;
inline bool on=false;
inline bool skinTrace=false;
inline std::array<std::atomic<bool>,128> skinReadLogged{};
// The native AFS lookup sums the reservation table on every query. Keep that
// table unchanged and override only the selected member's two result values.
inline void adjustBankedArchiveLength(uint8_t* ram,uint32_t archive,uint32_t index,uint32_t sectorOut,uint32_t byteOut){
    constexpr uint32_t ramSize=0x2000000u, partitionOne=0x4b753cu;
    if(!on || !resourceBanksReady || !ram || archive>ramSize-284u || sectorOut>ramSize-4u || byteOut>ramSize-4u || sectorOut==byteOut)return;
    uint32_t expectedArchive=0;std::memcpy(&expectedArchive,ram+partitionOne,4);
    if(!archive || archive!=expectedArchive)return;
    for(const auto& m:virtualArchive.members){
        if(m.index!=index)continue;
        uint32_t priorBytes=0,priorSectors=0;
        std::memcpy(&priorBytes,ram+byteOut,4);std::memcpy(&priorSectors,ram+sectorOut,4);
        const auto reserved=m.reserved();
        const uint64_t tableAt=uint64_t(archive)+284u+4ull*index;
        if(tableAt+4u>ramSize)return;
        uint32_t tableLength=0;std::memcpy(&tableLength,ram+tableAt,4);
        if(tableLength!=reserved || priorBytes!=reserved || priorSectors!=(reserved+2047u)/2048u)return;
        const auto bank=resourceBank();
        const uint32_t length=uint32_t(m.payload(uint8_t(bank)).size());
        const uint32_t sectors=(length+2047u)/2048u;
        std::memcpy(ram+byteOut,&length,4);std::memcpy(ram+sectorOut,&sectors,4);
        if(std::getenv("DOD_R28_SWITCH_TRACE")){std::fprintf(stderr,"[r28-afs-length] member=%u bank=%u reserved=%zu actual=%u sectors=%u\n",index,unsigned(bank),reserved,length,sectors);std::fflush(stderr);}
        return;
    }
}
inline void (*field)(const uint8_t*)=nullptr;
inline bool matches(const std::filesystem::path& path){
    if(!on)return false;
    if(source==path)return true;
    std::error_code ec;return std::filesystem::equivalent(path,source,ec)&&!ec;
}
inline uint64_t virtualEnd(){return virtualArchive.valid?virtualArchive.at+virtualArchive.size:0;}
inline bool intersects(uint64_t p,size_t n,uint64_t at,uint64_t len){
    return n && p<=(std::numeric_limits<uint64_t>::max)()-n && p<at+len && at<p+n;
}
inline bool virtualContains(uint64_t p,size_t n){
    return on && virtualArchive.valid && p>=virtualArchive.at && p<=virtualEnd() && n<=virtualEnd()-p;
}
inline bool virtualReadable(uint64_t p,size_t n,uint64_t physicalSize){
    if(p<=physicalSize && n<=physicalSize-p)return true;
    return on && virtualArchive.valid && virtualArchive.at==physicalSize && p<=virtualEnd() && n<=virtualEnd()-p;
}
inline bool touches(uint64_t p,size_t n){
    if(!on||!n)return false;
    if(virtualArchive.valid && intersects(p,n,virtualArchive.at,virtualArchive.size))return true;
    for(const auto& s:spans){if(p<s.at && n<=s.at-p)break;if(intersects(p,n,s.at,s.bytes.size()))return true;}
    return false;
}
template<class Base> bool readPhysical(uint64_t p,uint8_t* dst,size_t n,Base& base) {
    for(const auto& s:spans){
        if(!n)break;
        uint64_t end=s.at+s.bytes.size();if(end<=p)continue;
        if(p<s.at){size_t gap=static_cast<size_t>(std::min<uint64_t>(n,s.at-p));
            if(!base(p,dst,gap))return false;p+=gap;dst+=gap;n-=gap;}
        if(n && p>=s.at && p<end){size_t k=static_cast<size_t>(std::min<uint64_t>(n,end-p));
            std::memcpy(dst,s.bytes.data()+(p-s.at),k);p+=k;dst+=k;n-=k;}
    }
    return !n||base(p,dst,n);
}
// Trace the first successful transfer of payload bytes for each skin member.
inline void traceSkinRead(uint64_t begin,uint64_t end) {
    for(size_t i=0;i<virtualArchive.members.size();++i){
        const auto& m=virtualArchive.members[i];
        const uint64_t memberAt=virtualArchive.at+m.relative;
        if(end<=memberAt)break;
        const uint64_t lo=(std::max)(begin,memberAt);
        const uint64_t hi=(std::min)(end,memberAt+m.bytes.size());
        if(lo>=hi || skinReadLogged[i].exchange(true,std::memory_order_relaxed))continue;
        std::fprintf(stderr,"[samanosuke-kuga-read] member=%u offset=%llu bytes=%llu payload=%zu\n",
            m.index,static_cast<unsigned long long>(lo-memberAt),static_cast<unsigned long long>(hi-lo),m.bytes.size());
        std::fflush(stderr);
    }
}
// R20: the virtual archive aliases the original through the existing overlay;
// only named member records and their appended payloads are replaced.
template<class Base> bool read(uint64_t p,uint8_t* dst,size_t n,Base base) {
    if(!n)return true;
    const ResourceBank bank=resourceBank(); // one immutable snapshot per read
    if(p>(std::numeric_limits<uint64_t>::max)()-n)return false;
    if(!virtualArchive.valid || p+n<=virtualArchive.at)return readPhysical(p,dst,n,base);
    if(p<virtualArchive.at){size_t k=static_cast<size_t>(virtualArchive.at-p);
        if(!readPhysical(p,dst,k,base))return false;p+=k;dst+=k;n-=k;}
    if(p<virtualArchive.at || p>virtualEnd() || n>virtualEnd()-p)return false;
    const uint64_t readBegin=p,readEnd=p+n;
    while(n){
        const uint64_t rel=p-virtualArchive.at;
        if(rel<virtualArchive.header.size()){
            const size_t k=static_cast<size_t>(std::min<uint64_t>(n,virtualArchive.header.size()-rel));
            std::memcpy(dst,virtualArchive.header.data()+rel,k);p+=k;dst+=k;n-=k;continue;
        }
        bool found=false;
        for(const auto& region:virtualArchive.regions){
            if(rel<region.begin || rel>=region.end)continue;
            const size_t k=static_cast<size_t>(std::min<uint64_t>(n,region.end-rel));
            const size_t in=static_cast<size_t>(rel-region.begin);
            if(region.member<0){
                if(!readPhysical(virtualArchive.original+region.source+in,dst,k,base))return false;
            }else{
                const auto& m=virtualArchive.members[static_cast<size_t>(region.member)];
                const auto& payload=m.payload(uint8_t(bank));
                const size_t copy=in<payload.size()?(std::min)(k,payload.size()-in):0;
                if(copy)std::memcpy(dst,payload.data()+in,copy);
                if(copy<k)std::memset(dst+copy,0,k-copy);
            }
            p+=k;dst+=k;n-=k;found=true;break;
        }
        if(!found)return false;
    }
    if(skinTrace)traceSkinRead(readBegin,readEnd);
    return true;
}
}
