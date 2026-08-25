/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#include "stdafx.h"
#include "V8DataModel/VideoAudioOutput.h"
#include "gfxvideo/VideoDecoder.h"
#include "Util/SoundService.h"
#include <string.h>
#include "fmod.hpp"
#include "fmod_errors.h"

namespace RBX {
using Soundscape::SoundService;
namespace {

const FMOD_SOUND_FORMAT kSampleFormat = FMOD_SOUND_FORMAT_PCMFLOAT;
const unsigned int kDecodeBufferSamples = 12288;

class FmodVideoAudioOutput : public VideoAudioOutput
{
public:
	FmodVideoAudioOutput(FMOD::Sound* sound, FMOD::Channel* channel)
		: sound(sound)
		, channel(channel)
	{
	}
	
	virtual ~FmodVideoAudioOutput()
	{
		if (channel)
			channel->stop();
		if (sound) {
			sound->setUserData(NULL);
			sound->release();
		}
	}
	
	/*override*/ void setPaused(bool paused)
	{
		if (channel)
			channel->setPaused(paused);
	}
	
	/*override*/ void setVolume(float volume)
	{
		if (channel) {
			if (volume < 0.0f) volume = 0.0f;
			if (volume > 1.0f) volume = 1.0f;
			channel->setVolume(volume);
		}
	}
	
	static FMOD_RESULT F_CALLBACK pcmRead(FMOD_SOUND* sound, void* data, unsigned int datalen)
	{
		void* userData = NULL;
		if (reinterpret_cast<FMOD::Sound*>(sound)->getUserData(&userData) != FMOD_OK || !userData) {
			memset(data, 0, datalen);
			return FMOD_OK;
		}
		Video::VideoDecoder* decoder = static_cast<Video::VideoDecoder*>(userData);
		decoder->readAudio(static_cast<float*>(data), datalen / sizeof(float));
		return FMOD_OK;
	}

	static FMOD_RESULT F_CALLBACK pcmSetPos(FMOD_SOUND* /*sound*/, int /*subsound*/, unsigned int /*position*/, FMOD_TIMEUNIT /*postype*/)
	{
		return FMOD_OK;
	}

private:
	FMOD::Sound* sound;
	FMOD::Channel* channel;
};

} // anonymous namespace

VideoAudioOutput* VideoAudioOutput::create(SoundService* soundService, Video::VideoDecoder* decoder)
{
	if (!soundService || !decoder)
		return NULL;
	if (SoundService::soundDisabled)
		return NULL;
	if (!decoder->hasAudio())
		return NULL;
	const int channels = decoder->audioChannels();
	const int sampleRate = decoder->audioSampleRate();
	if (channels <= 0 || sampleRate <= 0)
		return NULL;
	FMOD::ChannelGroup* master = soundService->getMasterChannel();
	if (!master)
		return NULL;
	FMOD::System* system = NULL;
	if (master->getSystemObject(&system) != FMOD_OK || !system)
		return NULL;
	FMOD_CREATESOUNDEXINFO exinfo;
	memset(&exinfo, 0, sizeof(exinfo));
	exinfo.cbsize = sizeof(exinfo);
	exinfo.length = static_cast<unsigned int>(sampleRate * channels * sizeof(float));
	exinfo.numchannels = channels;
	exinfo.defaultfrequency = sampleRate;
	exinfo.format = kSampleFormat;
	exinfo.decodebuffersize = kDecodeBufferSamples;
	exinfo.pcmreadcallback = &FmodVideoAudioOutput::pcmRead;
	exinfo.pcmsetposcallback = &FmodVideoAudioOutput::pcmSetPos;
	const FMOD_MODE mode = FMOD_OPENUSER | FMOD_CREATESTREAM | FMOD_2D | FMOD_LOOP_NORMAL;
	FMOD::Sound* sound = NULL;
	if (system->createSound(0, mode, &exinfo, &sound) != FMOD_OK) {
		if (sound)
			sound->release();
		return NULL;
	}
	if (!sound)
		return NULL;
	sound->setUserData(decoder);
	FMOD::Channel* channel = NULL;
	if (system->playSound(sound, master, /*paused*/ true, &channel) != FMOD_OK || !channel) {
		sound->setUserData(NULL);
		sound->release();
		return NULL;
	}
	return new FmodVideoAudioOutput(sound, channel);
}

} // namespace RBX