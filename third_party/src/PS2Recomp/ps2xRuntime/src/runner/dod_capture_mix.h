#pragma once
// Explicit QA capture of the game's actual mixed output, before device gain.
// Nothing is attached, allocated or written unless DOD_CAPTURE_MIX is set.
#include <raylib.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace dod_capture_mix {
constexpr uint64_t capacity=1u<<20; // stereo frames; bounded single-producer queue
inline std::vector<float> ring;
inline std::atomic<uint64_t> written{0},consumed{0},dropped{0},firstQpc{0};
inline std::atomic<bool> running{false},ioFailed{false};
inline std::thread writer;
inline std::FILE* output=nullptr;
inline std::filesystem::path path;
inline uint32_t rate=0;
inline uint64_t total=0,frequency=0;
inline bool attached=false;

inline void process(void* samples,unsigned frames){
    if(!running.load(std::memory_order_relaxed))return;
#if defined(_WIN32)
    if(!firstQpc.load(std::memory_order_relaxed)){
        LARGE_INTEGER q;QueryPerformanceCounter(&q);
        firstQpc.store(uint64_t(q.QuadPart),std::memory_order_relaxed);
    }
#endif
    const auto head=written.load(std::memory_order_relaxed);
    const auto tail=consumed.load(std::memory_order_acquire);
    if(frames>capacity-(head-tail)){
        dropped.fetch_add(frames,std::memory_order_relaxed);return;
    }
    const auto at=head%capacity;
    const auto first=(std::min)(uint64_t(frames),capacity-at);
    std::memcpy(ring.data()+2*at,samples,size_t(first)*8);
    if(first<frames)std::memcpy(ring.data(),static_cast<float*>(samples)+2*first,size_t(frames-first)*8);
    written.store(head+frames,std::memory_order_release);
}

inline void header(uint32_t frames){
    uint8_t h[44]{};
    const auto put=[&](unsigned at,auto value){std::memcpy(h+at,&value,sizeof(value));};
    std::memcpy(h,"RIFF",4);put(4,uint32_t(36+frames*8));std::memcpy(h+8,"WAVEfmt ",8);
    put(16,uint32_t(16));put(20,uint16_t(3));put(22,uint16_t(2));
    put(24,rate);put(28,uint32_t(rate*8));put(32,uint16_t(8));put(34,uint16_t(32));
    std::memcpy(h+36,"data",4);put(40,uint32_t(frames*8));
    std::fseek(output,0,SEEK_SET);std::fwrite(h,1,sizeof(h),output);
}

inline void start(){
    const char* destination=std::getenv("DOD_CAPTURE_MIX");
    if(!destination || !*destination)return;
    if(std::getenv("DOD_MUTE"))throw std::runtime_error("Audio capture requires DOD_MUTE unset; capture itself mutes device output");
    if(!IsAudioDeviceReady())throw std::runtime_error("Audio device unavailable for QA capture");
    path=std::filesystem::u8path(destination);
    if(!path.is_absolute() || std::filesystem::exists(path))throw std::runtime_error("QA audio capture requires a new absolute file path");
    float silence[2]{};
    Wave probe{1,48000,32,2,silence};Sound sample=LoadSoundFromWave(probe);
    rate=sample.stream.sampleRate;
    if(sample.stream.buffer)UnloadSound(sample);
    if(rate<8000 || rate>192000)throw std::runtime_error("Unknown QA audio capture sample rate");
    std::filesystem::create_directories(path.parent_path());
#if defined(_WIN32)
    _wfopen_s(&output,path.c_str(),L"wb");
    LARGE_INTEGER f;QueryPerformanceFrequency(&f);frequency=uint64_t(f.QuadPart);
#else
    output=std::fopen(path.c_str(),"wb");
#endif
    if(!output)throw std::runtime_error("Cannot create QA audio recording");
    header(0);ring.resize(capacity*2);
    SetMasterVolume(0.f); // Device gain is after mixed processors in raylib/miniaudio.
    running.store(true,std::memory_order_release);
    writer=std::thread([]{
        for(;;){
            const auto tail=consumed.load(std::memory_order_relaxed);
            const auto head=written.load(std::memory_order_acquire);
            if(tail==head){
                if(!running.load(std::memory_order_acquire))break;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));continue;
            }
            const auto count=(std::min)(head-tail,capacity-tail%capacity);
            if(total+count>536870000u || std::fwrite(ring.data()+2*(tail%capacity),8,size_t(count),output)!=count)
                ioFailed.store(true,std::memory_order_relaxed);
            total+=count;consumed.store(tail+count,std::memory_order_release);
        }
    });
    AttachAudioMixedProcessor(&process);attached=true;
    std::fprintf(stderr,"[qa-mix-capture] actual premaster mix, rate=%u, channels=2, device muted\n",rate);
}

inline void finish(){
    if(!output)return;
    if(attached){if(IsAudioDeviceReady())DetachAudioMixedProcessor(&process);attached=false;}
    running.store(false,std::memory_order_release);
    if(writer.joinable())writer.join();
    header(uint32_t((std::min)(total,uint64_t(536870000u))));
    std::fclose(output);output=nullptr;
    auto meta=path;meta+=L".json";
    std::ofstream out(meta);
    out<<"{\"sample_rate\":"<<rate<<",\"channels\":2,\"sample_format\":\"float32\",\"frames\":"<<total
       <<",\"first_callback_qpc\":"<<firstQpc.load()<<",\"qpc_frequency\":"<<frequency
       <<",\"dropped_frames\":"<<dropped.load()<<",\"io_failed\":"<<(ioFailed.load()?"true":"false")
       <<",\"device_muted\":true,\"source\":\"actual raylib mixed callback before device gain\"}";
    ring.clear();
}
}
