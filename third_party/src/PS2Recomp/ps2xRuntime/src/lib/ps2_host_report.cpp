// [DoD 2026-11-22, ported from PS2Recomp-Fixer] Perf line and diagnostics package (ps2_host_report.h). No raylib here
// (windows.h is included).
#include "ps2_host_report.h"

#include "gs/dod_pcsx2_gs.h"
#include "ps2_host_cpu.h"
#include "ps2_host_os.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace ps2_host_report
{
    namespace
    {
        namespace fs = std::filesystem;
        using Clock = std::chrono::steady_clock;

        std::atomic<bool> g_overlay{false};
        bool g_overlayShown = false; // window thread
        bool g_envChecked = false;   // window thread
        std::mutex g_lock;
        std::string g_last;
        std::deque<std::string> g_history; // the last minute of samples, for the package
        std::string g_status;
        std::atomic<bool> g_busy{false};
        std::string g_summary; // the menu's lines, refreshed with each sample (the menu draws every frame)
        std::string g_gpu;     // window thread: the GPU line once logs\gpu.txt exists

        struct Sampler
        {
            bool started = false;
            Clock::time_point at;
            uint64_t presents = 0, flips = 0;
            double ee = -1.0, gs = -1.0;
        } g_sampler;

        fs::path exePath()
        {
#if defined(_WIN32)
            wchar_t path[MAX_PATH] = {};
            const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
            if (n > 0 && n < MAX_PATH)
                return fs::path(path);
#endif
            return {};
        }

        fs::path exeDir()
        {
            const fs::path exe = exePath();
            if (!exe.empty())
                return exe.parent_path();
            std::error_code ec;
            return fs::current_path(ec);
        }

        std::string readFile(const fs::path &path, size_t limit = static_cast<size_t>(-1))
        {
            std::ifstream in(path, std::ios::binary);
            if (!in)
                return {};
            std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (data.size() > limit)
                data.erase(0, data.size() - limit); // keep the end of a long log
            return data;
        }

        // GSDevice11 writes logs\gpu.txt relative to the working directory: the game folder when the launcher starts
        // it, a test's own folder otherwise.
        fs::path gpuTxt()
        {
            const fs::path beside = exeDir() / "logs" / "gpu.txt";
            std::error_code ec;
            if (fs::is_regular_file(beside, ec))
                return beside;
            return fs::current_path(ec) / "logs" / "gpu.txt";
        }

        std::string cpuLine()
        {
            const ps2host::CpuReport r = ps2host::cpuReport();
            char text[256];
            std::snprintf(text, sizeof(text), "%s | %u logical | SSE4.1 %s AVX %s AVX2 %s",
                          r.brand.empty() ? r.vendor.c_str() : r.brand.c_str(), r.logicalCores,
                          r.sse41 ? "yes" : "NO", r.osAvx ? "yes" : "no", r.avx2 ? "yes" : "no");
            return text;
        }

        std::string percent(double cpuNow, double cpuThen, double seconds)
        {
            if (cpuNow < 0.0 || cpuThen < 0.0 || seconds <= 0.0)
                return "?";
            char text[16];
            std::snprintf(text, sizeof(text), "%.0f%%", std::max(0.0, (cpuNow - cpuThen) / seconds * 100.0));
            return text;
        }

        void sample()
        {
            const Clock::time_point now = Clock::now();
            const uint64_t presents = dodpcsx2::presents();
            const uint64_t flips = dodpcsx2::flips();
            const double ee = ps2host::threadCpuSeconds(ps2host::ThreadRole::Game);
            const double gs = ps2host::threadCpuSeconds(ps2host::ThreadRole::Gs);
            if (g_sampler.started)
            {
                const double seconds = std::chrono::duration<double>(now - g_sampler.at).count();
                char line[160];
                std::snprintf(line, sizeof(line), "%.0f fps (%.0f fields/s) | EE %s | GS %s | %s %dx",
                              static_cast<double>(flips - g_sampler.flips) / seconds,
                              static_cast<double>(presents - g_sampler.presents) / seconds,
                              percent(ee, g_sampler.ee, seconds).c_str(), percent(gs, g_sampler.gs, seconds).c_str(),
                              dodpcsx2::active() ? "D3D11" : "no GS", dodpcsx2::scale());
                std::lock_guard<std::mutex> lock(g_lock);
                g_last = line;
                g_history.push_back(line);
                while (g_history.size() > 60u)
                    g_history.pop_front();
            }
            g_sampler = Sampler{true, now, presents, flips, ee, gs};
            static const std::string cpu = cpuLine();
            if (g_gpu.empty())
            {
                std::string text = readFile(gpuTxt(), 2048);
                if (const size_t cut = text.find_first_of("\r\n"); cut != std::string::npos)
                    text.resize(cut);
                g_gpu = text;
            }
            std::string summary = "CPU: " + cpu + "\nGPU: " + (g_gpu.empty() ? std::string("?") : g_gpu) + "\n" +
                                  (dodpcsx2::active() ? "D3D11" : "GS not open") + ", " +
                                  std::to_string(dodpcsx2::scale()) + "x";
            std::lock_guard<std::mutex> lock(g_lock);
            g_summary = std::move(summary);
        }

        std::string osLine()
        {
#if defined(_WIN32)
            struct OsVersion
            {
                ULONG size, major, minor, build, platform;
                WCHAR csd[128];
            } v{};
            v.size = sizeof(v);
            using RtlGetVersionFn = LONG(WINAPI *)(OsVersion *);
            if (const auto get = reinterpret_cast<RtlGetVersionFn>(
                    GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))
            {
                if (get(&v) == 0)
                {
                    char text[64];
                    std::snprintf(text, sizeof(text), "Windows %lu.%lu build %lu", v.major, v.minor, v.build);
                    return text;
                }
            }
            return "Windows (version unknown)";
#else
            return "non-Windows host";
#endif
        }

        std::string memoryLine()
        {
#if defined(_WIN32)
            MEMORYSTATUSEX m{};
            m.dwLength = sizeof(m);
            if (GlobalMemoryStatusEx(&m))
            {
                char text[80];
                std::snprintf(text, sizeof(text), "%.1f GB total, %.1f GB available",
                              m.ullTotalPhys / 1073741824.0, m.ullAvailPhys / 1073741824.0);
                return text;
            }
#endif
            return "unknown";
        }

        std::string timestamp(bool forFileName)
        {
            const std::time_t t = std::time(nullptr);
            std::tm local{};
#if defined(_WIN32)
            localtime_s(&local, &t);
#else
            localtime_r(&t, &local);
#endif
            char text[32];
            std::strftime(text, sizeof(text), forFileName ? "%Y%m%d-%H%M%S" : "%Y-%m-%d %H:%M:%S", &local);
            return text;
        }

        // ---- SHA-256 of the EXE (the build's identity, as in the deployment receipts). FIPS 180-4.
        std::string sha256Hex(const fs::path &path)
        {
            static const uint32_t k[64] = {
                0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
                0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
                0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
                0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
                0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
                0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
                0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
                0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
            uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                             0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
            const auto rotr = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
            const auto block = [&](const unsigned char *p) {
                uint32_t w[64];
                for (int i = 0; i < 16; ++i)
                    w[i] = (uint32_t(p[4 * i]) << 24) | (uint32_t(p[4 * i + 1]) << 16) | (uint32_t(p[4 * i + 2]) << 8) |
                           uint32_t(p[4 * i + 3]);
                for (int i = 16; i < 64; ++i)
                {
                    const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
                    const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
                    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
                }
                uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
                for (int i = 0; i < 64; ++i)
                {
                    const uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
                    const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
                    hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
                }
                h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
            };
            std::ifstream in(path, std::ios::binary);
            if (!in)
                return "?";
            std::vector<unsigned char> buffer(1u << 20);
            uint64_t total = 0;
            size_t pending = 0; // bytes of an incomplete block at the start of buffer
            for (;;)
            {
                in.read(reinterpret_cast<char *>(buffer.data() + pending), static_cast<std::streamsize>(buffer.size() - pending));
                const size_t got = static_cast<size_t>(in.gcount());
                total += got;
                const size_t have = pending + got;
                const size_t full = have / 64u * 64u;
                for (size_t off = 0; off < full; off += 64u)
                    block(buffer.data() + off);
                pending = have - full;
                std::memmove(buffer.data(), buffer.data() + full, pending);
                if (got == 0)
                    break;
            }
            unsigned char tail[128] = {};
            std::memcpy(tail, buffer.data(), pending);
            tail[pending] = 0x80u;
            const size_t tailLen = pending + 1u + 8u <= 64u ? 64u : 128u;
            const uint64_t bits = total * 8u;
            for (int i = 0; i < 8; ++i)
                tail[tailLen - 1u - i] = static_cast<unsigned char>(bits >> (8 * i));
            block(tail);
            if (tailLen == 128u)
                block(tail + 64);
            char hex[65];
            for (int i = 0; i < 8; ++i)
                std::snprintf(hex + 8 * i, 9, "%08x", h[i]);
            return hex;
        }

        // ---- ZIP (stored entries, UTF-8 names), enough for a support package.
        uint32_t crc32(const std::string &data)
        {
            static uint32_t table[256];
            static bool ready = false;
            if (!ready)
            {
                for (uint32_t i = 0; i < 256u; ++i)
                {
                    uint32_t c = i;
                    for (int j = 0; j < 8; ++j)
                        c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                    table[i] = c;
                }
                ready = true;
            }
            uint32_t crc = 0xFFFFFFFFu;
            for (const unsigned char byte : data)
                crc = table[(crc ^ byte) & 0xFFu] ^ (crc >> 8);
            return crc ^ 0xFFFFFFFFu;
        }

        void put16(std::string &out, uint32_t v)
        {
            out.push_back(static_cast<char>(v & 0xFFu));
            out.push_back(static_cast<char>((v >> 8) & 0xFFu));
        }

        void put32(std::string &out, uint32_t v)
        {
            put16(out, v & 0xFFFFu);
            put16(out, v >> 16);
        }

        bool writeZip(const fs::path &path, const std::vector<std::pair<std::string, std::string>> &files)
        {
            const std::time_t t = std::time(nullptr);
            std::tm local{};
#if defined(_WIN32)
            localtime_s(&local, &t);
#else
            localtime_r(&t, &local);
#endif
            const uint32_t dosTime = (local.tm_hour << 11) | (local.tm_min << 5) | (local.tm_sec / 2);
            const uint32_t dosDate = ((local.tm_year + 1900 - 1980) << 9) | ((local.tm_mon + 1) << 5) | local.tm_mday;
            const fs::path temp = fs::path(path).concat(L".part");
            {
                std::ofstream out(temp, std::ios::binary | std::ios::trunc);
                if (!out)
                    return false;
                std::string central;
                uint32_t offset = 0;
                for (const auto &[name, data] : files)
                {
                    const uint32_t crc = crc32(data);
                    const uint32_t size = static_cast<uint32_t>(data.size());
                    std::string header;
                    put32(header, 0x04034B50u);
                    put16(header, 20u);
                    put16(header, 0x0800u); // UTF-8 names
                    put16(header, 0u);      // stored
                    put16(header, dosTime);
                    put16(header, dosDate);
                    put32(header, crc);
                    put32(header, size);
                    put32(header, size);
                    put16(header, static_cast<uint32_t>(name.size()));
                    put16(header, 0u);
                    header += name;
                    out.write(header.data(), static_cast<std::streamsize>(header.size()));
                    out.write(data.data(), static_cast<std::streamsize>(data.size()));
                    put32(central, 0x02014B50u);
                    put16(central, 20u);
                    put16(central, 20u);
                    put16(central, 0x0800u);
                    put16(central, 0u);
                    put16(central, dosTime);
                    put16(central, dosDate);
                    put32(central, crc);
                    put32(central, size);
                    put32(central, size);
                    put16(central, static_cast<uint32_t>(name.size()));
                    put16(central, 0u);
                    put16(central, 0u);
                    put16(central, 0u);
                    put16(central, 0u);
                    put32(central, 0u);
                    put32(central, offset);
                    central += name;
                    offset += static_cast<uint32_t>(header.size()) + size;
                }
                std::string end;
                put32(end, 0x06054B50u);
                put16(end, 0u);
                put16(end, 0u);
                put16(end, static_cast<uint32_t>(files.size()));
                put16(end, static_cast<uint32_t>(files.size()));
                put32(end, static_cast<uint32_t>(central.size()));
                put32(end, offset);
                put16(end, 0u);
                out.write(central.data(), static_cast<std::streamsize>(central.size()));
                out.write(end.data(), static_cast<std::streamsize>(end.size()));
                if (!out)
                    return false;
            }
            std::error_code ec;
            fs::rename(temp, path, ec);
            return !ec;
        }

        void setStatus(const std::string &text)
        {
            std::lock_guard<std::mutex> lock(g_lock);
            g_status = text;
        }

        void writePackage()
        {
            const fs::path dir = exeDir();
            const fs::path logs = dir / "logs";
            std::error_code ec;
            fs::create_directories(logs, ec);
            std::vector<std::pair<std::string, std::string>> files;

            std::string summary = "Shin Onimusha: Dawn of Dreams (PC port) diagnostics package\n";
            summary += "written: " + timestamp(false) + " (local time)\n";
            {
                const fs::path exe = exePath();
                std::error_code e2;
                const auto bytes = fs::file_size(exe, e2);
                summary += "exe: " + exe.filename().string() + ", " + std::to_string(e2 ? 0 : bytes) + " bytes, sha256 " +
                           sha256Hex(exe) + "\n";
            }
            summary += "cpu: " + cpuLine() + "\n";
            summary += "os: " + osLine() + "\n";
            summary += "memory: " + memoryLine() + "\n";
            summary += std::string("renderer: ") + (dodpcsx2::active() ? "D3D11 (pcsx2gs.dll)" : "GS not open") +
                       ", internal scale " + std::to_string(dodpcsx2::scale()) + "x\n";
            summary += std::string("perf line: ") + (g_overlay.load() ? "on" : "off") + "\n";
            summary += "crash dumps written by this run: " + std::to_string(ps2host::crashDumpsWritten()) + "\n";
            {
                std::lock_guard<std::mutex> lock(g_lock);
                summary += "last samples (one per second, newest last):\n";
                for (const std::string &line : g_history)
                    summary += "  " + line + "\n";
            }
            {
                std::string gpu = readFile(gpuTxt(), 2048);
                while (!gpu.empty() && (gpu.back() == '\n' || gpu.back() == '\r'))
                    gpu.pop_back();
                summary += "gpu.txt:\n  " + (gpu.empty() ? std::string("(not written yet)") : gpu) + "\n";
            }
            summary += "contents: this summary, logs/last-run.log (this run), logs/last-run.prev.log (the run before), "
                       "logs/gpu.txt, dod.ini, the two newest crash dumps. No saves or game data.\n";
            files.emplace_back("summary.txt", summary);

            const auto add = [&](const fs::path &path, const std::string &name, size_t limit) {
                std::error_code e3;
                if (!fs::is_regular_file(path, e3))
                    return;
                std::string data = readFile(path, limit);
                if (!data.empty())
                    files.emplace_back(name, std::move(data));
            };
            std::fflush(stderr);
            add(logs / "last-run.log", "logs/last-run.log", 16u << 20);
            add(logs / "last-run.prev.log", "logs/last-run.prev.log", 16u << 20);
            add(gpuTxt(), "logs/gpu.txt", 1u << 20);
            add(dir / "dod.ini", "dod.ini", 1u << 20);
            std::vector<fs::path> dumps;
            for (const auto &entry : fs::directory_iterator(logs, ec))
            {
                const std::string name = entry.path().filename().string();
                if (name.rfind("crash-", 0) == 0 && entry.path().extension() == ".dmp")
                    dumps.push_back(entry.path());
            }
            std::sort(dumps.begin(), dumps.end());
            for (size_t i = dumps.size() > 2u ? dumps.size() - 2u : 0u; i < dumps.size(); ++i)
                add(dumps[i], "logs/" + dumps[i].filename().string(), 256u << 20);

            const std::string name = "diagnostics-" + timestamp(true) + ".zip";
            if (writeZip(logs / name, files))
            {
                setStatus("已导出：logs\\" + name + "（请把这个文件发给开发者）");
                std::fprintf(stderr, "[report] diagnostics package logs\\%s (%zu files)\n", name.c_str(), files.size());
            }
            else
            {
                setStatus("导出失败：无法写入 logs 文件夹");
                std::fprintf(stderr, "[report] diagnostics package failed (logs folder not writable)\n");
            }
        }

        // dod.ini: replace or append "key = value", keeping every other line, the BOM and the line ends. Written to a
        // temporary file and moved over the old one (the launcher re-reads the file before its own saves).
        bool saveIniKey(const char *key, const char *value)
        {
            const fs::path path = exeDir() / "dod.ini";
            std::string data = readFile(path);
            const bool bom = data.size() >= 3 && data.compare(0, 3, "\xEF\xBB\xBF") == 0;
            if (bom)
                data.erase(0, 3);
            const std::string eol = data.find("\r\n") != std::string::npos || data.empty() ? "\r\n" : "\n";
            std::vector<std::string> lines;
            for (size_t start = 0; start < data.size();)
            {
                size_t end = data.find('\n', start);
                if (end == std::string::npos)
                    end = data.size();
                std::string line = data.substr(start, end - start);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                lines.push_back(std::move(line));
                start = end + 1;
            }
            const std::string want = std::string(key) + " = " + value;
            bool replaced = false;
            for (std::string &line : lines)
            {
                const size_t eq = line.find('=');
                if (eq == std::string::npos)
                    continue;
                std::string name = line.substr(0, eq);
                name.erase(0, name.find_first_not_of(" \t"));
                name.erase(name.find_last_not_of(" \t") + 1);
                if (name == key)
                {
                    line = want;
                    replaced = true;
                }
            }
            if (!replaced)
                lines.push_back(want);
            std::string out = bom ? "\xEF\xBB\xBF" : "";
            for (const std::string &line : lines)
                out += line + eol;
            const fs::path temp = fs::path(path).concat(L".tmp");
            {
                std::ofstream file(temp, std::ios::binary | std::ios::trunc);
                if (!file || !file.write(out.data(), static_cast<std::streamsize>(out.size())))
                    return false;
            }
#if defined(_WIN32)
            return MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
            std::error_code ec;
            fs::rename(temp, path, ec);
            return !ec;
#endif
        }
    }

    void setOverlay(bool on)
    {
        g_overlay.store(on);
    }

    bool saveSetting(const char *key, const char *value)
    {
        return key && *key && value && saveIniKey(key, value);
    }

    void setOverlayAndSave(bool on)
    {
        g_overlay.store(on);
        const bool saved = saveIniKey("perf_overlay", on ? "1" : "0");
        std::fprintf(stderr, "[report] perf line %s (dod.ini %s)\n", on ? "on" : "off", saved ? "saved" : "NOT saved");
    }

    bool overlay()
    {
        return g_overlay.load();
    }

    void hostTick()
    {
        static double testAt = -1.0;
        static const Clock::time_point start = Clock::now();
        if (!g_envChecked)
        {
            g_envChecked = true;
            for (const char *name : {"DOD_PERF_OVERLAY", "PS2_PERF_OVERLAY"})
                if (const char *v = std::getenv(name); v && v[0] == '1')
                    g_overlay.store(true);
            if (const char *v = std::getenv("DOD_TEST_DIAG_AT"))
                testAt = std::atof(v);
        }
        const Clock::time_point now = Clock::now();
        if (testAt > 0.0 && std::chrono::duration<double>(now - start).count() >= testAt)
        {
            testAt = -1.0;
            std::fprintf(stderr, "[report] test: flipping the perf line and exporting a package\n");
            setOverlayAndSave(!g_overlay.load());
            exportDiagnostics();
        }
        if (!g_sampler.started || now - g_sampler.at >= std::chrono::seconds(1))
        {
            sample();
            if (g_overlay.load())
            {
                const std::string line = lastSample();
                // Not before the GS presents (the first second after start reads "0 fps (0 fields/s) | EE ? ...").
                if (!line.empty() && dodpcsx2::presents() > 0u && line.find("(0 fields/s)") == std::string::npos)
                {
                    dodpcsx2::setOsdLine(line.c_str());
                    if (!g_overlayShown)
                        std::fprintf(stderr, "[report] perf line shown: %s\n", line.c_str());
                    g_overlayShown = true;
                }
            }
        }
        if (!g_overlay.load() && g_overlayShown)
        {
            dodpcsx2::setOsdLine("");
            g_overlayShown = false;
            std::fprintf(stderr, "[report] perf line hidden\n");
        }
    }

    std::string lastSample()
    {
        std::lock_guard<std::mutex> lock(g_lock);
        return g_last;
    }

    std::string hostSummary()
    {
        std::lock_guard<std::mutex> lock(g_lock);
        return g_summary;
    }

    void exportDiagnostics()
    {
        if (g_busy.exchange(true))
            return;
        setStatus("正在导出诊断包…");
        std::thread([] {
            writePackage();
            g_busy.store(false);
        }).detach();
    }

    std::string exportStatus()
    {
        std::lock_guard<std::mutex> lock(g_lock);
        return g_status;
    }
}
