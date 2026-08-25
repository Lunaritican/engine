/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#include "gfxvideo/FFmpegLoader.h"
#include "gfxvideo/FFmpegAvailability.h"
#include <boost/thread/once.hpp>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define GFXVIDEO_SNPRINTF _snprintf
#else
#include <dlfcn.h>
#define GFXVIDEO_SNPRINTF snprintf
#endif

namespace RBX {
namespace Video {

namespace {

FFmpegLoader::LogSink gLogSink = 0;
boost::once_flag gOnce = BOOST_ONCE_INIT;
FFmpegLoader* gInstance = 0;

std::string libraryFileName(const char* stem, int major)
{
    char buf[64];
#ifdef _WIN32
    GFXVIDEO_SNPRINTF(buf, sizeof(buf) - 1, "%s-%d.dll", stem, major);
#else
    GFXVIDEO_SNPRINTF(buf, sizeof(buf) - 1, "lib%s.so.%d", stem, major);
#endif
    buf[sizeof(buf) - 1] = '\0';
    return std::string(buf);
}

void* openLibrary(const std::string& fileName)
{
#ifdef _WIN32
    return (void*)::LoadLibraryA(fileName.c_str());
#else
    return dlopen(fileName.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}

void closeLibrary(void* handle)
{
    if (!handle)
        return;
#ifdef _WIN32
    ::FreeLibrary((HMODULE)handle);
#else
    dlclose(handle);
#endif
}

void* findSymbol(void* handle, const char* name)
{
#ifdef _WIN32
    return (void*)::GetProcAddress((HMODULE)handle, name);
#else
    return dlsym(handle, name);
#endif
}

void avLogTrampoline(void* /*avcl*/, int level, const char* fmt, va_list args)
{
    FFmpegLoader::LogSink sink = gLogSink;
    if (!sink || !fmt)
        return;
    char buf[1024];
#ifdef _WIN32
    int written = _vsnprintf(buf, sizeof(buf) - 1, fmt, args);
#else
    int written = vsnprintf(buf, sizeof(buf) - 1, fmt, args);
#endif
    if (written < 0)
        return;
    buf[sizeof(buf) - 1] = '\0';
    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r'))
        buf[--len] = '\0';
    if (len > 0)
        sink(level, buf);
}

} // anonymous namespace

#define GFXVIDEO_RESOLVE(module, member, name)                                  \
    do {                                                                        \
        void* sym = findSymbol(module, name);                                    \
        if (!sym) {                                                              \
            reason = std::string("missing entry point '") + name + "'";          \
            return false;                                                        \
        }                                                                        \
        *reinterpret_cast<void**>(&member) = sym;                                \
    } while (0)

FFmpegLoader::FFmpegLoader()
    : available(false)
    , hAvutil(0)
    , hSwresample(0)
    , hAvcodec(0)
    , hAvformat(0)
    , hSwscale(0)
{
    memset(&fp_avutil_version, 0, (char*)&fp_swr_convert + sizeof(fp_swr_convert) - (char*)&fp_avutil_version);
    if (!loadAll()) {
        unloadAll();
        available = false;
    } else {
        available = true;
        reason.clear();
        fp_av_log_set_callback(&avLogTrampoline);
        fp_av_log_set_level(AV_LOG_WARNING);
    }
}

FFmpegLoader::~FFmpegLoader()
{
    if (available && fp_av_log_set_callback)
        fp_av_log_set_callback(0);
    unloadAll();
}

FFmpegLoader& FFmpegLoader::singleton()
{
    boost::call_once(gOnce, &createInstance);
    return *gInstance;
}

void FFmpegLoader::createInstance()
{
    gInstance = new FFmpegLoader();
}

void FFmpegLoader::setLogSink(LogSink sink)
{
    gLogSink = sink;
}

bool isFFmpegAvailable()
{
    return FFmpegLoader::singleton().isAvailable();
}

std::string ffmpegUnavailableReason()
{
    return FFmpegLoader::singleton().unavailableReason();
}

void setFFmpegLogSink(FFmpegLogSink sink)
{
    FFmpegLoader::setLogSink(reinterpret_cast<FFmpegLoader::LogSink>(sink));
}

bool FFmpegLoader::loadAll()
{
    struct ModuleSpec {
        const char* stem;
        int major;
        void** handle;
    };
    const ModuleSpec modules[] = {
        { "avutil", LIBAVUTIL_VERSION_MAJOR, &hAvutil },
        { "swresample", LIBSWRESAMPLE_VERSION_MAJOR, &hSwresample },
        { "avcodec", LIBAVCODEC_VERSION_MAJOR, &hAvcodec },
        { "avformat", LIBAVFORMAT_VERSION_MAJOR, &hAvformat },
        { "swscale", LIBSWSCALE_VERSION_MAJOR, &hSwscale }
    };
    for (size_t i = 0; i < sizeof(modules) / sizeof(modules[0]); ++i) {
        const std::string fileName = libraryFileName(modules[i].stem, modules[i].major);
        *modules[i].handle = openLibrary(fileName);
        if (!*modules[i].handle) {
            reason = fileName + " could not be loaded";
            return false;
        }
    }
    GFXVIDEO_RESOLVE(hAvutil, fp_avutil_version, "avutil_version");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_malloc, "av_malloc");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_free, "av_free");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_freep, "av_freep");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_frame_alloc, "av_frame_alloc");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_frame_free, "av_frame_free");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_frame_unref, "av_frame_unref");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_frame_get_buffer, "av_frame_get_buffer");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_image_get_buffer_size, "av_image_get_buffer_size");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_rescale_q, "av_rescale_q");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_log_set_callback, "av_log_set_callback");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_log_set_level, "av_log_set_level");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_opt_set_int, "av_opt_set_int");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_strerror, "av_strerror");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_get_default_channel_layout, "av_get_default_channel_layout");
    GFXVIDEO_RESOLVE(hAvutil, fp_av_samples_get_buffer_size, "av_samples_get_buffer_size");
    GFXVIDEO_RESOLVE(hAvcodec, fp_avcodec_version, "avcodec_version");
    GFXVIDEO_RESOLVE(hAvcodec, fp_avcodec_find_decoder, "avcodec_find_decoder");
    GFXVIDEO_RESOLVE(hAvcodec, fp_avcodec_alloc_context3, "avcodec_alloc_context3");
    GFXVIDEO_RESOLVE(hAvcodec, fp_avcodec_free_context, "avcodec_free_context");
    GFXVIDEO_RESOLVE(hAvcodec, fp_avcodec_parameters_to_context, "avcodec_parameters_to_context");
    GFXVIDEO_RESOLVE(hAvcodec, fp_avcodec_open2, "avcodec_open2");
    GFXVIDEO_RESOLVE(hAvcodec, fp_avcodec_send_packet, "avcodec_send_packet");
    GFXVIDEO_RESOLVE(hAvcodec, fp_avcodec_receive_frame, "avcodec_receive_frame");
    GFXVIDEO_RESOLVE(hAvcodec, fp_avcodec_flush_buffers, "avcodec_flush_buffers");
    GFXVIDEO_RESOLVE(hAvcodec, fp_av_packet_alloc, "av_packet_alloc");
    GFXVIDEO_RESOLVE(hAvcodec, fp_av_packet_free, "av_packet_free");
    GFXVIDEO_RESOLVE(hAvcodec, fp_av_packet_unref, "av_packet_unref");
    GFXVIDEO_RESOLVE(hAvformat, fp_avformat_version, "avformat_version");
    GFXVIDEO_RESOLVE(hAvformat, fp_avformat_alloc_context, "avformat_alloc_context");
    GFXVIDEO_RESOLVE(hAvformat, fp_avformat_free_context, "avformat_free_context");
    GFXVIDEO_RESOLVE(hAvformat, fp_avformat_open_input, "avformat_open_input");
    GFXVIDEO_RESOLVE(hAvformat, fp_avformat_close_input, "avformat_close_input");
    GFXVIDEO_RESOLVE(hAvformat, fp_avformat_find_stream_info, "avformat_find_stream_info");
    GFXVIDEO_RESOLVE(hAvformat, fp_av_read_frame, "av_read_frame");
    GFXVIDEO_RESOLVE(hAvformat, fp_av_seek_frame, "av_seek_frame");
    GFXVIDEO_RESOLVE(hAvformat, fp_av_find_input_format, "av_find_input_format");
    GFXVIDEO_RESOLVE(hAvformat, fp_avio_alloc_context, "avio_alloc_context");
    GFXVIDEO_RESOLVE(hAvformat, fp_avio_context_free, "avio_context_free");
    GFXVIDEO_RESOLVE(hSwscale, fp_swscale_version, "swscale_version");
    GFXVIDEO_RESOLVE(hSwscale, fp_sws_getContext, "sws_getContext");
    GFXVIDEO_RESOLVE(hSwscale, fp_sws_scale, "sws_scale");
    GFXVIDEO_RESOLVE(hSwscale, fp_sws_freeContext, "sws_freeContext");
    GFXVIDEO_RESOLVE(hSwresample, fp_swresample_version, "swresample_version");
    GFXVIDEO_RESOLVE(hSwresample, fp_swr_alloc, "swr_alloc");
    GFXVIDEO_RESOLVE(hSwresample, fp_swr_init, "swr_init");
    GFXVIDEO_RESOLVE(hSwresample, fp_swr_free, "swr_free");
    GFXVIDEO_RESOLVE(hSwresample, fp_swr_convert, "swr_convert");
    struct VersionCheck {
        const char* name;
        unsigned actual;
        int expected;
    };
    const VersionCheck versions[] = {
        { "avutil", fp_avutil_version(), kExpectedAvutilMajor },
        { "avcodec", fp_avcodec_version(), kExpectedAvcodecMajor },
        { "avformat", fp_avformat_version(), kExpectedAvformatMajor },
        { "swscale", fp_swscale_version(), kExpectedSwscaleMajor },
        { "swresample", fp_swresample_version(), kExpectedSwresampleMajor }
    };
    for (size_t i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        const unsigned actualMajor = AV_VERSION_MAJOR(versions[i].actual);
        if ((int)actualMajor != versions[i].expected) {
            char buf[160];
            GFXVIDEO_SNPRINTF(buf, sizeof(buf) - 1, "%s reports major version %u but Lunarix expects %d " "(ffmpeg 4.x shared build required)", versions[i].name, actualMajor, versions[i].expected);
            buf[sizeof(buf) - 1] = '\0';
            reason = buf;
            return false;
        }
    }

    return true;
}

void FFmpegLoader::unloadAll()
{
    closeLibrary(hSwscale); hSwscale = 0;
    closeLibrary(hAvformat); hAvformat = 0;
    closeLibrary(hAvcodec); hAvcodec = 0;
    closeLibrary(hSwresample); hSwresample = 0;
    closeLibrary(hAvutil); hAvutil = 0;
    memset(&fp_avutil_version, 0, (char*)&fp_swr_convert + sizeof(fp_swr_convert) - (char*)&fp_avutil_version);
}

#undef GFXVIDEO_RESOLVE

} // namespace Video
} // namespace RBX