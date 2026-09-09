#pragma once
#include <string>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

namespace RBX {
    namespace Graphics {
        class Device;
        class Framebuffer;
    }
    class DataModel;
}

class Verb;

class DSVideoCaptureEngine
{
public:
    DSVideoCaptureEngine();
    ~DSVideoCaptureEngine();
    bool start(int cx, int cy, void* soundState);
    bool stop();
    bool isRunning() const { return running.load(); }
    void pushNextFrame(void* device, Verb* cancelAction);
    LONG GetAbsoluteTime();
    const std::wstring& getOutputPath() const { return outputPath; }

private:
    AVFormatContext* fmtCtx = nullptr;
    AVCodecContext* videoCtx = nullptr;
    AVStream* videoStream = nullptr;
    SwsContext* swsCtx = nullptr;
    AVFrame* yuvFrame = nullptr;
    struct RawFrame {
        std::vector<uint8_t> data;
        int width, height;
        int64_t pts;
    };
    std::queue<RawFrame> frameQueue;
    std::mutex queueMutex;
    std::condition_variable queueCv;
    std::thread encodeThread;
    std::atomic<bool> running { false };
    std::atomic<bool> stopEncoder { false };
    int captureWidth = 0;
    int captureHeight = 0;
    int targetFpsMs = 33;
    DWORD startTime = 0;
    DWORD lastFrameTime = 0;
    static const int MaxQueueSize = 5;
    static const int MaxRecordTimeMs = 14 * 60 * 1000;
    std::wstring outputPath;
    std::vector<uint8_t> downloadBuf;
    bool initFFmpeg(int cx, int cy);
    void shutdownFFmpeg();
    void encoderThreadFunc();
    void encodeFrame(const RawFrame& f);
    void flushEncoder();
    bool generateOutputPath(std::wstring& out);
    void getSquareSizes(int cx, int cy, int& ncx, int& ncy);
    static const double AspectX;
    static const double AspectY;
};