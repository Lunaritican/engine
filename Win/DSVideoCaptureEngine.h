#pragma once
#include <string>
#include <vector>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include "VideoControl.h"
#include "fmod.h"
#include "fmod.hpp"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/channel_layout.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
}

namespace RBX {
    namespace Graphics {
        class Device;
        class Framebuffer;
    }
    class DataModel;
    class Verb;
    struct SoundState;
}

class DSVideoCaptureEngine : public RBX::IVideoCapture {
public:
    DSVideoCaptureEngine();
    virtual ~DSVideoCaptureEngine();
    virtual bool start(int cx, int cy, RBX::SoundState* soundState);
    virtual bool stop();
    virtual bool isRunning();
    virtual void setVideoQuality(int vq);
    virtual void setTargetFps(int fps);
    virtual void pushNextFrame(void* device, RBX::Verb* cancelAction);
    virtual std::string& getFileName();
    LONG GetAbsoluteTime();

private:
    AVFormatContext* fmtCtx;
    AVCodecContext* videoCtx;
    AVStream* videoStream;
    SwsContext* swsCtx;
    AVFrame* yuvFrame;
    struct RawFrame {
        std::vector<uint8_t> data;
        int width, height;
        int64_t pts;
    };
    std::queue<RawFrame> frameQueue;
    std::mutex queueMutex;
    std::condition_variable queueCv;
    std::thread encodeThread;
    std::atomic<bool> running;
    std::atomic<bool> stopEncoder;
    int captureWidth;
    int captureHeight;
    int targetFpsMs;
    DWORD startTime;
    DWORD lastFrameTime;
    static const int MaxQueueSize = 5;
    static const int MaxRecordTimeMs = 14 * 60 * 1000;
    std::wstring outputPath;
    std::string outputPathNarrow;
    std::vector<uint8_t> downloadBuf;
    bool headerWritten;
    std::mutex writeMutex;
    bool initFFmpeg(int cx, int cy);
    void shutdownFFmpeg();
    bool finalizeHeader();
    void encoderThreadFunc();
    void encodeFrame(const RawFrame& f);
    void flushEncoder();
    bool generateOutputPath(std::wstring& out);
    void getSquareSizes(int cx, int cy, int& ncx, int& ncy);
    static const double AspectX;
    static const double AspectY;
    AVStream* audioStream;
    AVCodecContext* audioCtx;
    AVFrame* audioFrame;
    SwrContext* swrCtx;
    RBX::SoundState* soundState;
    FMOD::DSP* audioDsp;
    struct RawAudioChunk {
        std::vector<uint8_t> data;
        unsigned int frameCount;
        int64_t pts;
    };
    std::queue<RawAudioChunk> audioQueue;
    std::mutex audioQueueMutex;
    std::condition_variable audioQueueCv;
    std::thread audioCaptureThread;
    std::atomic<bool> stopAudioCapture;
    int64_t audioSamplesWritten;
    bool audioInited;
    bool initAudioCapture();
    bool initAudioEncoder();
    void shutdownAudioCapture();
    void audioCaptureThreadFunc();
    void encodeAudioChunk(const RawAudioChunk& chunk);
    void flushAudioEncoder();
    static FMOD_RESULT F_CALLBACK audioGrabber(FMOD_DSP_STATE* dsp_state, float* inbuffer, float* outbuffer, unsigned int length, int inchannels, int* outchannels);
};