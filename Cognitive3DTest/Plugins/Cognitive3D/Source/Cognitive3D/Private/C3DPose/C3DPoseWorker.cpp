/*
** Copyright (c) 2026 Cognitive3D, Inc. All rights reserved.
*/

#include "C3DPoseWorker.h"
#include "Cognitive3D/Private/C3DUtil/CognitiveLog.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/RunnableThread.h"

namespace
{
	// How often the thread wakes with nothing pushed: the host-clock block closes and the
	// queue's timer are checked at least this often (spec §10.1 rule 3 asks for once a second).
	constexpr uint32 WakeMs = 100;
	// Spare sample buffers handed back to the game thread at most.
	constexpr int32 MaxSpareSamples = 64;

	FString ToFString(const std::string& S)
	{
		return FString(UTF8_TO_TCHAR(S.c_str()));
	}
}

FC3DPoseFlushTicket::FC3DPoseFlushTicket()
{
	Done = FPlatformProcess::GetSynchEventFromPool(true);
}

FC3DPoseFlushTicket::~FC3DPoseFlushTicket()
{
	FPlatformProcess::ReturnSynchEventToPool(Done);
	Done = nullptr;
}

int64 FC3DPoseWorker::NowUs()
{
	// QueryPerformanceCounter / CLOCK_MONOTONIC: never steps with the wall clock.
	return static_cast<int64>(FPlatformTime::Seconds() * 1e6);
}

FC3DPoseWorker::FC3DPoseWorker(const FC3DPoseWorkerConfig& InConfig)
	: Config(InConfig)
	, Header(InConfig.Header)
{
	WakeEvent = FPlatformProcess::GetSynchEventFromPool(false);
	Thread = FRunnableThread::Create(this, TEXT("C3DPoseEncode"), 0, TPri_BelowNormal);
}

FC3DPoseWorker::~FC3DPoseWorker()
{
	StopAndJoin();
	FPlatformProcess::ReturnSynchEventToPool(WakeEvent);
	WakeEvent = nullptr;
}

void FC3DPoseWorker::Push(FC3DPoseCommand&& Command)
{
	const bool bWake = Command.Kind != FC3DPoseCommand::EKind::Sample;
	Inbox.Enqueue(MoveTemp(Command));
	if (bWake)
	{
		WakeEvent->Trigger();
	}
}

void FC3DPoseWorker::Stop()
{
	bStopRequested = true;
	if (WakeEvent != nullptr)
	{
		WakeEvent->Trigger();
	}
}

void FC3DPoseWorker::StopAndJoin()
{
	if (Thread == nullptr)
	{
		return;
	}
	Stop();
	Thread->WaitForCompletion();
	delete Thread;
	Thread = nullptr;
}

uint32 FC3DPoseWorker::Run()
{
	while (!bStopRequested)
	{
		WakeEvent->Wait(WakeMs);
		Pass(false);
	}
	// Whatever was pushed before the stop still runs.
	Pass(true);
	return 0;
}

void FC3DPoseWorker::Pass(bool bDrainAll)
{
	FC3DPoseCommand Command;
	while (Inbox.Dequeue(Command))
	{
		Handle(Command);
		Command = FC3DPoseCommand();
	}

	// Rule 1's host-clock close: once the interval has passed since the open block's first
	// sample was taken, even if no sample has come since.
	const int64 Now = NowUs();
	for (auto& Entry : Rigs)
	{
		FRig& Rig = Entry.second;
		if (Rig.Encoder && Rig.Encoder->has_open_block() && Now - Rig.OpenedUs >= Config.BlockIntervalUs)
		{
			QueueBlocks(Entry.first, Rig, Rig.Encoder->Close(), 0);
		}
	}
	Emit(Queue.Tick(NowUs()));
	UpdateCounters();
}

void FC3DPoseWorker::Handle(FC3DPoseCommand& Command)
{
	switch (Command.Kind)
	{
	case FC3DPoseCommand::EKind::Manifests:
		HandleManifests(Command.Manifests);
		break;
	case FC3DPoseCommand::EKind::Sample:
		HandleSample(Command);
		break;
	case FC3DPoseCommand::EKind::Remove:
	{
		auto It = Rigs.find(Command.Id);
		if (It != Rigs.end() && It->second.Encoder)
		{
			QueueBlocks(It->first, It->second, It->second.Encoder->Close(), 0);
			It->second.bLive = false;
		}
		break;
	}
	case FC3DPoseCommand::EKind::Flush:
		HandleFlush(Command);
		break;
	}
}

FString FC3DPoseWorker::RigName(const std::string& Id) const
{
	auto It = Rigs.find(Id);
	if (It != Rigs.end() && !It->second.Manifest.name.empty())
	{
		return ToFString(It->second.Manifest.name) + TEXT(" (") + ToFString(Id) + TEXT(")");
	}
	return ToFString(Id);
}

