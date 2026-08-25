/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include "V8DataModel/GuiObject.h"
#include "Util/ContentId.h"
#include "GfxBase/TextureProxyBase.h"
#include <boost/shared_ptr.hpp>
#include "Util/SoundService.h"

namespace RBX {
using Soundscape::SoundService;
extern const char* const sVideoFrame;

class DynamicTextureSink;
class VideoPlayback;
class VideoService;
class VideoRequest;

class VideoFrame : public DescribedCreatable<VideoFrame, GuiObject, sVideoFrame>
{
private:
	typedef DescribedCreatable<VideoFrame, GuiObject, sVideoFrame> Super;

public:
	enum VideoStatus
	{
		VIDEO_IDLE,
		VIDEO_RESOLVING,
		VIDEO_LOADING,
		VIDEO_READY,
		VIDEO_NO_CODEC,
		VIDEO_FAILED
	};
	VideoFrame();
	~VideoFrame();
	const ContentId& getVideoId() const { return videoId; }
	void setVideoId(const ContentId& value);
	bool getPlaying() const { return playing; }
	void setPlaying(bool value);
	bool getLooped() const { return looped; }
	void setLooped(bool value);
	float getVolume() const { return volume; }
	void setVolume(float value);
	double getTimePosition() const;
	void setTimePosition(double value);
	double getTimeLength() const { return timeLength; }
	Vector2 getResolution() const { return resolution; }
	VideoStatus getStatus() const { return status; }
	void play();
	void pause();
	rbx::signal<void()> loadedSignal;
	rbx::signal<void()> endedSignal;
	rbx::signal<void()> playedSignal;
	rbx::signal<void()> pausedSignal;
	rbx::signal<void()> didLoopSignal;
	void advance();
	void onGlobalMuteChanged();

protected:
	/*override*/ void onServiceProvider(ServiceProvider* oldProvider, ServiceProvider* newProvider);

private:
	/*override*/ void render2d(Adorn* adorn);
	/*override*/ void renderBackground2d(Adorn* adorn);
	void beginLoad();
	void teardown();
	void setStatusInternal(VideoStatus value);
	float effectiveVolume() const;
	bool isInRunMode() const;
	void syncPlaybackToRunState();
	void tryStartPlayback();
	void onVideoBytes(const boost::shared_ptr<const std::string>& bytes);
	void onVideoError(const std::string& reason);
	ContentId videoId;
	bool playing;
	bool looped;
	float volume;
	double timeLength;
	Vector2 resolution;
	VideoStatus status;
	bool hasPendingSeek;
	double pendingSeek;
	VideoService* service;
	boost::shared_ptr<VideoRequest> pendingRequest;
	boost::shared_ptr<const std::string> pendingBytes;
	bool holdsDecoderSlot;
	boost::shared_ptr<VideoPlayback> playback;
	boost::shared_ptr<DynamicTextureSink> sink;
	unsigned reportedLoops;
	bool reportedEnded;
	bool reportedLoaded;
};

} // namespace RBX