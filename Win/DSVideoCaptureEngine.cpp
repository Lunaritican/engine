//this took me hours if not days to code :')
#include "stdafx.h"
#include "DSVideoCaptureEngine.h"
#include "rbx/Debug.h"
#include "util/FileSystem.h"
#include "GfxCore/Device.h"
#include "GfxCore/Framebuffer.h"
#include "V8DataModel/GuiService.h"
#include <timeapi.h>
#pragma comment(lib, "winmm.lib")
const double DSVideoCaptureEngine::AspectX = 16.0;
const double DSVideoCaptureEngine::AspectY  =  9.0;
DSVideoCaptureEngine::DSVideoCaptureEngine()
{
#if LIBAVFORMAT_VERSION_INT < AV_VERSION_INT(58, 9, 100)
    av_register_all();
#endif
}

DSVideoCaptureEngine::~DSVideoCaptureEngine()
{
    if (isRunning())
        stop();
}

bool DSVideoCaptureEngine::start(int cx, int cy, void* /*soundState*/)
{
    if (isRunning())
        return true;
    int ncx, ncy;
    getSquareSizes(cx, cy, ncx, ncy);
    if (!initFFmpeg(ncx, ncy))
        return false;
    captureWidth  = ncx;
    captureHeight = ncy;
    startTime = timeGetTime();
    lastFrameTime = 0;
    downloadBuf.resize(cx * cy * 4);
    stopEncoder.store(false);
    running.store(true);
    encodeThread = std::thread(&DSVideoCaptureEngine::encoderThreadFunc, this);
    return true;
}

bool DSVideoCaptureEngine::stop()
{
    if (!isRunning())
        return true;
    running.store(false);
    {
        std::lock_guard<std::mutex> lk(queueMutex);
        stopEncoder.store(true);
    }
    queueCv.notify_all();
    if (encodeThread.joinable())
        encodeThread.join();
    shutdownFFmpeg();
    downloadBuf.clear();
    return true;
}

void DSVideoCaptureEngine::pushNextFrame(void* device, Verb* cancelAction)
{
    if (!isRunning())
        return;
    LONG absTime = GetAbsoluteTime();
    if (absTime > MaxRecordTimeMs)
    {
        cancelAction->doIt(nullptr);
        return;
    }
    auto* graphicsDevice = static_cast<RBX::Graphics::Device*>(device);
    RBX::Graphics::Framebuffer* fb = graphicsDevice->getMainFramebuffer();
    if (!fb)
    {
        cancelAction->doIt(nullptr);
        return;
    }
    int bpp = 4;
    int cx = fb->getWidth();
    int cy = fb->getHeight();
    int ncx, ncy;
    getSquareSizes(cx, cy, ncx, ncy);
    if (ncx != captureWidth || ncy != captureHeight)
    {
        if (RBX::DataModel* dm = dynamic_cast<RBX::DataModel*>(cancelAction->getContainer()))
        {
            dm->submitTask([dm, cancelAction]() {
                RBX::GuiService* gs = RBX::ServiceProvider::find<RBX::GuiService>(dm);
                if (gs && !gs->notificationCallback.empty())
                {
                    gs->notificationCallback("Recording Stopped", "Client window resolution changed", [](){}, [](){});
                }
                cancelAction->doIt(nullptr);
            }, DataModelJob::Write);
        }
        return;
    }
    DWORD now = timeGetTime() - startTime;
    if ((int)(now - lastFrameTime) < targetFpsMs)
        return;
    {
        std::lock_guard<std::mutex> lk(queueMutex);
        if ((int)frameQueue.size() >= MaxQueueSize)
            return;
    }
    unsigned dataSize = bpp * cx * cy;
    if (downloadBuf.size() < dataSize)
        downloadBuf.resize(dataSize);
    fb->download(downloadBuf.data(), dataSize);
    RawFrame rf;
    rf.width = ncx;
    rf.height = ncy;
    rf.pts = now;
    rf.data.assign(ncx * ncy * bpp, 0);
    int padX = (ncx - cx) / 2;
    int padY = (ncy - cy) / 2;
    for (int row = 0; row < cy; ++row)
    {
        int srcRow  = cy - 1 - row;
        uint8_t* src = downloadBuf.data() + srcRow * cx * bpp;
        int dstRow   = padY + row;
        uint8_t* dst = rf.data.data() + (dstRow * ncx + padX) * bpp;
        for (int x = 0; x < cx; ++x)
        {
            dst[x * bpp + 0] = src[x * bpp + 2];
            dst[x * bpp + 1] = src[x * bpp + 1];
            dst[x * bpp + 2] = src[x * bpp + 0];
            dst[x * bpp + 3] = src[x * bpp + 3];
        }
    }
    lastFrameTime = now;
    {
        std::lock_guard<std::mutex> lk(queueMutex);
        frameQueue.push(std::move(rf));
    }
    queueCv.notify_one();
}

