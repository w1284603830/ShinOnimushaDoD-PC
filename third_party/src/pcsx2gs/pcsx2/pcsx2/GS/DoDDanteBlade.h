#pragma once
#include <atomic>
#include <cstdint>

// A single EE publication per gameplay field. Zero strength disarms the renderer.
namespace dante_blade {
inline std::atomic<uint64_t> state{0};
inline void update(uint32_t tick, unsigned strength) {
    state.store((uint64_t(tick)<<32) | (strength & 511u),std::memory_order_release);
}
}