// Spec §10.1 rule 6: the entries of one call share a part of their own, sent once every
// entry's firstSeq is known. A part with an empty scene would be refused, so while there is no
// scene the sends are only recorded on the encoders, and made when a scene starts.
void FC3DPoseWorker::HandleManifests(std::vector<c3d::pose::Manifest>& Manifests)
{
	std::vector<c3d::pose::ManifestSend> Sends;
	for (const c3d::pose::Manifest& Manifest : Manifests)
	{
		c3d::pose::ManifestSend Send;
		if (ApplyManifest(Manifest, Send))
		{
			Sends.push_back(std::move(Send));
		}
	}
	SendManifestPart(Sends);
}

bool FC3DPoseWorker::ApplyManifest(const c3d::pose::Manifest& Manifest, c3d::pose::ManifestSend& OutSend)
{
	const std::string Problem = c3d::pose::ManifestProblem(Manifest);
	if (!Problem.empty())
	{
		FCognitiveLog::Warning(FString::Printf(TEXT("Cognitive3D pose: rig %s is not sent: %s"),
			*ToFString(Manifest.manifest_id), *ToFString(Problem)));
		return false;
	}

	FRig& Rig = Rigs[Manifest.manifest_id];
	std::vector<uint8_t> Groups;
	Groups.reserve(Manifest.joints.size());
	for (const c3d::pose::ManifestJoint& Joint : Manifest.joints)
	{
		Groups.push_back(Joint.groups);
	}

	bool bSameJoints = Rig.Encoder && Groups == Rig.Groups && Manifest.joints.size() == Rig.Manifest.joints.size();
	for (size_t j = 0; bSameJoints && j < Manifest.joints.size(); ++j)
	{
		bSameJoints = Manifest.joints[j].mesh_name == Rig.Manifest.joints[j].mesh_name;
	}

	if (bSameJoints)
	{
		// Rule 1: the send's firstSeq only once every block closed before it has its seq.
		QueueBlocks(Manifest.manifest_id, Rig, Rig.Encoder->ManifestSent(), 0);
		OutSend.first_seq = static_cast<uint32_t>(Rig.SeqBase + Rig.Encoder->first_seq());
	}
	else
	{
		if (Rig.Encoder)
		{
			QueueBlocks(Manifest.manifest_id, Rig, Rig.Encoder->Close(), 0);
			Rig.RepairsRetired += Rig.Encoder->repaired_rotations();
		}
		c3d::pose::EncoderOptions Options;
		Options.joint_groups = Groups;
		Options.block_interval_us = Config.BlockIntervalUs;
		// Centimetres: 0.01 cm (0.1 mm) per position step; 0.0001 per rotation and scale step.
		Options.steps.pos_step = 10'000'000;
		Options.steps.rot_step = 100'000;
		Options.steps.scale_step = 100'000;
		std::string Error;
		Rig.Encoder = c3d::pose::BlockEncoder::Create(Options, &Error);
		Rig.Groups = Groups;
		Rig.SeqBase = Rig.NextSeq;
		if (!Rig.Encoder)
		{
			FCognitiveLog::Warning(FString::Printf(TEXT("Cognitive3D pose: rig %s has no encoder (%s); it is not sent"),
				*ToFString(Manifest.manifest_id), *ToFString(Error)));
			Rigs.erase(Manifest.manifest_id);
			return false;
		}
		OutSend.first_seq = static_cast<uint32_t>(Rig.SeqBase);
	}
	Rig.Manifest = Manifest;
	Rig.bLive = true;
	OutSend.manifest = Manifest;
	return true;
}

void FC3DPoseWorker::SendManifestPart(const std::vector<c3d::pose::ManifestSend>& Sends)
{
	if (Sends.empty() || Header.scene_id.empty())
	{
		return;
	}
	Emit(Queue.ManifestPart(NowUs()), Sends);
}

void FC3DPoseWorker::HandleSample(FC3DPoseCommand& Command)
{
	auto It = Rigs.find(Command.Id);
	// No scene: the part would be refused, so nothing is recorded until one starts.
	if (It != Rigs.end() && It->second.Encoder && It->second.bLive && !Header.scene_id.empty())
	{
		FRig& Rig = It->second;
		if (Rig.Encoder->has_open_block() && Command.TakenUs - Rig.OpenedUs >= Config.BlockIntervalUs)
		{
			QueueBlocks(It->first, Rig, Rig.Encoder->Close(), 0);
		}
		const bool bHadOpen = Rig.Encoder->has_open_block();
		std::vector<c3d::pose::EncodedBlock> Closed;
		std::string Error;
		if (Rig.Encoder->AddSample(Command.Sample, &Closed, &Error))
		{
			if (!bHadOpen || !Closed.empty())
			{
				Rig.OpenedUs = Command.TakenUs;
			}
			QueueBlocks(It->first, Rig, MoveTemp(Closed), 0);
			if (!Rig.bRepairSaid && Rig.Encoder->repaired_rotations() > 0)
			{
				Rig.bRepairSaid = true;
				FCognitiveLog::Warning(FString::Printf(TEXT("Cognitive3D pose: rig %s was given a rotation of all zeros; it is sent as the joint's previous rotation and counted in c3d.stream.pose.repairedRotations (said once per rig)"),
					*RigName(It->first)));
			}
		}
		else if (!Rig.bRefusalSaid)
		{
			Rig.bRefusalSaid = true;
			FCognitiveLog::Warning(FString::Printf(TEXT("Cognitive3D pose: a sample of rig %s was refused (%s) (said once per rig)"),
				*RigName(It->first), *ToFString(Error)));
		}
	}

	// Hand the buffers back for reuse.
	if (SpareCount < MaxSpareSamples)
	{
		++SpareCount;
		SpareSamples.Enqueue(MoveTemp(Command.Sample));
	}
}

