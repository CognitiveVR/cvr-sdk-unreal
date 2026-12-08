/*
** Copyright (c) 2026 Cognitive3D, Inc. All rights reserved.
*/

// The pose stream for one session, on the game thread: hands commands to the encode thread
// (FC3DPoseWorker) and posts the parts it returns through FNetwork::PostPose. Owned by
// FDynamicObjectManager, which drives it (Update every frame, flushes, the end).
#pragma once

#include "CoreMinimal.h"
#include "C3DPoseWorker.h"
#include "C3DTicker.h"

class FAnalyticsProviderCognitive3D;

class FC3DPoseUploader
{
public:
	// OnTick runs on the core ticker every frame, before Update: the owner's scene check.
	FC3DPoseUploader(TSharedPtr<FAnalyticsProviderCognitive3D> Provider, const FC3DPoseScene& Scene, int64 BlockIntervalUs, bool bWriteSendLog, TFunction<void()> OnTick);
	~FC3DPoseUploader();

	// The scene the encode thread is recording in, as of the latest scene change sent to it.
	const FC3DPoseScene& GetScene() const { return Scene; }

	// A manifest send. Sends queued before the next sample, Update or flush share one part.
	void QueueManifest(c3d::pose::Manifest&& Manifest);
	// A sample's buffers: reused from an earlier sample when the encode thread has returned one.
	void AcquireSample(c3d::pose::PoseSample& Out);
	void AddSample(const std::string& Id, c3d::pose::PoseSample&& Sample, int64 TakenUs);
	// The rig's open block is closed; the id may come back later in the session.
	void Remove(const std::string& Id);
	// Spec §10.1 rule 5. With NewScene, the parts after the flush carry it and every live rig's
	// manifest is sent again. Waits up to WaitSeconds for the flush's last part, then posts
	// what is ready; the rest is posted by later Updates.
	void Flush(c3d::pose::FlushTrigger Trigger, const FC3DPoseScene* NewScene, double WaitSeconds);
	// Session end: the end flush, then the encode thread stops. Waits up to WaitSeconds.
	void End(double WaitSeconds);

	// Sends queued manifests and posts finished parts. Runs every frame on the core ticker
	// (which ticks while the game is paused), from Start until End.
	void Update();

	uint64 RepairedRotations() const;

private:
	void SendQueuedManifests();
	void PostReady();
	void WriteSendLog(const FC3DPosePart& Part);

	bool Tick(float DeltaTime);

	TSharedPtr<FAnalyticsProviderCognitive3D> Provider;
	TFunction<void()> OnTick;
	FC3DTickerHandle TickHandle;
	TUniquePtr<FC3DPoseWorker> Worker;
	FC3DPoseScene Scene;
	FString SessionId;
	std::vector<c3d::pose::Manifest> QueuedManifests;
	uint64 FinalRepairedRotations = 0;

	bool bWriteSendLog = false;
	FString SendLogDirectory;
	TArray<FString> SendLogLines;
};
