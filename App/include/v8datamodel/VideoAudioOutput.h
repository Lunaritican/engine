/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include <boost/noncopyable.hpp>
namespace RBX {
namespace Soundscape { class SoundService; }
namespace Video {
	class VideoDecoder;
}
class VideoAudioOutput : boost::noncopyable
{
public:
	virtual ~VideoAudioOutput() {}
	static VideoAudioOutput* create(Soundscape::SoundService* soundService, Video::VideoDecoder* decoder);
	virtual void setPaused(bool paused) = 0;
	virtual void setVolume(float volume) = 0;
protected:
	VideoAudioOutput() {}
};
} // namespace RBX