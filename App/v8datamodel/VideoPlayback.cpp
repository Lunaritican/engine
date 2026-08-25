/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#include "stdafx.h"
#include "V8DataModel/VideoPlayback.h"
#include "V8DataModel/VideoAudioOutput.h"
#include "GfxBase/DynamicTextureSink.h"
#include "gfxvideo/FFmpegAvailability.h"
#include "gfxvideo/FrameBufferPool.h"
#include "gfxvideo/VideoClock.h"
#include "gfxvideo/VideoDecoder.h"

namespace RBX {
using Soundscape::SoundService;
namespace {

const size_t kPoolBuffers = 5;

} // anonymous namespace

class VideoPlayback::Impl : boost::noncopyable
{
public:
	explicit Impl(SoundService* soundService)
		: soundService(soundService)
		, volume(1.0f)
		, looping(false)
		, wantPlaying(false)
		, openFailed(false)
	{
	}
	~Impl()
	{
		audio.reset();
		decoder.reset();
		clock.reset();
		pool.reset();
	}
	SoundService* soundService;
	boost::shared_ptr<const std::string> bytes;
	boost::shared_ptr<Video::FrameBufferPool> pool;
	boost::scoped_ptr<Video::VideoClock> clock;
	boost::scoped_ptr<Video::VideoDecoder> decoder;
	boost::scoped_ptr<VideoAudioOutput> audio;
	float volume;
	bool looping;
	bool wantPlaying;
	bool openFailed;
	std::string reason;
};

VideoPlayback::VideoPlayback(SoundService* soundService) : impl(new Impl(soundService))
{
}

VideoPlayback::~VideoPlayback()
{
}

bool VideoPlayback::open(const boost::shared_ptr<const std::string>& bytes)
{
	if (impl->decoder || impl->openFailed)
		return false;
	if (!bytes || bytes->empty()) {
		impl->openFailed = true;
		impl->reason = "video asset is empty";
		return false;
	}
	if (!Video::isFFmpegAvailable()) {
		impl->openFailed = true;
		impl->reason = Video::ffmpegUnavailableReason();
		return false;
	}
	impl->bytes = bytes;
	impl->pool = Video::FrameBufferPool::create(kPoolBuffers);
	if (!impl->pool) {
		impl->openFailed = true;
		impl->reason = "could not allocate frame buffer pool";
		return false;
	}
	impl->clock.reset(new Video::VideoClock());
	impl->decoder.reset(new Video::VideoDecoder(impl->pool, impl->clock.get()));
	Video::VideoDecoder::Limits limits;
	if (!impl->decoder->open(impl->bytes, limits)) {
		impl->reason = impl->decoder->failureReason();
		return false;
	}
	impl->clock->setHasAudio(impl->decoder->hasAudio());
	impl->audio.reset(VideoAudioOutput::create(impl->soundService, impl->decoder.get()));
	if (impl->audio)
		impl->audio->setVolume(impl->volume);
	else
		impl->clock->setHasAudio(false);
	impl->decoder->setLooping(impl->looping);
	if (impl->wantPlaying)
		play();
	return true;
}

void VideoPlayback::play()
{
	impl->wantPlaying = true;
	if (impl->clock)
		impl->clock->play();
	if (impl->audio)
		impl->audio->setPaused(false);
}

void VideoPlayback::pause()
{
	impl->wantPlaying = false;
	if (impl->audio)
		impl->audio->setPaused(true);
	if (impl->clock)
		impl->clock->pause();
}

bool VideoPlayback::isPlaying() const
{
	return impl->clock ? impl->clock->isPlaying() : impl->wantPlaying;
}

void VideoPlayback::seek(double seconds)
{
	if (seconds < 0.0)
		seconds = 0.0;
	if (impl->decoder)
		impl->decoder->seek(seconds);
	else if (impl->clock)
		impl->clock->seek(seconds);
}

void VideoPlayback::setLooping(bool looping)
{
	impl->looping = looping;
	if (impl->decoder)
		impl->decoder->setLooping(looping);
}

void VideoPlayback::setVolume(float volume)
{
	if (volume < 0.0f) volume = 0.0f;
	if (volume > 1.0f) volume = 1.0f;
	impl->volume = volume;
	if (impl->audio)
		impl->audio->setVolume(volume);
}

VideoPlayback::PlaybackStatus VideoPlayback::status() const
{
	if (impl->openFailed)
		return Playback_Failed;
	if (!impl->decoder)
		return Playback_Idle;

	switch (impl->decoder->status()) {
	case Video::VideoDecoder::Status_Idle: return Playback_Idle;
	case Video::VideoDecoder::Status_Opening: return Playback_Opening;
	case Video::VideoDecoder::Status_Playing: return Playback_Playing;
	case Video::VideoDecoder::Status_Ended: return Playback_Ended;
	case Video::VideoDecoder::Status_Failed: return Playback_Failed;
	}
	return Playback_Idle;
}

const std::string& VideoPlayback::failureReason() const
{
	if (impl->decoder) {
		const std::string& decoderReason = impl->decoder->failureReason();
		if (!decoderReason.empty())
			return decoderReason;
	}
	return impl->reason;
}

double VideoPlayback::timePosition() const
{
	return impl->clock ? impl->clock->nowSeconds() : 0.0;
}

double VideoPlayback::duration() const
{
	return impl->decoder ? impl->decoder->duration() : 0.0;
}

G3D::Vector2 VideoPlayback::resolution() const
{
	if (!impl->decoder)
		return G3D::Vector2::zero();
	return G3D::Vector2(static_cast<float>(impl->decoder->width()), static_cast<float>(impl->decoder->height()));
}

bool VideoPlayback::hasResolution() const
{
	return impl->decoder && impl->decoder->width() > 0 && impl->decoder->height() > 0;
}

unsigned VideoPlayback::loopCount() const
{
	return impl->decoder ? impl->decoder->loopCount() : 0;
}

TextureProxyBaseRef VideoPlayback::present(DynamicTextureSink* sink)
{
	if (!sink)
		return TextureProxyBaseRef();
	if (!impl->decoder || !impl->clock)
		return TextureProxyBaseRef();
	Video::FrameBufferPool::BufferRef frame = impl->decoder->acquireFrameForTime(impl->clock->nowSeconds());
	if (!frame)
		return sink->current();
	if (frame->width != sink->width() || frame->height != sink->height())
		return sink->current();
	const unsigned int size = static_cast<unsigned int>(frame->stride) * static_cast<unsigned int>(frame->height);
	TextureProxyBaseRef proxy = sink->update(frame->data, size, frame->stride);
	return proxy ? proxy : sink->current();
}

} // namespace RBX