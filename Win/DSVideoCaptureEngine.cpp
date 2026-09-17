//this took me hours if not days to code :')
#include "stdafx.h"
#include "DSVideoCaptureEngine.h"
#include "rbx/Debug.h"
#include "util/FileSystem.h"
#include "GfxCore/Device.h"
#include "GfxCore/Framebuffer.h"
#include "V8DataModel/GuiService.h"
#include "V8DataModel/DataModel.h"
#include "V8DataModel/DataModelJob.h"
#include "v8tree/Verb.h"
#include <timeapi.h>
#include "fmod.h"
#include "fmod.hpp"
#pragma comment(lib, "winmm.lib")

const double DSVideoCaptureEngine::AspectX = 16.0;
const double DSVideoCaptureEngine::AspectY = 9.0;
static const int kAudioChannels = 2;
static const int kAudioSampleRate = 48000;

DSVideoCaptureEngine::DSVideoCaptureEngine()
    : fmtCtx(NULL)
    , videoCtx(NULL)
    , videoStream(NULL)
    , swsCtx(NULL)
    , yuvFrame(NULL)
    , captureWidth(0)
    , captureHeight(0)
    , targetFpsMs(0)
    , startTime(0)
    , lastFrameTime(0)
    , running(false)
    , stopEncoder(false)
    , audioStream(NULL)
    , audioCtx(NULL)
    , audioFrame(NULL)
    , swrCtx(NULL)
    , soundState(NULL)
    , audioDsp(NULL)
    , stopAudioCapture(false)
    , audioSamplesWritten(0)
    , audioInited(false)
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

bool DSVideoCaptureEngine::start(int cx, int cy, RBX::SoundState* soundStateIn)
{
    if (isRunning())
        return true;
    int ncx, ncy;
    getSquareSizes(cx, cy, ncx, ncy);
    if (!initFFmpeg(ncx, ncy))
        return false;
    captureWidth = ncx;
    captureHeight = ncy;
    startTime = timeGetTime();
    lastFrameTime = 0;
    downloadBuf.resize(cx * cy * 4);
    stopEncoder.store(false);
    running.store(true);
    encodeThread = std::thread(&DSVideoCaptureEngine::encoderThreadFunc, this);

    soundState = soundStateIn;
    audioInited = (soundState && soundState->enabledFunction()) ? initAudioCapture() : false;
    if (audioInited)
    {
        stopAudioCapture.store(false);
        audioSamplesWritten = 0;
        audioCaptureThread = std::thread(&DSVideoCaptureEngine::audioCaptureThreadFunc, this);
    }
    else
    {
        RBX::StandardOut::singleton()->printf(RBX::MESSAGE_WARNING, "Lunarix: client audio capture unavailable, recording video only");
    }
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

    if (audioInited)
    {
        stopAudioCapture.store(true);
        audioQueueCv.notify_all();
        if (audioCaptureThread.joinable())
            audioCaptureThread.join();
        shutdownAudioCapture();
        audioInited = false;
    }

    shutdownFFmpeg();
    downloadBuf.clear();
    return true;
}

bool DSVideoCaptureEngine::isRunning()
{
    return running.load();
}

void DSVideoCaptureEngine::setVideoQuality(int /*vq*/)
{
    //bitrate is fixed in initffmpeg
}

void DSVideoCaptureEngine::setTargetFps(int fps)
{
    targetFpsMs = (fps > 0) ? (1000 / fps) : 0;
}

std::string& DSVideoCaptureEngine::getFileName()
{
    outputPathNarrow.assign(outputPath.begin(), outputPath.end());
    return outputPathNarrow;
}

static void doNothingCallback() {}
static void cancelRecording(RBX::DataModel* dm, RBX::Verb* cancelAction)
{
    RBX::GuiService* gs = RBX::ServiceProvider::find<RBX::GuiService>(dm);
    if (gs && !gs->notificationCallback.empty())
    {
        gs->notificationCallback("Lunarix", "Recording Stopped because the window resolution changed", boost::bind(&doNothingCallback), boost::bind(&doNothingCallback));
    }
    cancelAction->doIt(NULL);
}

