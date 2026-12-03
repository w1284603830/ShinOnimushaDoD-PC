#include "dod_host_pacer.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

dodhost::Pacer::Pacer(bool independentGs) : independentGs(independentGs)
{
#ifdef _WIN32
    if (enabled || independentGs)
    {
        timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002,
                                       TIMER_MODIFY_STATE | SYNCHRONIZE);
        highResolution = timer != nullptr;
        if (!timer)
            timer = CreateWaitableTimerExW(nullptr, nullptr, 0,
                                           TIMER_MODIFY_STATE | SYNCHRONIZE);
    }
#endif
}
dodhost::Pacer::~Pacer()
{
#ifdef _WIN32
    if (timer) CloseHandle(timer);
#endif
}
void dodhost::Pacer::wait()
{
    // The GS owns the 60 Hz game/presentation clock. This thread pumps input;
    // do not limit it to one sample per game field, even with fps_limit=60.
    if (!enabled || independentGs)
    {
        if (!independentGs) return;
        // PCSX2 GS presents independently of this window/input pump. Block
        // briefly instead of polling a full core; guest/GS/audio clocks and
        // the existing 60 Hz mode are unchanged. No spin tail in this mode.
#ifdef _WIN32
        LARGE_INTEGER due;
        due.QuadPart = -10000; // Relative 1 ms.
        if (!timer || !SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) ||
            WaitForSingleObject(timer, INFINITE) != WAIT_OBJECT_0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
#else
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
        return;
    }
    const auto target = schedule.advance(Clock::now());
#ifdef _WIN32
    const auto margin = highResolution ? std::chrono::microseconds(100)
                                       : std::chrono::microseconds(1000);
    const auto remaining = target - Clock::now() - margin;
    if (remaining > Clock::duration::zero())
    {
        LARGE_INTEGER due;
        due.QuadPart = -std::max<LONGLONG>(1,
            std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count() / 100);
        if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
            WaitForSingleObject(timer, INFINITE);
        else
            std::this_thread::sleep_until(target - margin);
    }
    while (Clock::now() < target) YieldProcessor();
#else
    std::this_thread::sleep_until(target - std::chrono::milliseconds(1));
    while (Clock::now() < target) std::this_thread::yield();
#endif
}
