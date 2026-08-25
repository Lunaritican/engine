/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include <string>
#include <boost/noncopyable.hpp>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
}

namespace RBX {
namespace Video {
enum {
    kExpectedAvutilMajor = 56,
    kExpectedAvcodecMajor = 58,
    kExpectedAvformatMajor = 58,
    kExpectedSwscaleMajor = 5,
    kExpectedSwresampleMajor = 3
};

class FFmpegLoader : boost::noncopyable {
public:
    static FFmpegLoader& singleton();
    bool isAvailable() const { return available; }
    const std::string& unavailableReason() const { return reason; }
    typedef void (*LogSink)(int avLogLevel, const char* message);
    static void setLogSink(LogSink sink);
    unsigned (*fp_avutil_version)(void);
    void* (*fp_av_malloc)(size_t);
    void (*fp_av_free)(void*);
    void (*fp_av_freep)(void*);
    AVFrame* (*fp_av_frame_alloc)(void);
    void (*fp_av_frame_free)(AVFrame**);
    void (*fp_av_frame_unref)(AVFrame*);
    int (*fp_av_frame_get_buffer)(AVFrame*, int);
    int (*fp_av_image_get_buffer_size)(enum AVPixelFormat, int, int, int);
    int64_t (*fp_av_rescale_q)(int64_t, AVRational, AVRational);
    void (*fp_av_log_set_callback)(void (*)(void*, int, const char*, va_list));
    void (*fp_av_log_set_level)(int);
    int (*fp_av_opt_set_int)(void*, const char*, int64_t, int);
    int (*fp_av_strerror)(int, char*, size_t);
    int64_t (*fp_av_get_default_channel_layout)(int);
    int (*fp_av_samples_get_buffer_size)(int*, int, int, enum AVSampleFormat, int);
    unsigned (*fp_avcodec_version)(void);
    AVCodec* (*fp_avcodec_find_decoder)(enum AVCodecID);
    AVCodecContext*(*fp_avcodec_alloc_context3)(const AVCodec*);
    void (*fp_avcodec_free_context)(AVCodecContext**);
    int (*fp_avcodec_parameters_to_context)(AVCodecContext*, const AVCodecParameters*);
    int (*fp_avcodec_open2)(AVCodecContext*, const AVCodec*, AVDictionary**);
    int (*fp_avcodec_send_packet)(AVCodecContext*, const AVPacket*);
    int (*fp_avcodec_receive_frame)(AVCodecContext*, AVFrame*);
    void (*fp_avcodec_flush_buffers)(AVCodecContext*);
    AVPacket* (*fp_av_packet_alloc)(void);
    void (*fp_av_packet_free)(AVPacket**);
    void (*fp_av_packet_unref)(AVPacket*);
    unsigned (*fp_avformat_version)(void);
    AVFormatContext* (*fp_avformat_alloc_context)(void);
    void (*fp_avformat_free_context)(AVFormatContext*);
    int (*fp_avformat_open_input)(AVFormatContext**, const char*, ff_const59 AVInputFormat*, AVDictionary**);
    void (*fp_avformat_close_input)(AVFormatContext**);
    int (*fp_avformat_find_stream_info)(AVFormatContext*, AVDictionary**);
    int (*fp_av_read_frame)(AVFormatContext*, AVPacket*);
    int (*fp_av_seek_frame)(AVFormatContext*, int, int64_t, int);
    ff_const59 AVInputFormat* (*fp_av_find_input_format)(const char*);
    AVIOContext* (*fp_avio_alloc_context)(unsigned char*, int, int, void*, int (*)(void*, uint8_t*, int), int (*)(void*, uint8_t*, int), int64_t (*)(void*, int64_t, int));
    void (*fp_avio_context_free)(AVIOContext**);
    unsigned (*fp_swscale_version)(void);
    struct SwsContext* (*fp_sws_getContext)(int, int, enum AVPixelFormat, int, int, enum AVPixelFormat, int, SwsFilter*, SwsFilter*, const double*);
    int (*fp_sws_scale)(struct SwsContext*, const uint8_t* const*, const int*, int, int, uint8_t* const*, const int*);
    void (*fp_sws_freeContext)(struct SwsContext*);
    unsigned (*fp_swresample_version)(void);
    struct SwrContext*(*fp_swr_alloc)(void);
    int (*fp_swr_init)(struct SwrContext*);
    void (*fp_swr_free)(struct SwrContext**);
    int (*fp_swr_convert)(struct SwrContext*, uint8_t**, int, const uint8_t**, int);

private:
    FFmpegLoader();
    ~FFmpegLoader();
	static void createInstance();
    bool loadAll();
    void unloadAll();
    bool available;
    std::string reason;
    void* hAvutil;
    void* hSwresample;
    void* hAvcodec;
    void* hAvformat;
    void* hSwscale;
};

} // namespace Video
} // namespace RBX