/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include <string>
#include <deque>
#include <boost/shared_ptr.hpp>
#include <boost/scoped_ptr.hpp>
#include <boost/thread/thread.hpp>
#include <boost/thread/mutex.hpp>
#include <boost/thread/condition_variable.hpp>
#include <boost/noncopyable.hpp>
#include "gfxvideo/FrameBufferPool.h"
#include "gfxvideo/VideoClock.h"
#include "gfxvideo/AudioRing.h"
#include "gfxvideo/MemoryIO.h"
struct AVFormatContext;
struct AVCodecContext;
struct AVFrame;
struct AVPacket;
struct SwsContext;
struct SwrContext;

namespace RBX {
namespace Video {

class VideoDecoder : boost::noncopyable {
public:
    struct Limits {
        int maxWidth;
        int maxHeight;
        double maxDurationSeconds;
        double maxFps;
        size_t maxBytes;
        Limits()
            : maxWidth(1920)
            , maxHeight(1080)
            , maxDurationSeconds(60.0 * 30.0)
            , maxFps(61.0)
            , maxBytes(100u * 1024u * 1024u)
        {}
    };
    enum Status {
        Status_Idle,
        Status_Opening,
        Status_Playing,
        Status_Ended,
        Status_Failed
    };
    VideoDecoder(const boost::shared_ptr<FrameBufferPool>& pool, VideoClock* clock);
    ~VideoDecoder();
    bool open(const boost::shared_ptr<const std::string>& mp4Bytes, const Limits& limits);
    Status status() const;
    const std::string& failureReason() const;
    int width() const;
    int height() const;
    double duration() const;
    bool hasAudio() const;
    int audioChannels() const;
    int audioSampleRate() const;
    FrameBufferPool::BufferRef acquireFrameForTime(double atSeconds);
    size_t readAudio(float* dst, size_t sampleCount);
    void seek(double targetSeconds);
    void setLooping(bool looping);
    unsigned loopCount() const;

private:
    void threadMain();
    void performSeek(double targetSeconds);
    bool probeAndValidate(const Limits& limits);
    bool openVideoCodec();
    bool openAudioCodec();
    void pushVideoFrame(AVFrame* decoded);
    void pushAudioFrame(AVFrame* decoded);
    void setStatus(Status s);
    void fail(const std::string& reason);
    FrameBufferPool::BufferRef takeFrameLocked(double atSeconds);
    boost::shared_ptr<FrameBufferPool> pool;
    VideoClock* clock;
    boost::scoped_ptr<MemoryIO> io;
    AVFormatContext* formatCtx;
    AVCodecContext* videoCtx;
    AVCodecContext* audioCtx;
    SwsContext* swsCtx;
    SwrContext* swrCtx;
    int videoStreamIndex;
    int audioStreamIndex;
    int vWidth;
    int vHeight;
    double vDuration;
    double videoTimeBase;
    double audioTimeBase;
    int aChannels;
    int aSampleRate;
    mutable boost::mutex queueMutex;
    boost::condition_variable queueNotFull;
    std::deque<FrameBufferPool::BufferRef> frameQueue;
    size_t maxQueuedFrames;
    boost::scoped_ptr<AudioRing> audioRing;
    mutable boost::mutex audioMutex;
    long long audioSamplesPlayed;
    mutable boost::mutex stateMutex;
    Status statusValue;
    std::string reason;
    bool looping;
    volatile bool stopRequested;
    bool seekRequested;
    double seekTarget;
    unsigned loops;
    boost::thread thread;
};

} // namespace Video
} // namespace RBX