LONG DSVideoCaptureEngine::GetAbsoluteTime()
{
    return (LONG)(timeGetTime() - startTime);
}

bool DSVideoCaptureEngine::initFFmpeg(int cx, int cy)
{
    std::wstring wpath;
    if (!generateOutputPath(wpath))
        return false;
    outputPath = wpath;
    std::string path(wpath.begin(), wpath.end());
    int ret = avformat_alloc_output_context2(&fmtCtx, nullptr, "mp4", path.c_str());
    if (ret < 0 || !fmtCtx)
    {
        RBX::StandardOut::singleton()->printf(RBX::MESSAGE_ERROR, "avformat_alloc_output_context2 failed %d", ret);
        return false;
    }
    const AVCodec* codec = avcodec_find_encoder_by_name("libx264");
    if (!codec)
        codec = avcodec_find_encoder(AV_CODEC_ID_H264);
    if (!codec)
    {
        RBX::StandardOut::singleton()->printf(RBX::MESSAGE_ERROR, "H.264 encoder not found");
        goto fail;
    }
    videoStream = avformat_new_stream(fmtCtx, nullptr);
    if (!videoStream)
        goto fail;
    videoCtx = avcodec_alloc_context3(codec);
    if (!videoCtx)
        goto fail;
    videoCtx->codec_id = AV_CODEC_ID_H264;
    videoCtx->codec_type = AVMEDIA_TYPE_VIDEO;
    videoCtx->width = cx;
    videoCtx->height = cy;
    videoCtx->pix_fmt = AV_PIX_FMT_YUV420P;
    videoCtx->bit_rate = 2000000;
    videoCtx->time_base = { 1, 1000 };
    videoCtx->framerate = { 1000 / targetFpsMs, 1 };
    videoCtx->gop_size = 30;
    videoCtx->max_b_frames = 0;
    av_opt_set(videoCtx->priv_data, "preset", "veryfast", 0);
    av_opt_set(videoCtx->priv_data, "tune", "zerolatency", 0);
    av_opt_set(videoCtx->priv_data, "crf", "23", 0);
    if (fmtCtx->oformat->flags & AVFMT_GLOBALHEADER)
        videoCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    videoStream->time_base = videoCtx->time_base;
    ret = avcodec_open2(videoCtx, codec, nullptr);
    if (ret < 0)
    {
        RBX::StandardOut::singleton()->printf(RBX::MESSAGE_ERROR, "avcodec_open2 failed %d", ret);
        goto fail;
    }
    avcodec_parameters_from_context(videoStream->codecpar, videoCtx);
    yuvFrame = av_frame_alloc();
    if (!yuvFrame)
        goto fail;
    yuvFrame->format = AV_PIX_FMT_YUV420P;
    yuvFrame->width = cx;
    yuvFrame->height = cy;
    ret = av_frame_get_buffer(yuvFrame, 32);
    if (ret < 0)
        goto fail;
    swsCtx = sws_getContext(cx, cy, AV_PIX_FMT_RGBA, cx, cy, AV_PIX_FMT_YUV420P, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!swsCtx)
        goto fail;
    if (!(fmtCtx->oformat->flags & AVFMT_NOFILE))
    {
        ret = avio_open(&fmtCtx->pb, path.c_str(), AVIO_FLAG_WRITE);
        if (ret < 0)
        {
            RBX::StandardOut::singleton()->printf(RBX::MESSAGE_ERROR, "FFmpeg: avio_open failed %d", ret);
            goto fail;
        }
    }
    ret = avformat_write_header(fmtCtx, nullptr);
    if (ret < 0)
    {
        RBX::StandardOut::singleton()->printf(RBX::MESSAGE_ERROR, "FFmpeg: avformat_write_header failed %d", ret);
        goto fail;
    }
    return true;
fail:
    shutdownFFmpeg();
    return false;
}

