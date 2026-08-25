/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#include "gfxvideo/VideoClock.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#endif

namespace RBX {
namespace Video {

double VideoClock::monotonicSeconds()
{
#ifdef _WIN32
    static LARGE_INTEGER frequency = { 0 };
    if (frequency.QuadPart == 0) {
        if (!::QueryPerformanceFrequency(&frequency) || frequency.QuadPart == 0)
            frequency.QuadPart = 1; // this is fucking degenerate
    }
    LARGE_INTEGER counter;
    ::QueryPerformanceCounter(&counter);
    return static_cast<double>(counter.QuadPart) / static_cast<double>(frequency.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
#endif
}

VideoClock::VideoClock()
    : hasAudio(false)
    , playing(false)
    , gen(0)
    , baseWall(0.0)
    , basePosition(0.0)
    , audioPosition(0.0)
    , audioValid(false)
{
}

void VideoClock::setHasAudio(bool value)
{
    boost::mutex::scoped_lock lock(mutex);
    hasAudio = value;
    if (!value) {
        audioValid = false;
        baseWall = monotonicSeconds();
    }
}

void VideoClock::play()
{
    boost::mutex::scoped_lock lock(mutex);
    if (playing)
        return;
    playing = true;
    baseWall = monotonicSeconds();
}

void VideoClock::pause()
{
    boost::mutex::scoped_lock lock(mutex);
    if (!playing)
        return;
    basePosition += monotonicSeconds() - baseWall;
    playing = false;
}

bool VideoClock::isPlaying() const
{
    boost::mutex::scoped_lock lock(mutex);
    return playing;
}

void VideoClock::seek(double targetSeconds)
{
    boost::mutex::scoped_lock lock(mutex);
    if (targetSeconds < 0.0)
        targetSeconds = 0.0;
    basePosition = targetSeconds;
    baseWall = monotonicSeconds();
    audioPosition = targetSeconds;
    audioValid = false;
    ++gen;
}

unsigned VideoClock::generation() const
{
    boost::mutex::scoped_lock lock(mutex);
    return gen;
}

void VideoClock::setAudioClock(double playedSeconds)
{
    boost::mutex::scoped_lock lock(mutex);
    if (!hasAudio || !playing)
        return;
    if (playedSeconds < 0.0)
        playedSeconds = 0.0;
    audioPosition = playedSeconds;
    audioValid = true;
    basePosition = playedSeconds;
    baseWall = monotonicSeconds();
}

double VideoClock::nowSeconds() const
{
    boost::mutex::scoped_lock lock(mutex);

    if (!playing)
        return basePosition;
    if (hasAudio && audioValid) {
        return basePosition + (monotonicSeconds() - baseWall);
    }
    return basePosition + (monotonicSeconds() - baseWall);
}

} // namespace Video
} // namespace RBX