void DSVideoCaptureEngine::pushNextFrame(void* device, RBX::Verb* cancelAction)
{
    if (!isRunning())
        return;
    LONG absTime = GetAbsoluteTime();
    if (absTime > MaxRecordTimeMs)
    {
        cancelAction->doIt(NULL);
        return;
    }
    RBX::Graphics::Device* graphicsDevice = static_cast<RBX::Graphics::Device*>(device);
    RBX::Graphics::Framebuffer* fb = graphicsDevice->getMainFramebuffer();
    if (!fb)
    {
        cancelAction->doIt(NULL);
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
            dm->submitTask(boost::bind(&cancelRecording, dm, cancelAction), RBX::DataModelJob::Write);
        }
        return;
    }
    DWORD now = timeGetTime() - startTime;
    if (targetFpsMs > 0 && (int)(now - lastFrameTime) < targetFpsMs)
        return;
    if (now <= lastFrameTime)
        now = lastFrameTime + 1;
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
        uint8_t* src = downloadBuf.data() + row * cx * bpp;
        int dstRow = padY + row;
        uint8_t* dst = rf.data.data() + (dstRow * ncx + padX) * bpp;
        for (int x = 0; x < cx; ++x)
        {
            dst[x * bpp + 0] = src[x * bpp + 0];
            dst[x * bpp + 1] = src[x * bpp + 1];
            dst[x * bpp + 2] = src[x * bpp + 2];
            dst[x * bpp + 3] = src[x * bpp + 3];
        }
    }
    lastFrameTime = now;
    {
        std::lock_guard<std::mutex> lk(queueMutex);
        frameQueue.push(rf);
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
    int ret = avformat_alloc_output_context2(&fmtCtx, NULL, "mp4", path.c_str());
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
    videoStream = avformat_new_stream(fmtCtx, NULL);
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
    videoCtx->gop_size = 30;
    videoCtx->max_b_frames = 0;
    {
        AVRational tb = {1, 1000};
        videoCtx->time_base = tb;
        int hintFps = (targetFpsMs > 0) ? (1000 / targetFpsMs) : 60;
        AVRational fr = { hintFps, 1 };
        videoCtx->framerate = fr;
    }
    av_opt_set(videoCtx->priv_data, "preset", "veryfast", 0);
    av_opt_set(videoCtx->priv_data, "tune", "zerolatency", 0);
    av_opt_set(videoCtx->priv_data, "crf", "23", 0);
    if (fmtCtx->oformat->flags & AVFMT_GLOBALHEADER)
        videoCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    {
        AVRational stb = {1, 1000};
        videoStream->time_base = stb;
    }
    ret = avcodec_open2(videoCtx, codec, NULL);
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
    swsCtx = sws_getContext(cx, cy, AV_PIX_FMT_BGRA, cx, cy, AV_PIX_FMT_YUV420P, SWS_BILINEAR, NULL, NULL, NULL);
    if (!swsCtx)
        goto fail;
    if (!(fmtCtx->oformat->flags & AVFMT_NOFILE))
    {
        ret = avio_open(&fmtCtx->pb, path.c_str(), AVIO_FLAG_WRITE);
        if (ret < 0)
        {
            RBX::StandardOut::singleton()->printf(RBX::MESSAGE_ERROR, "avio_open failed %d", ret);
            goto fail;
        }
    }
    headerWritten = false;
    return true;
fail:
    shutdownFFmpeg();
    return false;
}

bool DSVideoCaptureEngine::finalizeHeader()
{
    if (headerWritten)
        return true;
    int ret = avformat_write_header(fmtCtx, NULL);
    if (ret < 0)
    {
        RBX::StandardOut::singleton()->printf(RBX::MESSAGE_ERROR, "avformat_write_header failed %d", ret);
        return false;
    }
    headerWritten = true;
    return true;
}

void DSVideoCaptureEngine::shutdownFFmpeg()
{
    if (fmtCtx)
    {
        if (headerWritten)
            av_write_trailer(fmtCtx);
        if (!(fmtCtx->oformat->flags & AVFMT_NOFILE))
            avio_closep(&fmtCtx->pb);
        avformat_free_context(fmtCtx);
        fmtCtx = NULL;
    }
    if (videoCtx)
    {
        avcodec_free_context(&videoCtx);
        videoCtx = NULL;
    }
    if (yuvFrame)
    {
        av_frame_free(&yuvFrame);
        yuvFrame = NULL;
    }
    if (swsCtx)
    {
        sws_freeContext(swsCtx);
        swsCtx = NULL;
    }
    if (audioCtx)
    {
        avcodec_free_context(&audioCtx);
        audioCtx = NULL;
    }
    if (audioFrame)
    {
        av_frame_free(&audioFrame);
        audioFrame = NULL;
    }
    if (swrCtx)
    {
        swr_free(&swrCtx);
        swrCtx = NULL;
    }
    videoStream = NULL;
    audioStream = NULL;
    headerWritten = false;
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
            rf = frameQueue.front();
            frameQueue.pop();
        }
        if (!headerWritten)
            finalizeHeader();
        encodeFrame(rf);
    }
    flushEncoder();
}