void DSVideoCaptureEngine::shutdownFFmpeg()
{
    if (fmtCtx)
    {
        av_write_trailer(fmtCtx);
        if (!(fmtCtx->oformat->flags & AVFMT_NOFILE))
            avio_closep(&fmtCtx->pb);
        avformat_free_context(fmtCtx);
        fmtCtx = nullptr;
    }
    if (videoCtx)
    {
        avcodec_free_context(&videoCtx);
        videoCtx = nullptr;
    }
    if (yuvFrame)
    {
        av_frame_free(&yuvFrame);
        yuvFrame = nullptr;
    }
    if (swsCtx)
    {
        sws_freeContext(swsCtx);
        swsCtx = nullptr;
    }
    videoStream = nullptr;
    std::lock_guard<std::mutex> lk(queueMutex);
    while (!frameQueue.empty())
        frameQueue.pop();
}

void DSVideoCaptureEngine::encoderThreadFunc()
{
    while (true)
    {
        RawFrame rf;
        {
            std::unique_lock<std::mutex> lk(queueMutex);
            queueCv.wait(lk, [this]() {
                return !frameQueue.empty() || stopEncoder.load();
            });
            if (frameQueue.empty() && stopEncoder.load())
                break;
            if (frameQueue.empty())
                continue;
            rf = std::move(frameQueue.front());
            frameQueue.pop();
        }
        encodeFrame(rf);
    }
    flushEncoder();
}

void DSVideoCaptureEngine::encodeFrame(const RawFrame& rf)
{
    if (!videoCtx || !yuvFrame || !swsCtx)
        return;
    const uint8_t* srcSlice[1] = { rf.data.data() };
    int srcStride[1] = { rf.width * 4 };
    av_frame_make_writable(yuvFrame);
    sws_scale(swsCtx, srcSlice, srcStride, 0, rf.height, yuvFrame->data, yuvFrame->linesize);
    yuvFrame->pts = rf.pts;
    int ret = avcodec_send_frame(videoCtx, yuvFrame);
    if (ret < 0)
        return;
    AVPacket* pkt = av_packet_alloc();
    while (avcodec_receive_packet(videoCtx, pkt) == 0)
    {
        av_packet_rescale_ts(pkt, videoCtx->time_base, videoStream->time_base);
        pkt->stream_index = videoStream->index;
        av_interleaved_write_frame(fmtCtx, pkt);
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
}

void DSVideoCaptureEngine::flushEncoder()
{
    if (!videoCtx)
        return;
    avcodec_send_frame(videoCtx, nullptr);
    AVPacket* pkt = av_packet_alloc();
    while (avcodec_receive_packet(videoCtx, pkt) == 0)
    {
        av_packet_rescale_ts(pkt, videoCtx->time_base, videoStream->time_base);
        pkt->stream_index = videoStream->index;
        av_interleaved_write_frame(fmtCtx, pkt);
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
}

void DSVideoCaptureEngine::getSquareSizes(int cx, int cy, int& ncx, int& ncy)
{
    ncx = cx;
    ncy = cy;
    if ((double)cx / cy > AspectX / AspectY)
        ncy = (int)((AspectY / AspectX) * cx);
    else
        ncx = (int)((AspectX / AspectY) * cy);
    ncx += ncx % 2;
    ncy += ncy % 2;
}

bool DSVideoCaptureEngine::generateOutputPath(std::wstring& out)
{
    SYSTEMTIME t;
    ::GetLocalTime(&t);
    boost::filesystem::path folder = RBX::FileSystem::getUserDirectory(true, RBX::DirVideo);
    wchar_t name[MAX_PATH];
    _snwprintf_s(name, MAX_PATH, _TRUNCATE, L"LunarixVid-%d%02d%02d-%02d%02d%02d%01d.mp4", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds / 100);
    boost::filesystem::path path = folder / name;
    out = path.native();
    return true;
}