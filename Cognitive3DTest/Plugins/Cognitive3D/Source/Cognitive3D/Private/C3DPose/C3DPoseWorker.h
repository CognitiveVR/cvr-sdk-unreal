/*
** Copyright (c) 2026 Cognitive3D, Inc. All rights reserved.
*/

// The pose stream's encode thread. It owns everything the core (C3DPoseCore) needs to run in
// order: one BlockEncoder per rig, the session's UploadQueue and the envelope writer. The game
// thread hands it commands (manifests, samples, removals, flushes) through a queue and gets
// finished parts back, ready to post, through another.
//
// The plan put the UploadQueue on the game thread. It lives here instead, next to the
// encoders, as in the ROS 2 session: a manifest's firstSeq is known the moment the send is
// decided, a block enters the queue the moment it is encoded (spec §10.1 rule 3: the entry
// time is the clock read as it is added), and a flush runs start to finish in one place.
// The game thread only posts.
#pragma once

#include "CoreMinimal.h"
#include "HAL/Runnable.h"
#include "HAL/ThreadSafeBool.h"
#include "Containers/Queue.h"
#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <vector>

THIRD_PARTY_INCLUDES_START
#include "c3d/pose.hpp"
#include "c3d/pose_manifest.hpp"
#include "pose_queue.hpp"
#include "C3DPoseEnvelope.h"
THIRD_PARTY_INCLUDES_END

class FRunnableThread;
class FEvent;

// The scene a part's data was recorded in.
struct FC3DPoseScene
{
	FString Id;
	int32 Version = 0;

	bool IsValid() const { return !Id.IsEmpty(); }
	bool operator==(const FC3DPoseScene& O) const { return Id == O.Id && Version == O.Version; }
	bool operator!=(const FC3DPoseScene& O) const { return !(*this == O); }
};

// Signalled by the encode thread when a flush has sent its last part.
struct FC3DPoseFlushTicket
{
	FEvent* Done = nullptr;
	FC3DPoseFlushTicket();
	~FC3DPoseFlushTicket();
};

struct FC3DPoseCommand
{
	enum class EKind : uint8 { Manifests, Sample, Remove, Flush };
	EKind Kind = EKind::Sample;

	std::string Id;                                   // Sample, Remove
	std::vector<c3d::pose::Manifest> Manifests;      // Manifests: one call, one part
	c3d::pose::PoseSample Sample;                    // Sample
	int64 TakenUs = 0;                               // Sample: the monotonic clock when taken
	c3d::pose::FlushTrigger Trigger = c3d::pose::FlushTrigger::kEnd; // Flush
	bool bChangeScene = false;                       // Flush: afterwards, record in NewScene
	FC3DPoseScene NewScene;
	TSharedPtr<FC3DPoseFlushTicket, ESPMode::ThreadSafe> Ticket;
};

// One part, ready to post.
struct FC3DPosePart
{
	TArray<uint8> Body;
	uint32 Part = 0;
	// A block part's send-log line (spec §10.4), without the surrounding list; empty on a
	// manifest part.
	FString SendLogLine;
};

struct FC3DPoseWorkerConfig
{
	int64 BlockIntervalUs = c3d::pose::kDefaultBlockIntervalUs;
	c3d::pose::EnvelopeHeader Header; // the scene fields are the session's first scene
	bool bWriteSendLog = false;
};

class FC3DPoseWorker : public FRunnable
{
public:
	explicit FC3DPoseWorker(const FC3DPoseWorkerConfig& Config);
	virtual ~FC3DPoseWorker();

	// Game thread. Commands run in the order they are pushed.
	void Push(FC3DPoseCommand&& Command);
	// Game thread: finished parts, in the order they were decided.
	bool PopPart(FC3DPosePart& Out) { return Parts.Dequeue(Out); }
	// Game thread: a sample whose buffers can be reused, if the encode thread has returned one.
	bool PopSpareSample(c3d::pose::PoseSample& Out)
	{
		if (!SpareSamples.Dequeue(Out))
		{
			return false;
		}
		--SpareCount;
		return true;
	}
	// Every encoder's repaired_rotations(), summed, as of the latest pass.
	uint64 RepairedRotations() const { return RepairedTotal.load(); }

	// Runs whatever is pushed, then stops the thread. Blocks until it has stopped.
	void StopAndJoin();

	// FRunnable
	virtual uint32 Run() override;
	virtual void Stop() override;

	static int64 NowUs();

private:
	struct FRig
	{
		std::unique_ptr<c3d::pose::BlockEncoder> Encoder;
		c3d::pose::Manifest Manifest;
		std::vector<uint8_t> Groups;
		// Blocks of an earlier encoder of this id keep their seq: the new one counts on.
		int64 SeqBase = 0;
		int64 NextSeq = 0;
		int64 OpenedUs = 0;
		bool bLive = false;
		bool bRefusalSaid = false;
		bool bRepairSaid = false;
		uint64 RepairsRetired = 0;
	};

	void Pass(bool bDrainAll);
	void Handle(FC3DPoseCommand& Command);
	void HandleManifests(std::vector<c3d::pose::Manifest>& Manifests);
	bool ApplyManifest(const c3d::pose::Manifest& Manifest, c3d::pose::ManifestSend& OutSend);
	void HandleSample(FC3DPoseCommand& Command);
	void HandleFlush(FC3DPoseCommand& Command);
	void QueueBlocks(const std::string& Id, FRig& Rig, std::vector<c3d::pose::EncodedBlock>&& Blocks, int FlushNumber);
	void Emit(std::vector<c3d::pose::Send>&& Sends);
	void Emit(c3d::pose::Send&& Send, const std::vector<c3d::pose::ManifestSend>& Manifests);
	void SendManifestPart(const std::vector<c3d::pose::ManifestSend>& Manifests);
	void UpdateCounters();
	FString RigName(const std::string& Id) const;

	FC3DPoseWorkerConfig Config;
	c3d::pose::EnvelopeHeader Header;
	c3d::pose::UploadQueue Queue;
	std::map<std::string, FRig> Rigs;
	int FlushCount = 0;

	TQueue<FC3DPoseCommand, EQueueMode::Spsc> Inbox;
	TQueue<FC3DPosePart, EQueueMode::Spsc> Parts;
	TQueue<c3d::pose::PoseSample, EQueueMode::Spsc> SpareSamples;
	std::atomic<int32> SpareCount{0};
	std::atomic<uint64> RepairedTotal{0};

	FEvent* WakeEvent = nullptr;
	FRunnableThread* Thread = nullptr;
	FThreadSafeBool bStopRequested = false;
};
