/*
** Copyright (c) 2024 Cognitive3D, Inc. All rights reserved.
*/
#pragma once

#include "Cognitive3D/Private/ExitPoll.h"
#include "Cognitive3D/Private/LocalCache.h"
#include "Http.h"
#include "TimerManager.h"
#include "Cognitive3D/Private/C3DPose/C3DTicker.h"

class FAnalyticsProviderCognitive3D;
class FC3DPoseCache;
class HttpInterface;
class FCognitiveExitPollResponse;
class FLocalCache;
struct FExitPollQuestionSet;
struct FExitPollResponse;


	class FNetwork
	{
	private:
		FHttpModule* Http = nullptr;
		FString Gateway;
		TSharedPtr<FAnalyticsProviderCognitive3D> cog;
		bool hasErrorResponse = false;
		bool isUploadingFromCache = false;
		FHttpRequestPtr localCacheRequest;
		FString TArrayToString(const TArray<uint8> data, int32 count);
		bool CacheRequest(FHttpRequestPtr Request);
		void BeginCacheUpload();
		void BackOffAfterFailure();

		struct FPendingDelivery
		{
			FPendingDelivery(FHttpRequestPtr InRequest, bool bInCachedCopy) : Request(InRequest), bCachedCopy(bInCachedCopy) {}
			FHttpRequestPtr Request;
			bool bCachedCopy;
		};
		TArray<FPendingDelivery> PendingDeliveries;
		bool HasCachedCopyInFlight() const;

		//
		int32 VariableDelayMultiplier = 0;
		int32 VariableDelayTime = 60;
		float LocalCacheLoopDelay = 2.0f;
		bool IsServerUnreachable = false;
		FTimerHandle TimerHandle;
		FTimerHandle TimerHandleShortDelay;

		// The pose stream (POST /v0/pose): one packed PosePayload per post.
		struct FPosePost
		{
			TArray<uint8> Body;
			FString SessionId;
			uint32 Part = 0;
			int32 Retries = 0;
			// Set on a resend from the pose cache: the file to delete once it is done with.
			FString CachePath;
		};
		TSharedPtr<FC3DPoseCache> PoseCache;
		// Cached parts being posted, so the same file is never posted twice at once.
		TSet<FString> PoseCachePosting;
		bool bPoseCacheResending = false;
		bool bPoseRefusalSaid = false;
		// Cleared in the destructor, so a retry scheduled on the ticker never runs on a dead FNetwork.
		TSharedPtr<bool, ESPMode::ThreadSafe> PoseAlive;
		void SendPose(TSharedPtr<FPosePost> Post);
		void OnPoseResponse(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bWasSuccessful, TSharedPtr<FPosePost> Post);
		void CachePose(const FPosePost& Post);

	public:
		FNetwork();
		~FNetwork();

		// Posts one pose part. A 400 is dropped; a 500 is retried with the same body; no reply,
		// a timeout or any other failure puts the part in the pose cache, resent after the next
		// successful upload.
		void PostPose(TArray<uint8>&& Body, const FString& SessionId, uint32 Part);
		// Posts the next cached pose part, if none is being posted already.
		void ResendCachedPose();

		void NetworkCall(FString suburl, FString contents, bool copyDataToCache);
		void OnSessionDataResponse(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bWasSuccessful, bool bAlreadyCached = false);
		void OnLocalCacheResponse(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bWasSuccessful);
		bool HasErrorResponse();

		void OnExitPollResponseReceivedAsync(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bWasSuccessful);
		void NetworkExitPollGetQuestionSet(FString hook, FCognitiveExitPollResponse& response);
		void NetworkExitPollPostResponse(FExitPollQuestionSet currentQuestionSetName, FExitPollResponse Responses);


		void SessionEnd();
		void FinishPendingDeliveries(double TimeoutSeconds);
		void RequestLocalCache();
		void ResetVariableTimer();
	};