void DSVideoCaptureEngine::encodeFrame(const RawFrame& rf)
{
    if (!videoCtx || !yuvFrame || !swsCtx || !headerWritten)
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
        {
            std::lock_guard<std::mutex> wlk(writeMutex);
            av_interleaved_write_frame(fmtCtx, pkt);
        }
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
}

void DSVideoCaptureEngine::flushEncoder()
{
    if (!videoCtx || !headerWritten)
        return;
    avcodec_send_frame(videoCtx, NULL);
    AVPacket* pkt = av_packet_alloc();
    while (avcodec_receive_packet(videoCtx, pkt) == 0)
    {
        av_packet_rescale_ts(pkt, videoCtx->time_base, videoStream->time_base);
        pkt->stream_index = videoStream->index;
        {
            std::lock_guard<std::mutex> wlk(writeMutex);
            av_interleaved_write_frame(fmtCtx, pkt);
        }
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

bool DSVideoCaptureEngine::initAudioCapture()
{
    if (!soundState)
        return false;

    if (!initAudioEncoder())
        return false;

    FMOD_DSP_DESCRIPTION dspdesc;
    memset(&dspdesc, 0, sizeof(FMOD_DSP_DESCRIPTION));
    strncpy_s(dspdesc.name, sizeof(dspdesc.name) / sizeof(dspdesc.name[0]), "SCRBX", sizeof(dspdesc.name) / sizeof(dspdesc.name[0]));
    dspdesc.read = audioGrabber;
    dspdesc.userdata = (void*)this;

    audioDsp = soundState->createDSPFunction(dspdesc);
    if (!audioDsp)
        return false;

    return true;
}

bool DSVideoCaptureEngine::initAudioEncoder()
{
    const AVCodec* aacCodec = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (!aacCodec)
        return false;

    audioStream = avformat_new_stream(fmtCtx, NULL);
    if (!audioStream)
        return false;

    audioCtx = avcodec_alloc_context3(aacCodec);
    if (!audioCtx)
        return false;

    audioCtx->channel_layout = AV_CH_LAYOUT_STEREO;
    audioCtx->channels = kAudioChannels;
    audioCtx->sample_rate = kAudioSampleRate;
    audioCtx->sample_fmt = AV_SAMPLE_FMT_FLTP;
    audioCtx->bit_rate = 128000;

    AVRational atb = { 1, audioCtx->sample_rate };
    audioCtx->time_base = atb;

    if (fmtCtx->oformat->flags & AVFMT_GLOBALHEADER)
        audioCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

    int ret = avcodec_open2(audioCtx, aacCodec, NULL);
    if (ret < 0)
        return false;

    ret = avcodec_parameters_from_context(audioStream->codecpar, audioCtx);
    if (ret < 0)
        return false;

    audioStream->time_base = audioCtx->time_base;

    swrCtx = swr_alloc();
    if (!swrCtx)
        return false;

    av_opt_set_int(swrCtx, "in_channel_layout", AV_CH_LAYOUT_STEREO, 0);
    av_opt_set_int(swrCtx, "out_channel_layout", AV_CH_LAYOUT_STEREO, 0);
    av_opt_set_int(swrCtx, "in_channel_count", kAudioChannels, 0);
    av_opt_set_int(swrCtx, "out_channel_count", kAudioChannels, 0);
    av_opt_set_int(swrCtx, "in_sample_rate", audioCtx->sample_rate, 0);
    av_opt_set_int(swrCtx, "out_sample_rate", audioCtx->sample_rate, 0);
    av_opt_set_sample_fmt(swrCtx, "in_sample_fmt", AV_SAMPLE_FMT_FLT, 0);
    av_opt_set_sample_fmt(swrCtx, "out_sample_fmt", AV_SAMPLE_FMT_FLTP, 0);

    ret = swr_init(swrCtx);
    if (ret < 0)
        return false;

    audioFrame = av_frame_alloc();
    if (!audioFrame)
        return false;

    audioFrame->format = AV_SAMPLE_FMT_FLTP;
    audioFrame->channel_layout = AV_CH_LAYOUT_STEREO;
    audioFrame->channels = kAudioChannels;
    audioFrame->sample_rate = audioCtx->sample_rate;
    audioFrame->nb_samples = (audioCtx->frame_size > 0) ? audioCtx->frame_size : 1024;

    ret = av_frame_get_buffer(audioFrame, 0);
    if (ret < 0)
        return false;

    return true;
}

void DSVideoCaptureEngine::shutdownAudioCapture()
{
    if (audioDsp)
    {
        audioDsp->setBypass(true);
        audioDsp->release();
        audioDsp = NULL;
    }
    std::lock_guard<std::mutex> lk(audioQueueMutex);
    while (!audioQueue.empty())
        audioQueue.pop();
}

FMOD_RESULT F_CALLBACK DSVideoCaptureEngine::audioGrabber(FMOD_DSP_STATE* dsp_state, float* inbuffer, float* outbuffer, unsigned int length, int inchannels, int* outchannels)
{
    FMOD::DSP* dsp = (FMOD::DSP*)dsp_state->instance;
    void* userdata = NULL;
    dsp->getUserData((void**)&userdata);
    DSVideoCaptureEngine* engine = (DSVideoCaptureEngine*)userdata;

    RBXASSERT(inchannels == *outchannels);
    for (unsigned int i = 0; i < length * (unsigned int)(*outchannels); ++i)
        outbuffer[i] = inbuffer[i];

    if (engine && !engine->stopAudioCapture.load())
    {
        RawAudioChunk chunk;
        chunk.frameCount = length;
        chunk.pts = engine->audioSamplesWritten;

        size_t floatCount = (size_t)length * kAudioChannels;
        size_t bytes = floatCount * sizeof(float);
        chunk.data.resize(bytes);
        memcpy(chunk.data.data(), inbuffer, bytes);

        engine->audioSamplesWritten += length;

        {
            std::lock_guard<std::mutex> lk(engine->audioQueueMutex);
            engine->audioQueue.push(std::move(chunk));
        }
        engine->audioQueueCv.notify_one();
    }

    return FMOD_OK;
}

void DSVideoCaptureEngine::audioCaptureThreadFunc()
{
    while (true)
    {
        RawAudioChunk chunk;
        {
            std::unique_lock<std::mutex> lk(audioQueueMutex);
            audioQueueCv.wait(lk, [this]() {
                return !audioQueue.empty() || stopAudioCapture.load();
            });
            if (audioQueue.empty() && stopAudioCapture.load())
                break;
            if (audioQueue.empty())
                continue;
            chunk = std::move(audioQueue.front());
            audioQueue.pop();
        }
        encodeAudioChunk(chunk);
    }
    flushAudioEncoder();
}

void DSVideoCaptureEngine::encodeAudioChunk(const RawAudioChunk& chunk)
{
    if (!audioCtx || !audioFrame || !swrCtx || !headerWritten)
        return;

    const uint8_t* inData[1] = { chunk.data.data() };
    av_frame_make_writable(audioFrame);

    int converted = swr_convert(swrCtx, audioFrame->data, audioFrame->nb_samples,
        inData, (int)chunk.frameCount);
    if (converted <= 0)
        return;

    audioFrame->pts = chunk.pts;

    int ret = avcodec_send_frame(audioCtx, audioFrame);
    if (ret < 0)
        return;

    AVPacket* pkt = av_packet_alloc();
    while (avcodec_receive_packet(audioCtx, pkt) == 0)
    {
        av_packet_rescale_ts(pkt, audioCtx->time_base, audioStream->time_base);
        pkt->stream_index = audioStream->index;
        {
            std::lock_guard<std::mutex> wlk(writeMutex);
            av_interleaved_write_frame(fmtCtx, pkt);
        }
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
}

void DSVideoCaptureEngine::flushAudioEncoder()
{
    if (!audioCtx || !headerWritten)
        return;
    avcodec_send_frame(audioCtx, NULL);
    AVPacket* pkt = av_packet_alloc();
    while (avcodec_receive_packet(audioCtx, pkt) == 0)
    {
        av_packet_rescale_ts(pkt, audioCtx->time_base, audioStream->time_base);
        pkt->stream_index = audioStream->index;
        {
            std::lock_guard<std::mutex> wlk(writeMutex);
            av_interleaved_write_frame(fmtCtx, pkt);
        }
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
}