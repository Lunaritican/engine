/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#include "stdafx.h"
#include "V8DataModel/VideoService.h"
#include "V8DataModel/VideoFrame.h"
#include "V8DataModel/ContentProvider.h"
#include "V8DataModel/HttpRbxApiService.h"
#include "gfxvideo/FFmpegAvailability.h"
#include "Reflection/Property.h"
#include "V8Tree/Instance.h"
#include "rbx/Debug.h"
#include <boost/bind.hpp>
#include <boost/thread.hpp>

namespace RBX {
const char* const sVideoService = "VideoService";
REFLECTION_BEGIN();
static Reflection::PropDescriptor<VideoService, bool>
    prop_Muted("Muted", category_Data, &VideoService::getMuted, &VideoService::setMuted);
static Reflection::PropDescriptor<VideoService, bool>
    prop_CodecAvailable("CodecAvailable", category_Data, &VideoService::getCodecAvailable, NULL, Reflection::PropertyDescriptor::STANDARD, Security::None);
static Reflection::PropDescriptor<VideoService, std::string>
    prop_CodecStatusMessage("CodecStatusMessage", category_Data, &VideoService::getCodecStatusMessage, NULL, Reflection::PropertyDescriptor::STANDARD, Security::None);
REFLECTION_END();

namespace {

const int kDefaultMaxConcurrentDecoders = 4;
const size_t kMaxCachedUrls = 256;

std::string buildApiPath(const std::string& numericId)
{
	return "v1/videos/" + numericId;
}

bool extractJsonString(const std::string& json, const std::string& key, std::string& out)
{
	const std::string needle = "\"" + key + "\"";
	size_t at = json.find(needle);
	if (at == std::string::npos)
		return false;
	at += needle.size();
	while (at < json.size() && isspace(static_cast<unsigned char>(json[at])))
		++at;
	if (at >= json.size() || json[at] != ':')
		return false;
	++at;
	while (at < json.size() && isspace(static_cast<unsigned char>(json[at])))
		++at;
	if (at >= json.size() || json[at] != '"')
		return false;
	++at;
	std::string value;
	while (at < json.size()) {
		const char c = json[at];
		if (c == '\\') {
			if (at + 1 >= json.size())
				return false;
			const char esc = json[at + 1];
			switch (esc) {
			case '/':  value += '/';  break;
			case '"':  value += '"';  break;
			case '\\': value += '\\'; break;
			case 'n':  value += '\n'; break;
			case 't':  value += '\t'; break;
			default:
				return false;
			}
			at += 2;
			continue;
		}
		if (c == '"') {
			out = value;
			return !out.empty();
		}
		value += c;
		++at;
	}
	return false;
}

bool extractUrlFromJson(const std::string& json, std::string& out)
{
	return extractJsonString(json, "location", out) || extractJsonString(json, "url", out);
}

bool isAllDigits(const std::string& s)
{
	if (s.empty())
		return false;
	for (size_t i = 0; i < s.size(); ++i) {
		if (!isdigit(static_cast<unsigned char>(s[i])))
			return false;
	}
	return true;
}

bool looksLikeHttpUrl(const std::string& s)
{
	return s.compare(0, 7, "http://") == 0 || s.compare(0, 8, "https://") == 0;
}

void ffmpegLogSink(int avLogLevel, const char* message)
{
	if (!message)
		return;
	if (avLogLevel <= 24)
		StandardOut::singleton()->printf(MESSAGE_WARNING, "ffmpeg: %s", message);
}

} // anonymous namespace

VideoRequest::VideoRequest(VideoService* service, const ContentId& videoId, const BytesCallback& onBytes, const ErrorCallback& onError)
	: service(service)
	, videoId(videoId)
	, cacheKey(videoId.toString())
	, onBytes(onBytes)
	, onError(onError)
	, cancelled(false)
	, triedApi(false)
{
}

void VideoRequest::cancel()
{
	cancelled = true;
	onBytes   = BytesCallback();
	onError   = ErrorCallback();
}

VideoService::VideoService() : activeDecoders(0), maxConcurrentDecoders(kDefaultMaxConcurrentDecoders), muted(false)
{
	setName(sVideoService);
	Video::setFFmpegLogSink(&ffmpegLogSink);
}

VideoService::~VideoService()
{
	for (std::set<VideoRequest*>::iterator it = pendingRequests.begin();
	     it != pendingRequests.end(); ++it) {
		(*it)->service = NULL;
	}
	pendingRequests.clear();
	frames.clear();
}

void VideoService::registerFrame(VideoFrame* frame)
{
	if (frame)
		frames.insert(frame);
}

void VideoService::unregisterFrame(VideoFrame* frame)
{
	if (frame)
		frames.erase(frame);
}

void VideoService::onHeartbeat(const Heartbeat& event)
{
	{
		std::vector<PendingResult> results;
		{
			boost::mutex::scoped_lock lock(pendingResultsMutex);
			results.swap(pendingResults);
		}
		for (size_t i = 0; i < results.size(); ++i) {
			PendingResult& r = results[i];
			if (r.request->isCancelled())
				continue;
			pendingRequests.erase(r.request.get());
			if (!r.error.empty()) {
				VideoRequest::ErrorCallback cb = r.request->onError;
				if (cb)
					cb(r.error);
			} else {
				VideoRequest::BytesCallback cb = r.request->onBytes;
				if (cb)
					cb(r.bytes);
			}
		}
	}
	std::vector<VideoFrame*> snapshot(frames.begin(), frames.end());
	for (size_t i = 0; i < snapshot.size(); ++i) {
		VideoFrame* frame = snapshot[i];
		if (frames.find(frame) == frames.end())
			continue;
		frame->advance();
	}
}

bool VideoService::acquireDecoderSlot()
{
	if (activeDecoders >= maxConcurrentDecoders)
		return false;
	++activeDecoders;
	return true;
}

void VideoService::releaseDecoderSlot()
{
	RBXASSERT(activeDecoders > 0);
	if (activeDecoders > 0)
		--activeDecoders;
}

void VideoService::setMuted(bool value)
{
	if (muted == value)
		return;
	muted = value;
	for (std::set<VideoFrame*>::iterator it = frames.begin(); it != frames.end(); ++it)
		(*it)->onGlobalMuteChanged();
	raisePropertyChanged(prop_Muted);
}

bool VideoService::getCodecAvailable() const
{
	return Video::isFFmpegAvailable();
}

std::string VideoService::getCodecStatusMessage() const
{
	return Video::ffmpegUnavailableReason();
}

VideoRequestRef VideoService::requestVideo(const ContentId& videoId, const VideoRequest::BytesCallback& onBytes, const VideoRequest::ErrorCallback& onError)
{
	VideoRequestRef request(new VideoRequest(this, videoId, onBytes, onError));
	if (videoId.isNull()) {
		finishWithError(request, "VideoId is empty");
		return request;
	}
	pendingRequests.insert(request.get());
	const std::string raw = videoId.toString();
	if (looksLikeHttpUrl(raw)) {
		fetchBytes(request, raw);
		return request;
	}
	std::map<std::string, std::string>::const_iterator cached = urlCache.find(request->cacheKey);
	if (cached != urlCache.end()) {
		fetchBytes(request, cached->second);
		return request;
	}
	std::string numericId;
	if (videoId.isAssetId())
		numericId = videoId.getAssetId();
	else if (isAllDigits(raw))
		numericId = raw;
	if (numericId.empty() || !isAllDigits(numericId)) {
		return request;
	}
	HttpRbxApiService* api = ServiceProvider::find<HttpRbxApiService>(this);
	if (!api) {
		return request;
	}
	request->triedApi = true;
	api->getAsync(buildApiPath(numericId), /*useHttps*/ true, PRIORITY_DEFAULT, boost::bind(&VideoService::onApiSucceeded, request, _1), boost::bind(&VideoService::onApiFailed,    request, _1));
	return request;
}

/*static*/ void VideoService::onApiSucceeded(VideoRequestRef request, std::string body)
{
	if (!request || request->isCancelled() || !request->service)
		return;
	VideoService* self = request->service;
	std::string url;
	if (!extractUrlFromJson(body, url)) {
		return;
	}
	if (self->urlCache.size() >= kMaxCachedUrls)
		self->urlCache.clear();
	self->urlCache[request->cacheKey] = url;
	self->fetchBytes(request, url);
}

/*static*/ void VideoService::onApiFailed(VideoRequestRef request, std::string error)
{
	if (!request || request->isCancelled() || !request->service)
		return;
}

void VideoService::fetchBytes(const VideoRequestRef& request, const std::string& url)
{
	boost::thread([request, url, this]() mutable {
		boost::shared_ptr<std::string> bytes(new std::string());
		try {
			RBX::Http http(url);
			http.get(*bytes);
		} catch (RBX::base_exception& e) {
			return;
		}
		if (bytes->empty()) {
			return;
		}
		scheduleBytes(request, boost::shared_ptr<const std::string>(bytes));
	}).detach();
}

void VideoService::scheduleBytes(const VideoRequestRef& request, const boost::shared_ptr<const std::string>& bytes)
{
	boost::mutex::scoped_lock lock(pendingResultsMutex);
	pendingResults.push_back(PendingResult(request, bytes, std::string()));
}

void VideoService::scheduleError(const VideoRequestRef& request, const std::string& reason)
{
	boost::mutex::scoped_lock lock(pendingResultsMutex);
	pendingResults.push_back(PendingResult(request, boost::shared_ptr<const std::string>(), reason));
}

void VideoService::finishWithError(const VideoRequestRef& request, const std::string& reason)
{
	pendingRequests.erase(request.get());
	VideoRequest::ErrorCallback callback = request->onError;
	if (callback)
		callback(reason);
}

} // namespace RBX