// Spec §10.1 rule 5: send the queue as it is, close every open block, send those, then (on a
// scene change) the new scene's manifests.
void FC3DPoseWorker::HandleFlush(FC3DPoseCommand& Command)
{
	const int Number = ++FlushCount;
	std::vector<c3d::pose::Send> Sends;
	Queue.StartFlush(NowUs(), Command.Trigger, Number, &Sends);
	Emit(MoveTemp(Sends));

	for (auto& Entry : Rigs)
	{
		if (Entry.second.Encoder && Entry.second.Encoder->has_open_block())
		{
			QueueBlocks(Entry.first, Entry.second, Entry.second.Encoder->Close(), Number);
		}
	}
	Emit(Queue.FinishFlush(NowUs(), Number));

	if (Command.bChangeScene)
	{
		Header.scene_id = TCHAR_TO_UTF8(*Command.NewScene.Id);
		Header.scene_version = static_cast<uint32_t>(FMath::Max(Command.NewScene.Version, 0));

		std::vector<c3d::pose::ManifestSend> ManifestSends;
		for (auto& Entry : Rigs)
		{
			FRig& Rig = Entry.second;
			if (!Rig.Encoder || !Rig.bLive)
			{
				continue;
			}
			QueueBlocks(Entry.first, Rig, Rig.Encoder->ManifestSent(), 0);
			c3d::pose::ManifestSend Send;
			Send.manifest = Rig.Manifest;
			Send.first_seq = static_cast<uint32_t>(Rig.SeqBase + Rig.Encoder->first_seq());
			ManifestSends.push_back(std::move(Send));
		}
		SendManifestPart(ManifestSends);
	}

	UpdateCounters();
	if (Command.Ticket.IsValid())
	{
		Command.Ticket->Done->Trigger();
	}
}

void FC3DPoseWorker::QueueBlocks(const std::string& Id, FRig& Rig, std::vector<c3d::pose::EncodedBlock>&& Blocks, int FlushNumber)
{
	for (c3d::pose::EncodedBlock& Block : Blocks)
	{
		c3d::pose::QueuedBlock Queued;
		Queued.manifest_id = Id;
		Queued.seq = Rig.SeqBase + Block.seq;
		Queued.start_us = Block.start_us;
		Queued.last_us = Block.last_us;
		Queued.sample_count = Block.sample_count;
		Queued.reset_before = Block.reset_before;
		Queued.bytes = Block.data.size();
		Queued.data = std::move(Block.data);
		Rig.NextSeq = Queued.seq + 1;
		// Rule 3: the entry time is the clock read as the block is added.
		Emit(Queue.Arrive(NowUs(), std::move(Queued), FlushNumber));
	}
}

void FC3DPoseWorker::Emit(std::vector<c3d::pose::Send>&& Sends)
{
	static const std::vector<c3d::pose::ManifestSend> NoManifests;
	for (c3d::pose::Send& Send : Sends)
	{
		Emit(std::move(Send), NoManifests);
	}
}

void FC3DPoseWorker::Emit(c3d::pose::Send&& Send, const std::vector<c3d::pose::ManifestSend>& Manifests)
{
	const std::vector<uint8_t> Bytes = c3d::pose::WriteEnvelope(Header, Manifests, Send);

	FC3DPosePart Part;
	Part.Part = Send.part;
	Part.Body.Append(Bytes.data(), static_cast<int32>(Bytes.size()));
	if (Config.bWriteSendLog && Send.kind == c3d::pose::Send::Kind::kBlocks)
	{
		Part.SendLogLine = FString::Printf(TEXT("{\"part\": %u, \"queueStartUs\": %lld, \"sentUs\": %lld, \"reason\": \"%s\""),
			Send.part, static_cast<long long>(Send.queue_start_us), static_cast<long long>(Send.sent_us), *ToFString(Send.reason));
		if (Send.flush > 0)
		{
			Part.SendLogLine += FString::Printf(TEXT(", \"flush\": %d"), Send.flush);
		}
		Part.SendLogLine += TEXT("}");
	}
	Parts.Enqueue(MoveTemp(Part));
}

void FC3DPoseWorker::UpdateCounters()
{
	uint64 Total = 0;
	for (const auto& Entry : Rigs)
	{
		Total += Entry.second.RepairsRetired + (Entry.second.Encoder ? Entry.second.Encoder->repaired_rotations() : 0);
	}
	RepairedTotal.store(Total);
}
