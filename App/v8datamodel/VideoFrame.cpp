/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#include "stdafx.h"
#include "V8DataModel/VideoFrame.h"
#include "V8DataModel/VideoService.h"
#include "V8DataModel/VideoPlayback.h"
#include "Util/RunStateOwner.h"
#include "Util/SoundService.h"
#include "GfxBase/Adorn.h"
#include "GfxBase/DynamicTextureSink.h"
#include "Reflection/Property.h"
#include "Reflection/Event.h"
#include "Reflection/Function.h"
#include "V8Tree/Service.h"
#include <boost/bind.hpp>

namespace RBX {

const char* const sVideoFrame = "VideoFrame";
REFLECTION_BEGIN();
static Reflection::PropDescriptor<VideoFrame, ContentId> prop_VideoId("VideoId", category_Data, &VideoFrame::getVideoId, &VideoFrame::setVideoId);
static Reflection::PropDescriptor<VideoFrame, bool> prop_Playing("Playing", category_Data, &VideoFrame::getPlaying, &VideoFrame::setPlaying);
static Reflection::PropDescriptor<VideoFrame, bool> prop_Looped("Looped", category_Data, &VideoFrame::getLooped, &VideoFrame::setLooped);
static Reflection::PropDescriptor<VideoFrame, float> prop_Volume("Volume", category_Data, &VideoFrame::getVolume, &VideoFrame::setVolume);
static Reflection::PropDescriptor<VideoFrame, double> prop_TimePosition("TimePosition", category_Data, &VideoFrame::getTimePosition, &VideoFrame::setTimePosition);
static Reflection::PropDescriptor<VideoFrame, double> prop_TimeLength("TimeLength", category_Data, &VideoFrame::getTimeLength, NULL, Reflection::PropertyDescriptor::STANDARD, Security::None);
static Reflection::PropDescriptor<VideoFrame, Vector2> prop_Resolution("Resolution", category_Data, &VideoFrame::getResolution, NULL, Reflection::PropertyDescriptor::STANDARD, Security::None);
static Reflection::EnumPropDescriptor<VideoFrame, VideoFrame::VideoStatus> prop_Status("Status", category_Data, &VideoFrame::getStatus, NULL, Reflection::PropertyDescriptor::STANDARD, Security::None);
static Reflection::BoundFuncDesc<VideoFrame, void()> func_Play(&VideoFrame::play, "Play", Security::None);
static Reflection::BoundFuncDesc<VideoFrame, void()> func_Pause(&VideoFrame::pause, "Pause", Security::None);
static Reflection::EventDesc<VideoFrame, void()> event_Loaded(&VideoFrame::loadedSignal, "Loaded", Security::None);
static Reflection::EventDesc<VideoFrame, void()> event_Ended(&VideoFrame::endedSignal, "Ended", Security::None);
static Reflection::EventDesc<VideoFrame, void()> event_Played(&VideoFrame::playedSignal, "Played", Security::None);
static Reflection::EventDesc<VideoFrame, void()> event_Paused(&VideoFrame::pausedSignal, "Paused", Security::None);
static Reflection::EventDesc<VideoFrame, void()> event_DidLoop(&VideoFrame::didLoopSignal, "DidLoop", Security::None);
REFLECTION_END();

template<>
bool StringConverter<VideoFrame::VideoStatus>::convertToValue(const std::string& text, VideoFrame::VideoStatus& value)
{
	return Reflection::EnumDesc<VideoFrame::VideoStatus>::singleton().convertToValue(text.c_str(), value);
}

namespace {

const Vector2 kTexUL(0.0f, 0.0f);
const Vector2 kTexBR(1.0f, 1.0f);

} // anonymous namespace

VideoFrame::VideoFrame()
	: Super(sVideoFrame, true)
	, playing(false)
	, looped(false)
	, volume(1.0f)
	, timeLength(0.0)
	, resolution(Vector2::zero())
	, status(VIDEO_IDLE)
	, hasPendingSeek(false)
	, pendingSeek(0.0)
	, service(NULL)
	, holdsDecoderSlot(false)
	, reportedLoops(0)
	, reportedEnded(false)
	, reportedLoaded(false)
{
}

VideoFrame::~VideoFrame()
{
	if (service)
		service->unregisterFrame(this);
	teardown();
}

void VideoFrame::onServiceProvider(ServiceProvider* oldProvider, ServiceProvider* newProvider)
{
	if (oldProvider) {
		if (service) {
			service->unregisterFrame(this);
			service = NULL;
		}
		teardown();
	}
	Super::onServiceProvider(oldProvider, newProvider);
	if (newProvider) {
		service = ServiceProvider::create<VideoService>(newProvider);
		if (service) {
			service->registerFrame(this);
			if (!videoId.isNull())
				beginLoad();
		}
	}
}

void VideoFrame::setVideoId(const ContentId& value)
{
	if (videoId == value)
		return;
	videoId = value;
	beginLoad();
	raisePropertyChanged(prop_VideoId);
}

void VideoFrame::setPlaying(bool value)
{
	if (playing == value)
		return;
	playing = value;
	if (playback)
		syncPlaybackToRunState();
	if (playing && reportedEnded && playback) {
		playback->seek(0.0);
		reportedEnded = false;
	}
	raisePropertyChanged(prop_Playing);
	if (playing)
		playedSignal();
	else
		pausedSignal();
}

void VideoFrame::setLooped(bool value)
{
	if (looped == value)
		return;
	looped = value;
	if (playback)
		playback->setLooping(looped);
	raisePropertyChanged(prop_Looped);
}

void VideoFrame::setVolume(float value)
{
	value = G3D::clamp(value, 0.0f, 1.0f);
	if (volume == value)
		return;
	volume = value;
	if (playback)
		playback->setVolume(effectiveVolume());
	raisePropertyChanged(prop_Volume);
}

double VideoFrame::getTimePosition() const
{
	if (playback)
		return playback->timePosition();
	return hasPendingSeek ? pendingSeek : 0.0;
}

void VideoFrame::setTimePosition(double value)
{
	if (value < 0.0)
		value = 0.0;
	if (timeLength > 0.0 && value > timeLength)
		value = timeLength;

	reportedEnded = false;

	if (playback) {
		playback->seek(value);
		hasPendingSeek = false;
		if (playing)
			syncPlaybackToRunState();
	} else {
		hasPendingSeek = true;
		pendingSeek = value;
	}
	raisePropertyChanged(prop_TimePosition);
}

float VideoFrame::effectiveVolume() const
{
	if (service && service->getMuted())
		return 0.0f;
	return volume;
}

void VideoFrame::onGlobalMuteChanged()
{
	if (playback)
		playback->setVolume(effectiveVolume());
}

void VideoFrame::play()
{
	setPlaying(true);
}

void VideoFrame::pause()
{
	setPlaying(false);
}

bool VideoFrame::isInRunMode() const
{
	if (RunService* runService = ServiceProvider::find<RunService>(this))
		return runService->getRunState() == RS_RUNNING;
	return false;
}

void VideoFrame::syncPlaybackToRunState()
{
	if (!playback)
		return;
	if (playing && isInRunMode())
		playback->play();
	else
		playback->pause();
}

void VideoFrame::setStatusInternal(VideoStatus value)
{
	if (status == value)
		return;
	status = value;
	raisePropertyChanged(prop_Status);
}

void VideoFrame::beginLoad()
{
	teardown();
	if (videoId.isNull()) {
		setStatusInternal(VIDEO_IDLE);
		return;
	}
	if (!service) {
		setStatusInternal(VIDEO_IDLE);
		return;
	}
	if (!service->getCodecAvailable()) {
		setStatusInternal(VIDEO_NO_CODEC);
		return;
	}
	setStatusInternal(VIDEO_RESOLVING);

	pendingRequest = service->requestVideo(videoId, boost::bind(&VideoFrame::onVideoBytes, this, _1), boost::bind(&VideoFrame::onVideoError, this, _1));
}

void VideoFrame::teardown()
{
	if (pendingRequest) {
		pendingRequest->cancel();
		pendingRequest.reset();
	}
	pendingBytes.reset();
	playback.reset();
	if (holdsDecoderSlot) {
		if (service)
			service->releaseDecoderSlot();
		holdsDecoderSlot = false;
	}
	sink.reset();
	timeLength = 0.0;
	resolution = Vector2::zero();
	reportedLoops = 0;
	reportedEnded = false;
	reportedLoaded = false;
	hasPendingSeek = false;
	pendingSeek = 0.0;
}

void VideoFrame::onVideoBytes(const boost::shared_ptr<const std::string>& bytes)
{
	pendingRequest.reset();
	if (!bytes || bytes->empty()) {
		setStatusInternal(VIDEO_FAILED);
		return;
	}
	pendingBytes = bytes;
	setStatusInternal(VIDEO_LOADING);
	tryStartPlayback();
}

void VideoFrame::onVideoError(const std::string& reason)
{
	pendingRequest.reset();
	StandardOut::singleton()->printf(MESSAGE_WARNING, "VideoFrame: %s", reason.c_str());
	setStatusInternal(VIDEO_FAILED);
}

void VideoFrame::tryStartPlayback()
{
	if (playback || !pendingBytes || !service)
		return;
	if (!holdsDecoderSlot) {
		if (!service->acquireDecoderSlot())
			return;
		holdsDecoderSlot = true;
	}
	SoundService* soundService = ServiceProvider::find<SoundService>(this);
	boost::shared_ptr<VideoPlayback> created(new VideoPlayback(soundService));
	if (!created->open(pendingBytes)) {
		StandardOut::singleton()->printf(MESSAGE_WARNING, "could not open video %s: %s", videoId.c_str(), created->failureReason().c_str());
		service->releaseDecoderSlot();
		holdsDecoderSlot = false;
		pendingBytes.reset();
		setStatusInternal(VIDEO_FAILED);
		return;
	}
	playback = created;
	pendingBytes.reset();
	playback->setLooping(looped);
	playback->setVolume(effectiveVolume());
	if (hasPendingSeek) {
		playback->seek(pendingSeek);
		hasPendingSeek = false;
	}
	syncPlaybackToRunState();
}

void VideoFrame::advance()
{
	if (!playback && pendingBytes) {
		tryStartPlayback();
		return;
	}
	if (!playback)
		return;

	const VideoPlayback::PlaybackStatus playbackStatus = playback->status();

	if (playbackStatus == VideoPlayback::Playback_Failed) {
		if (status != VIDEO_FAILED) {
			StandardOut::singleton()->printf(MESSAGE_WARNING, "decode failed for %s: %s", videoId.c_str(), playback->failureReason().c_str());
			setStatusInternal(VIDEO_FAILED);
		}
		return;
	}
	if (playback->hasResolution()) {
		const Vector2 currentResolution = playback->resolution();
		if (currentResolution != resolution) {
			resolution = currentResolution;
			sink.reset();
			raisePropertyChanged(prop_Resolution);
		}
		const double currentLength = playback->duration();
		if (currentLength != timeLength) {
			timeLength = currentLength;
			raisePropertyChanged(prop_TimeLength);
		}
		if (status != VIDEO_READY)
			setStatusInternal(VIDEO_READY);
		if (!reportedLoaded) {
			reportedLoaded = true;
			loadedSignal();
		}
	}
	const unsigned currentLoops = playback->loopCount();
	while (reportedLoops < currentLoops) {
		++reportedLoops;
		didLoopSignal();
	}
	if (playbackStatus == VideoPlayback::Playback_Ended && !looped && !reportedEnded) {
		reportedEnded = true;
		if (playing) {
			playing = false;
			raisePropertyChanged(prop_Playing);
		}
		playback->pause();
		endedSignal();
	}
}

void VideoFrame::renderBackground2d(Adorn* adorn)
{
	if (this->getBackgroundTransparency() < 1.0)
		render2dImpl(adorn, getRenderBackgroundColor4());
}

void VideoFrame::render2d(Adorn* adorn)
{
	if (!adorn || !playback)
		return;
	if (!playback->hasResolution())
		return;
	const Vector2 videoSize = playback->resolution();
	const int videoWidth = static_cast<int>(videoSize.x);
	const int videoHeight = static_cast<int>(videoSize.y);
	if (videoWidth <= 0 || videoHeight <= 0)
		return;
	if (sink && (sink->width() != videoWidth || sink->height() != videoHeight))
		sink.reset();
	if (!sink) {
		sink = adorn->createDynamicTextureSink(videoWidth, videoHeight);
		if (!sink)
			return;
	}
	TextureProxyBaseRef proxy = playback->present(sink.get());
	if (!proxy)
		return;

	adorn->setTexture(0, proxy);
	const Color4 color = Color4(Color3::white(), 1.0f);
	GuiObject* clippingObject = firstAncestorClipping();
	if (clippingObject == NULL || !absoluteRotation.empty())
		adorn->rect2d(getRect2D(), kTexUL, kTexBR, color, absoluteRotation);
	else
		adorn->rect2d(getRect2D(), kTexUL, kTexBR, color, clippingObject->getClippedRect());
	adorn->setTexture(0, TextureProxyBaseRef());
}

} // namespace RBX