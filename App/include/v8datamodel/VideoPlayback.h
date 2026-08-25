/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include <string>
#include <boost/shared_ptr.hpp>
#include <boost/scoped_ptr.hpp>
#include <boost/noncopyable.hpp>
#include "G3D/Vector2.h"
#include "GfxBase/TextureProxyBase.h"
#include "Util/SoundService.h"

namespace RBX {

namespace Soundscape { class SoundService; }
class DynamicTextureSink;

class VideoPlayback : boost::noncopyable
{
public:
	enum PlaybackStatus
	{
		Playback_Idle,
		Playback_Opening,
		Playback_Playing,
		Playback_Ended,
		Playback_Failed
	};
	explicit VideoPlayback(Soundscape::SoundService* soundService);
	~VideoPlayback();
	bool open(const boost::shared_ptr<const std::string>& bytes);
	void play();
	void pause();
	bool isPlaying() const;
	void seek(double seconds);
	void setLooping(bool looping);
	void setVolume(float volume);
	PlaybackStatus status() const;
	const std::string& failureReason() const;
	bool isFailed() const { return status() == Playback_Failed; }
	double timePosition() const;
	double duration() const;
	G3D::Vector2 resolution() const;
	bool hasResolution() const;
	unsigned loopCount() const;
	TextureProxyBaseRef present(DynamicTextureSink* sink);

private:
	class Impl;
	boost::scoped_ptr<Impl> impl;
};

} // namespace RBX