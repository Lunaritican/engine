/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include <boost/thread/mutex.hpp>
#include <boost/noncopyable.hpp>

namespace RBX {
namespace Video {

class VideoClock : boost::noncopyable {
public:
    VideoClock();
    void setHasAudio(bool hasAudio);
    void play();
    void pause();
    bool isPlaying() const;
    void seek(double targetSeconds);
    unsigned generation() const;
    void setAudioClock(double playedSeconds);
    double nowSeconds() const;

private:
    static double monotonicSeconds();
    mutable boost::mutex mutex;
    bool hasAudio;
    bool playing;
    unsigned gen;
    double baseWall;
    double basePosition;
    double audioPosition;
    bool audioValid;
};

} // namespace Video
} // namespace RBX