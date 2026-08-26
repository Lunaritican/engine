/* The Lunarix Project - Sukaira's Fridge (2024-2026) */
#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>
#include <boost/shared_ptr.hpp>
#include <boost/function.hpp>
#include <boost/thread/mutex.hpp>
#include <boost/thread.hpp>
#include "V8Tree/Service.h"
#include "Util/HeartbeatInstance.h"
#include "Util/ContentId.h"
#include "Util/AsyncHttpQueue.h"

namespace RBX {

extern const char* const sVideoService;

class VideoFrame;
class VideoService;

class VideoRequest
{
public:
	typedef boost::function<void(const boost::shared_ptr<const std::string>&)> BytesCallback;
	typedef boost::function<void(const std::string&)> ErrorCallback;
	void cancel();
	bool isCancelled() const { return cancelled; }

private:
	friend class VideoService;
	VideoRequest(VideoService* service, const ContentId& videoId, const BytesCallback& onBytes, const ErrorCallback& onError);
	VideoService* service;
	ContentId videoId;
	std::string cacheKey;
	BytesCallback onBytes;
	ErrorCallback onError;
	bool cancelled;
	bool triedApi;
};

typedef boost::shared_ptr<VideoRequest> VideoRequestRef;
class VideoService : public DescribedNonCreatable<VideoService, Instance, sVideoService, Reflection::ClassDescriptor::RUNTIME_LOCAL>, public Service, public HeartbeatInstance
{
private:
	typedef DescribedNonCreatable<VideoService, Instance, sVideoService, Reflection::ClassDescriptor::RUNTIME_LOCAL> Super;

public:
	VideoService();
	~VideoService();
	/*implement*/ virtual void onHeartbeat(const Heartbeat& event);
	/*override*/ void onServiceProvider(ServiceProvider* oldProvider, ServiceProvider* newProvider)
	{
		Super::onServiceProvider(oldProvider, newProvider);
		onServiceProviderHeartbeatInstance(oldProvider, newProvider);
	}
	void registerFrame(VideoFrame* frame);
	void unregisterFrame(VideoFrame* frame);
	VideoRequestRef requestVideo(const ContentId& videoId, const VideoRequest::BytesCallback& onBytes, const VideoRequest::ErrorCallback& onError);
	bool acquireDecoderSlot();
	void releaseDecoderSlot();
	int  getActiveDecoderCount() const { return activeDecoders; }
	bool getMuted() const { return muted; }
	void setMuted(bool value);
	bool getCodecAvailable() const;
	std::string getCodecStatusMessage() const;

private:
	struct PendingResult {
		VideoRequestRef request;
		boost::shared_ptr<const std::string> bytes;
		std::string error;
		PendingResult(const VideoRequestRef& req, const boost::shared_ptr<const std::string>& b, const std::string& e) : request(req), bytes(b), error(e) {}
	};
	static void onApiSucceeded(VideoRequestRef request, std::string body);
	static void onApiFailed(VideoRequestRef request, std::string error);
	static void onContentFetched(VideoRequestRef request, ContentId contentId, AsyncHttpQueue::RequestResult result);
	void fetchBytes(const VideoRequestRef& request, const std::string& url);
	void fallBackToAssetUrl(const VideoRequestRef& request);
	void finishWithError(const VideoRequestRef& request, const std::string& reason);
	void scheduleBytes(const VideoRequestRef& request, const boost::shared_ptr<const std::string>& bytes);
	void scheduleError(const VideoRequestRef& request, const std::string& reason);
	std::set<VideoFrame*> frames;
	std::map<std::string, std::string> urlCache;
	std::set<VideoRequest*> pendingRequests;
	std::vector<PendingResult> pendingResults;
	boost::mutex pendingResultsMutex;
	int activeDecoders;
	int maxConcurrentDecoders;
	bool muted;
};

} // namespace RBX