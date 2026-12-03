#pragma once
// Private DoD native CH4 -> HLE MPEG ownership bridge. No guest state or callbacks.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <vector>

namespace dod_mpeg_dma
{
    // [DoD 2026-11-22] Staging bound of one CH4 transaction and of this queue: 384 KB, was 2 MB (player report: chapter
    // 11 CG 57 stops on its first pictures; reproduced only when the story plays it - room 0x8C8, event 57, room 0x8C9 -
    // never from a new game with DOD_TEST_AREA; work/hybrid-perf-20261122/runs/story/cg57*).
    // Sofdec starts each frame's CH4 with the whole of its video ring (about 512 KB). On hardware that DMA moves only as
    // fast as the IPU decodes; Sofdec stops it after the picture and starts the next one. Here a transaction completes
    // at once, so with a 2 MB bound every 512 KB chain was taken whole: Sofdec emptied its ring every frame, read the
    // movie ahead, and within about 5 s this queue reached 2 MB. From then on CH4 waited for room (Backpressure), the
    // ring stayed full, Sofdec stopped demultiplexing, the movie's sound ran dry, Sofdec's clock stopped and it asked for
    // no more pictures - the queue never drained: the last picture stayed and the movie never ended (DOD_CG_TRACE:
    // queue 1.98 MB at the stop; DOD_SPU2_STATS: silence). With 384 KB such a chain is refused (TooLarge, registers
    // untouched), Sofdec stops it and sends only what the next picture needs (16-43 KB, the first fills 221/258 KB),
    // as on hardware: 4871/4871 pictures, also with a 1-CPU cap. A lead limit that answers Backpressure instead was
    // tried and stops even earlier (picture 40). DOD_MPEG_INGRESS_KB overrides the bound (tests; 2048 = before).
    inline constexpr size_t kCapacityBytes = 384u * 1024u;
    struct Session
    {
        uint32_t mpegAddr = 0;
        uint64_t generation = 0;
        explicit operator bool() const { return mpegAddr != 0; }
    };
    enum class SubmitResult { Accepted, Backpressure, Stale, Invalid, TooLarge };

    class Ingress
    {
    public:
        explicit Ingress(size_t capacity = kCapacityBytes) : capacity_(capacity) {}
        Session begin(uint32_t mpegAddr)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            clearLocked(); session_.mpegAddr = mpegAddr; ++session_.generation;
            return session_;
        }
        void end(uint32_t mpegAddr)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (session_.mpegAddr == mpegAddr)
            { clearLocked(); session_.mpegAddr = 0; ++session_.generation; }
        }
        void endAll()
        {
            std::lock_guard<std::mutex> lock(mutex_);
            clearLocked(); session_.mpegAddr = 0; ++session_.generation;
        }
        void reset(uint32_t mpegAddr)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (session_.mpegAddr == mpegAddr && mpegAddr != 0)
            { clearLocked(); ++session_.generation; }
        }
        size_t capacity() const { return capacity_; }
        Session activeSession() const
        { std::lock_guard<std::mutex> lock(mutex_); return session_; }
        size_t queuedBytes(uint32_t mpegAddr) const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return session_.mpegAddr == mpegAddr && mpegAddr != 0 ? queued_ : 0;
        }
        // Success transfers the complete byte vector. On every other result the
        // caller still owns all bytes, and no byte or queue state has changed.
        SubmitResult submit(Session expected, std::vector<uint8_t> &bytes)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!expected || expected.mpegAddr != session_.mpegAddr || expected.generation != session_.generation)
                return SubmitResult::Stale;
            if ((bytes.size() & 15u) != 0u) return SubmitResult::Invalid;
            if (bytes.size() > capacity_) return SubmitResult::TooLarge;
            if (bytes.size() > capacity_ - queued_) return SubmitResult::Backpressure;
            if (!bytes.empty())
            {
                const size_t count = bytes.size();
                chunks_.push_back(std::move(bytes)); queued_ += count;
            }
            return SubmitResult::Accepted;
        }
        // MPEG owns the returned bytes. Partial takes preserve the exact suffix
        // and order; taking input never calls the decoder or resumes guest code.
        std::vector<uint8_t> take(uint32_t mpegAddr, size_t maxBytes = 64u * 1024u)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            std::vector<uint8_t> result;
            if (mpegAddr == 0 || session_.mpegAddr != mpegAddr || maxBytes == 0) return result;
            const size_t count = std::min(maxBytes, queued_);
            result.reserve(count);
            while (result.size() < count)
            {
                const auto &front = chunks_.front();
                const size_t part = std::min(count - result.size(), front.size() - frontOffset_);
                result.insert(result.end(), front.begin() + static_cast<std::ptrdiff_t>(frontOffset_),
                              front.begin() + static_cast<std::ptrdiff_t>(frontOffset_ + part));
                frontOffset_ += part;
                if (frontOffset_ == front.size()) { chunks_.pop_front(); frontOffset_ = 0; }
            }
            queued_ -= count;
            return result;
        }
    private:
        void clearLocked() { chunks_.clear(); frontOffset_ = 0; queued_ = 0; }
        mutable std::mutex mutex_;
        const size_t capacity_;
        Session session_;
        std::deque<std::vector<uint8_t>> chunks_;
        size_t frontOffset_ = 0, queued_ = 0;
    };

    // DOD_MPEG_INGRESS_KB=<n> (test, 2026-11-22): the ingress capacity in KB instead of kCapacityBytes (2048 = before).
    inline size_t configuredCapacity()
    {
        if (const char *v = std::getenv("DOD_MPEG_INGRESS_KB"))
        {
            const long kb = std::strtol(v, nullptr, 10);
            if (kb >= 64 && kb <= 8192)
                return static_cast<size_t>(kb) * 1024u;
        }
        return kCapacityBytes;
    }
    inline Ingress &ingress() { static Ingress value(configuredCapacity()); return value; }
    inline Session begin(uint32_t mpegAddr) { return ingress().begin(mpegAddr); }
    inline void reset(uint32_t mpegAddr) { ingress().reset(mpegAddr); }
    inline void end(uint32_t mpegAddr) { ingress().end(mpegAddr); }
    inline void endAll() { ingress().endAll(); }
    inline Session activeSession() { return ingress().activeSession(); }
    inline size_t queuedBytes(uint32_t mpegAddr) { return ingress().queuedBytes(mpegAddr); }
    inline std::vector<uint8_t> take(uint32_t mpegAddr, size_t maxBytes = 64u * 1024u)
    { return ingress().take(mpegAddr, maxBytes); }
}
