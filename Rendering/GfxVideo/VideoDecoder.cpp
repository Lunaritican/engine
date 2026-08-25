/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#include "gfxvideo/VideoDecoder.h"
#include "gfxvideo/FFmpegLoader.h"
#include <vector>
#include <boost/bind.hpp>
#include <boost/date_time/posix_time/posix_time_types.hpp>
#include <string.h>

namespace RBX {
namespace Video {

namespace {
const enum AVSampleFormat kOutSampleFormat = AV_SAMPLE_FMT_FLT;
const enum AVPixelFormat kOutPixelFormat = AV_PIX_FMT_RGBA;
// how long the decode loop parks when the frame queue is full
const int kBackpressureWaitMs = 50;
AVRational makeRational(int num, int den)
{
    AVRational r;
    r.num = num;
    r.den = den;
    return r;
}

std::string ffErr(FFmpegLoader& ff, int code)
{
    char buf[256];
    if (ff.fp_av_strerror(code, buf, sizeof(buf)) < 0)
        return "unknown ffmpeg error";
    buf[sizeof(buf) - 1] = '\0';
    return std::string(buf);
}

} // anonymous namespace

VideoDecoder::VideoDecoder(const boost::shared_ptr<FrameBufferPool>& pool, VideoClock* clock)
    : pool(pool)
    , clock(clock)
    , formatCtx(0)
    , videoCtx(0)
    , audioCtx(0)
    , swsCtx(0)
    , swrCtx(0)
    , videoStreamIndex(-1)
    , audioStreamIndex(-1)
    , vWidth(0)
    , vHeight(0)
    , vDuration(0.0)
    , videoTimeBase(0.0)
    , audioTimeBase(0.0)
    , aChannels(0)
    , aSampleRate(0)
    , maxQueuedFrames(4)
    , audioSamplesPlayed(0)
    , statusValue(Status_Idle)
    , looping(false)
    , stopRequested(false)
    , seekRequested(false)
    , seekTarget(0.0)
    , loops(0)
{
}

VideoDecoder::~VideoDecoder()
{
    stopRequested = true;
    queueNotFull.notify_all();
    if (thread.joinable())
        thread.join();
    FFmpegLoader& ff = FFmpegLoader::singleton();
    if (ff.isAvailable()) {
        if (swsCtx) ff.fp_sws_freeContext(swsCtx);
        if (swrCtx) ff.fp_swr_free(&swrCtx);
        if (videoCtx) ff.fp_avcodec_free_context(&videoCtx);
        if (audioCtx) ff.fp_avcodec_free_context(&audioCtx);
        if (formatCtx) {
            ff.fp_avformat_close_input(&formatCtx);
        }
    }
}

bool VideoDecoder::open(const boost::shared_ptr<const std::string>& mp4Bytes, const Limits& limits)
{
    setStatus(Status_Opening);
    FFmpegLoader& ff = FFmpegLoader::singleton();
    if (!ff.isAvailable()) {
        fail("ffmpeg unavailable: " + ff.unavailableReason());
        return false;
    }
    if (!mp4Bytes || mp4Bytes->empty()) {
        fail("empty media");
        return false;
    }
    if (mp4Bytes->size() > limits.maxBytes) {
        fail("media exceeds size limit");
        return false;
    }
    io.reset(new MemoryIO());
    if (!io->open(mp4Bytes)) {
        fail("could not wrap media buffer");
        return false;
    }
    formatCtx = ff.fp_avformat_alloc_context();
    if (!formatCtx) {
        fail("avformat_alloc_context failed");
        return false;
    }
    formatCtx->pb = io->context();
    formatCtx->flags |= AVFMT_FLAG_CUSTOM_IO;
    ff_const59 AVInputFormat* mov = ff.fp_av_find_input_format("mov,mp4,m4a,3gp,3g2,mj2");
    if (!mov)
        mov = ff.fp_av_find_input_format("mp4");
    int rc = ff.fp_avformat_open_input(&formatCtx, "", mov, 0);
    if (rc < 0) {
        fail("avformat_open_input: " + ffErr(ff, rc));
        formatCtx = 0;
        return false;
    }
    rc = ff.fp_avformat_find_stream_info(formatCtx, 0);
    if (rc < 0) {
        fail("avformat_find_stream_info: " + ffErr(ff, rc));
        return false;
    }
    if (!probeAndValidate(limits))
        return false;
    if (!openVideoCodec())
        return false;
    if (audioStreamIndex >= 0) {
        if (!openAudioCodec()) {
            audioStreamIndex = -1;
            aChannels = 0;
            aSampleRate = 0;
        }
    }
    clock->setHasAudio(audioStreamIndex >= 0);
    if (audioStreamIndex >= 0) {
        const size_t ringSamples = static_cast<size_t>(aSampleRate) * static_cast<size_t>(aChannels) / 2;
        audioRing.reset(new AudioRing(ringSamples ? ringSamples : 1));
    }
    setStatus(Status_Playing);
    stopRequested = false;
    thread = boost::thread(boost::bind(&VideoDecoder::threadMain, this));
    return true;
}

bool VideoDecoder::probeAndValidate(const Limits& limits)
{
    videoStreamIndex = -1;
    audioStreamIndex = -1;
    for (unsigned i = 0; i < formatCtx->nb_streams; ++i) {
        AVStream* stream = formatCtx->streams[i];
        const AVCodecParameters* par = stream->codecpar;
        if (par->codec_type == AVMEDIA_TYPE_VIDEO && videoStreamIndex < 0) {
            if (par->codec_id != AV_CODEC_ID_H264) {
                fail("video stream is not H.264");
                return false;
            }
            videoStreamIndex = static_cast<int>(i);
            vWidth = par->width;
            vHeight = par->height;
            videoTimeBase = static_cast<double>(stream->time_base.num) / static_cast<double>(stream->time_base.den);
        } else if (par->codec_type == AVMEDIA_TYPE_AUDIO && audioStreamIndex < 0) {
            if (par->codec_id == AV_CODEC_ID_AAC) {
                audioStreamIndex = static_cast<int>(i);
                aChannels = par->channels;
                aSampleRate = par->sample_rate;
                audioTimeBase = static_cast<double>(stream->time_base.num) / static_cast<double>(stream->time_base.den);
            }
        }
    }
    if (videoStreamIndex < 0) {
        fail("no H.264 video stream found");
        return false;
    }
    if (vWidth <= 0 || vHeight <= 0 || vWidth > limits.maxWidth || vHeight > limits.maxHeight) {
        fail("video dimensions out of range");
        return false;
    }
    if (videoTimeBase <= 0.0) {
        fail("video stream has no usable time base");
        return false;
    }
    if (formatCtx->duration > 0) {
        vDuration = static_cast<double>(formatCtx->duration) / static_cast<double>(AV_TIME_BASE);
        if (vDuration > limits.maxDurationSeconds) {
            fail("duration exceeds limit");
            return false;
        }
    } else {
        vDuration = 0.0;
    }
    AVStream* vstream = formatCtx->streams[videoStreamIndex];
    if (vstream->avg_frame_rate.den > 0) {
        const double fps = static_cast<double>(vstream->avg_frame_rate.num) / static_cast<double>(vstream->avg_frame_rate.den);
        if (fps > limits.maxFps) {
            fail("frame rate exceeds limit");
            return false;
        }
    }
    if (audioStreamIndex >= 0) {
        if (aChannels <= 0 || aChannels > 8 || aSampleRate < 8000 || aSampleRate > 192000) {
            audioStreamIndex = -1;
            aChannels = 0;
            aSampleRate = 0;
        }
    }
    return true;
}

bool VideoDecoder::openVideoCodec()
{
    FFmpegLoader& ff = FFmpegLoader::singleton();
    AVStream* stream = formatCtx->streams[videoStreamIndex];
    AVCodec* decoder = ff.fp_avcodec_find_decoder(AV_CODEC_ID_H264);
    if (!decoder) {
        fail("H.264 decoder not available in this ffmpeg build");
        return false;
    }
    videoCtx = ff.fp_avcodec_alloc_context3(decoder);
    if (!videoCtx) {
        fail("avcodec_alloc_context3 (video) failed");
        return false;
    }
    int rc = ff.fp_avcodec_parameters_to_context(videoCtx, stream->codecpar);
    if (rc < 0) {
        fail("avcodec_parameters_to_context (video): " + ffErr(ff, rc));
        return false;
    }
    rc = ff.fp_avcodec_open2(videoCtx, decoder, 0);
    if (rc < 0) {
        fail("avcodec_open2 (video): " + ffErr(ff, rc));
        return false;
    }
    swsCtx = ff.fp_sws_getContext(vWidth, vHeight, videoCtx->pix_fmt, vWidth, vHeight, kOutPixelFormat, SWS_BILINEAR, 0, 0, 0);
    if (!swsCtx) {
        fail("sws_getContext failed");
        return false;
    }
    return true;
}

bool VideoDecoder::openAudioCodec()
{
    FFmpegLoader& ff = FFmpegLoader::singleton();
    AVStream* stream = formatCtx->streams[audioStreamIndex];
    AVCodec* decoder = ff.fp_avcodec_find_decoder(AV_CODEC_ID_AAC);
    if (!decoder)
        return false;
    audioCtx = ff.fp_avcodec_alloc_context3(decoder);
    if (!audioCtx)
        return false;
    if (ff.fp_avcodec_parameters_to_context(audioCtx, stream->codecpar) < 0)
        return false;
    if (ff.fp_avcodec_open2(audioCtx, decoder, 0) < 0)
        return false;
    const int64_t layout = ff.fp_av_get_default_channel_layout(aChannels);
    swrCtx = ff.fp_swr_alloc();
    if (!swrCtx)
        return false;
    ff.fp_av_opt_set_int(swrCtx, "in_channel_layout", layout, 0);
    ff.fp_av_opt_set_int(swrCtx, "out_channel_layout", layout, 0);
    ff.fp_av_opt_set_int(swrCtx, "in_sample_rate", aSampleRate, 0);
    ff.fp_av_opt_set_int(swrCtx, "out_sample_rate", aSampleRate, 0);
    ff.fp_av_opt_set_int(swrCtx, "in_sample_fmt", audioCtx->sample_fmt, 0);
    ff.fp_av_opt_set_int(swrCtx, "out_sample_fmt", kOutSampleFormat, 0);
    if (ff.fp_swr_init(swrCtx) < 0)
        return false;
    return true;
}

void VideoDecoder::threadMain()
{
    FFmpegLoader& ff = FFmpegLoader::singleton();
    AVPacket* packet = ff.fp_av_packet_alloc();
    AVFrame* frame = ff.fp_av_frame_alloc();
    if (!packet || !frame) {
        if (packet) ff.fp_av_packet_free(&packet);
        if (frame) ff.fp_av_frame_free(&frame);
        fail("failed to allocate decode scratch");
        return;
    }
    bool eof = false;
    bool producedAnyFrame = false;
    while (!stopRequested) {
        {
            bool doSeek = false;
            double target = 0.0;
            {
                boost::mutex::scoped_lock lock(stateMutex);
                if (seekRequested) {
                    doSeek = true;
                    target = seekTarget;
                    seekRequested = false;
                }
            }
            if (doSeek) {
                performSeek(target);
                eof = false;
            }
        }
        {
            boost::mutex::scoped_lock lock(queueMutex);
            while (frameQueue.size() >= maxQueuedFrames && !stopRequested)
                queueNotFull.timed_wait(lock, boost::posix_time::milliseconds(kBackpressureWaitMs));
        }
        if (stopRequested)
            break;
        if (!eof) {
            const int rc = ff.fp_av_read_frame(formatCtx, packet);
            if (rc < 0) {
                eof = true;
            } else {
                if (packet->stream_index == videoStreamIndex) {
                    if (ff.fp_avcodec_send_packet(videoCtx, packet) >= 0) {
                        while (ff.fp_avcodec_receive_frame(videoCtx, frame) >= 0) {
                            pushVideoFrame(frame);
                            producedAnyFrame = true;
                            ff.fp_av_frame_unref(frame);
                        }
                    }
                } else if (audioStreamIndex >= 0 && packet->stream_index == audioStreamIndex) {
                    if (ff.fp_avcodec_send_packet(audioCtx, packet) >= 0) {
                        while (ff.fp_avcodec_receive_frame(audioCtx, frame) >= 0) {
                            pushAudioFrame(frame);
                            ff.fp_av_frame_unref(frame);
                        }
                    }
                }
                ff.fp_av_packet_unref(packet);
                continue;
            }
        }
        ff.fp_avcodec_send_packet(videoCtx, 0);
        while (ff.fp_avcodec_receive_frame(videoCtx, frame) >= 0) {
            pushVideoFrame(frame);
            producedAnyFrame = true;
            ff.fp_av_frame_unref(frame);
        }
        if (audioCtx) {
            ff.fp_avcodec_send_packet(audioCtx, 0);
            while (ff.fp_avcodec_receive_frame(audioCtx, frame) >= 0) {
                pushAudioFrame(frame);
                ff.fp_av_frame_unref(frame);
            }
        }
        if (!producedAnyFrame) {
            fail("no decodable frames (truncated or corrupt media)");
            break;
        }
        bool shouldLoop;
        {
            boost::mutex::scoped_lock lock(stateMutex);
            shouldLoop = looping;
        }
        if (!shouldLoop) {
            setStatus(Status_Ended);
            break;
        }
        performSeek(0.0);
        eof = false;
        {
            boost::mutex::scoped_lock lock(stateMutex);
            ++loops;
        }
    }
    ff.fp_av_packet_free(&packet);
    ff.fp_av_frame_free(&frame);
}

void VideoDecoder::performSeek(double targetSeconds)
{
    FFmpegLoader& ff = FFmpegLoader::singleton();
    if (!ff.isAvailable() || !formatCtx || videoStreamIndex < 0)
        return;
    if (targetSeconds < 0.0)
        targetSeconds = 0.0;
    const AVStream* vstream = formatCtx->streams[videoStreamIndex];
    const int64_t ts = ff.fp_av_rescale_q(static_cast<int64_t>(targetSeconds * AV_TIME_BASE), makeRational(1, AV_TIME_BASE), vstream->time_base);
    ff.fp_av_seek_frame(formatCtx, videoStreamIndex, ts, AVSEEK_FLAG_BACKWARD);
    ff.fp_avcodec_flush_buffers(videoCtx);
    if (audioCtx)
        ff.fp_avcodec_flush_buffers(audioCtx);
    {
        boost::mutex::scoped_lock lock(queueMutex);
        frameQueue.clear();
    }
    if (audioRing)
        audioRing->clear();
    {
        boost::mutex::scoped_lock lock(audioMutex);
        audioSamplesPlayed = static_cast<long long>(targetSeconds * aSampleRate);
    }
    clock->seek(targetSeconds);
}

void VideoDecoder::pushVideoFrame(AVFrame* decoded)
{
    FFmpegLoader& ff = FFmpegLoader::singleton();
    int64_t ts = decoded->best_effort_timestamp;
    if (ts == AV_NOPTS_VALUE)
        ts = decoded->pts;
    const double pts = (ts == AV_NOPTS_VALUE) ? 0.0 : (static_cast<double>(ts) * videoTimeBase);
    FrameBufferPool::BufferRef buffer = pool->rent(vWidth, vHeight);
    if (!buffer) {
        return;
    }
    buffer->pts = pts;
    buffer->generation = clock->generation();
    uint8_t* dstData[4] = { buffer->data, 0, 0, 0 };
    int dstLinesize[4] = { buffer->stride, 0, 0, 0 };
    ff.fp_sws_scale(swsCtx, decoded->data, decoded->linesize, 0, vHeight, dstData, dstLinesize);
    boost::mutex::scoped_lock lock(queueMutex);
    frameQueue.push_back(buffer);
}

void VideoDecoder::pushAudioFrame(AVFrame* decoded)
{
    if (!audioRing || !swrCtx)
        return;
    FFmpegLoader& ff = FFmpegLoader::singleton();
    const int inSamples = decoded->nb_samples;
    if (inSamples <= 0)
        return;
    const int maxOut = inSamples;
    const size_t floats = static_cast<size_t>(maxOut) * static_cast<size_t>(aChannels);
    std::vector<float> interleaved(floats);
    uint8_t* outPlanes[1] = { reinterpret_cast<uint8_t*>(&interleaved[0]) };
    const int converted = ff.fp_swr_convert(swrCtx, outPlanes, maxOut, (const uint8_t**)decoded->data, inSamples);
    if (converted <= 0)
        return;
    const size_t producedFloats = static_cast<size_t>(converted) * static_cast<size_t>(aChannels);
    audioRing->write(&interleaved[0], producedFloats);
}

FrameBufferPool::BufferRef VideoDecoder::takeFrameLocked(double atSeconds)
{
    const unsigned currentGeneration = clock->generation();
    FrameBufferPool::BufferRef chosen;
    while (!frameQueue.empty()) {
        FrameBufferPool::BufferRef& front = frameQueue.front();
        if (front->generation != currentGeneration) {
            frameQueue.pop_front();
            continue;
        }
        if (front->pts <= atSeconds + 1e-4) {
            chosen = front;
            frameQueue.pop_front();
        } else {
            break;
        }
    }
    return chosen;
}

FrameBufferPool::BufferRef VideoDecoder::acquireFrameForTime(double atSeconds)
{
    FrameBufferPool::BufferRef frame;
    {
        boost::mutex::scoped_lock lock(queueMutex);
        frame = takeFrameLocked(atSeconds);
    }
    queueNotFull.notify_one();
    return frame;
}

size_t VideoDecoder::readAudio(float* dst, size_t sampleCount)
{
    if (!audioRing)
        return 0;
    const size_t real = audioRing->readOrSilence(dst, sampleCount);
    if (aChannels > 0 && aSampleRate > 0) {
        boost::mutex::scoped_lock lock(audioMutex);
        audioSamplesPlayed += static_cast<long long>(real / static_cast<size_t>(aChannels));
        const double playedSeconds = static_cast<double>(audioSamplesPlayed) / static_cast<double>(aSampleRate);
        clock->setAudioClock(playedSeconds);
    }
    return real;
}

void VideoDecoder::seek(double targetSeconds)
{
    if (targetSeconds < 0.0)
        targetSeconds = 0.0;
    {
        boost::mutex::scoped_lock lock(stateMutex);
        seekRequested = true;
        seekTarget = targetSeconds;
    }
    clock->seek(targetSeconds);
    {
        boost::mutex::scoped_lock lock(queueMutex);
        frameQueue.clear();
    }
    if (audioRing)
        audioRing->clear();
    queueNotFull.notify_all();
}

void VideoDecoder::setLooping(bool value)
{
    boost::mutex::scoped_lock lock(stateMutex);
    looping = value;
}

unsigned VideoDecoder::loopCount() const
{
    boost::mutex::scoped_lock lock(stateMutex);
    return loops;
}

void VideoDecoder::setStatus(Status s)
{
    boost::mutex::scoped_lock lock(stateMutex);
    statusValue = s;
}

void VideoDecoder::fail(const std::string& r)
{
    boost::mutex::scoped_lock lock(stateMutex);
    statusValue = Status_Failed;
    reason = r;
}

VideoDecoder::Status VideoDecoder::status() const
{
    boost::mutex::scoped_lock lock(stateMutex);
    return statusValue;
}

const std::string& VideoDecoder::failureReason() const
{
    boost::mutex::scoped_lock lock(stateMutex);
    return reason;
}

int VideoDecoder::width() const { return vWidth; }
int VideoDecoder::height() const { return vHeight; }
double VideoDecoder::duration() const { return vDuration; }
bool VideoDecoder::hasAudio() const { return audioStreamIndex >= 0; }
int VideoDecoder::audioChannels() const { return aChannels; }
int VideoDecoder::audioSampleRate() const { return aSampleRate; }

} // namespace Video
} // namespace RBX