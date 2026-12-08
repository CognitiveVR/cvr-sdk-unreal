/*
** Copyright (c) 2026 Cognitive3D, Inc. All rights reserved.
*/

#include "C3DPoseUploader.h"
#include "Cognitive3D/Public/Cognitive3D.h"
#include "Cognitive3D/Public/Cognitive3DProvider.h"
#include "Cognitive3D/Private/C3DNetwork/Network.h"
#include "Cognitive3D/Private/C3DUtil/CognitiveLog.h"
#include "HAL/Event.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

FC3DPoseUploader::FC3DPoseUploader(TSharedPtr<FAnalyticsProviderCognitive3D> InProvider, const FC3DPoseScene& InScene, int64 BlockIntervalUs, bool bInWriteSendLog, TFunction<void()> InOnTick)
	: Provider(InProvider)
	, OnTick(MoveTemp(InOnTick))
	, Scene(InScene)
	, bWriteSendLog(bInWriteSendLog)
{
	SessionId = Provider->GetSessionID();

	FC3DPoseWorkerConfig Config;
	Config.BlockIntervalUs = BlockIntervalUs;
	Config.bWriteSendLog = bWriteSendLog;
	Config.Header.user_id = TCHAR_TO_UTF8(*Provider->GetDeviceID());
	Config.Header.session_id = TCHAR_TO_UTF8(*SessionId);
	Config.Header.scene_id = TCHAR_TO_UTF8(*Scene.Id);
	Config.Header.scene_version = static_cast<uint32_t>(FMath::Max(Scene.Version, 0));
	Config.Header.session_start_ms = static_cast<uint64_t>(FMath::Max<int64>(FMath::RoundToDouble(Provider->GetSessionTimestamp() * 1000.0), 0));
	Config.Header.sdk_version = Cognitive3D_SDK_VERSION;
	Worker = MakeUnique<FC3DPoseWorker>(Config);

	if (bWriteSendLog)
	{
		SendLogDirectory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Cognitive3D"), TEXT("PoseSendLog"),
			FPaths::MakeValidFileName(SessionId, TEXT('_')));
		FCognitiveLog::Info("Cognitive3D pose: writing posted bodies and the send log to " + SendLogDirectory);
	}

	TickHandle = C3DAddTicker(FTickerDelegate::CreateRaw(this, &FC3DPoseUploader::Tick));
}

FC3DPoseUploader::~FC3DPoseUploader()
{
	C3DRemoveTicker(TickHandle);
	if (Worker.IsValid())
	{
		Worker->StopAndJoin();
		PostReady();
	}
}

void FC3DPoseUploader::QueueManifest(c3d::pose::Manifest&& Manifest)
{
	// One send per id per part (rule 6): a second send of the same id waits for the next part.
	for (const c3d::pose::Manifest& Queued : QueuedManifests)
	{
		if (Queued.manifest_id == Manifest.manifest_id)
		{
			SendQueuedManifests();
			break;
		}
	}
	QueuedManifests.push_back(MoveTemp(Manifest));
}

void FC3DPoseUploader::SendQueuedManifests()
{
	if (QueuedManifests.empty() || !Worker.IsValid())
	{
		return;
	}
	FC3DPoseCommand Command;
	Command.Kind = FC3DPoseCommand::EKind::Manifests;
	Command.Manifests = MoveTemp(QueuedManifests);
	QueuedManifests.clear();
	Worker->Push(MoveTemp(Command));
}

void FC3DPoseUploader::AcquireSample(c3d::pose::PoseSample& Out)
{
	if (!Worker.IsValid() || !Worker->PopSpareSample(Out))
	{
		Out = c3d::pose::PoseSample();
	}
	Out.enabled.reset();
}

void FC3DPoseUploader::AddSample(const std::string& Id, c3d::pose::PoseSample&& Sample, int64 TakenUs)
{
	if (!Worker.IsValid())
	{
		return;
	}
	// A rig's manifest goes to the encode thread before its first sample.
	SendQueuedManifests();
	FC3DPoseCommand Command;
	Command.Kind = FC3DPoseCommand::EKind::Sample;
	Command.Id = Id;
	Command.Sample = MoveTemp(Sample);
	Command.TakenUs = TakenUs;
	Worker->Push(MoveTemp(Command));
}

void FC3DPoseUploader::Remove(const std::string& Id)
{
	if (!Worker.IsValid())
	{
		return;
	}
	SendQueuedManifests();
	FC3DPoseCommand Command;
	Command.Kind = FC3DPoseCommand::EKind::Remove;
	Command.Id = Id;
	Worker->Push(MoveTemp(Command));
}

void FC3DPoseUploader::Flush(c3d::pose::FlushTrigger Trigger, const FC3DPoseScene* NewScene, double WaitSeconds)
{
	if (!Worker.IsValid())
	{
		return;
	}
	SendQueuedManifests();

	FC3DPoseCommand Command;
	Command.Kind = FC3DPoseCommand::EKind::Flush;
	Command.Trigger = Trigger;
	if (NewScene != nullptr)
	{
		Command.bChangeScene = true;
		Command.NewScene = *NewScene;
		Scene = *NewScene;
	}
	TSharedPtr<FC3DPoseFlushTicket, ESPMode::ThreadSafe> Ticket;
	if (WaitSeconds > 0.0)
	{
		Ticket = MakeShared<FC3DPoseFlushTicket, ESPMode::ThreadSafe>();
		Command.Ticket = Ticket;
	}
	Worker->Push(MoveTemp(Command));

	if (Ticket.IsValid() && !Ticket->Done->Wait(FTimespan::FromSeconds(WaitSeconds)))
	{
		FCognitiveLog::Warning(FString::Printf(TEXT("Cognitive3D pose: the %s flush took longer than %.1f s; its last parts are posted when ready"),
			UTF8_TO_TCHAR(c3d::pose::FlushReason(Trigger)), WaitSeconds));
	}
	PostReady();
}

void FC3DPoseUploader::End(double WaitSeconds)
{
	if (!Worker.IsValid())
	{
		return;
	}
	Flush(c3d::pose::FlushTrigger::kEnd, nullptr, WaitSeconds);

	// The thread runs whatever is left as it stops; at session end nothing else is pushed.
	const double Start = FPlatformTime::Seconds();
	Worker->StopAndJoin();
	const double Waited = FPlatformTime::Seconds() - Start;
	if (Waited > 1.0)
	{
		FCognitiveLog::Warning(FString::Printf(TEXT("Cognitive3D pose: the encode thread took %.1f s to stop"), Waited));
	}
	PostReady();
	FinalRepairedRotations = Worker->RepairedRotations();
	Worker.Reset();
	C3DRemoveTicker(TickHandle);
}

bool FC3DPoseUploader::Tick(float DeltaTime)
{
	if (OnTick)
	{
		OnTick();
	}
	Update();
	return true;
}

void FC3DPoseUploader::Update()
{
	SendQueuedManifests();
	PostReady();
}

uint64 FC3DPoseUploader::RepairedRotations() const
{
	return Worker.IsValid() ? Worker->RepairedRotations() : FinalRepairedRotations;
}

void FC3DPoseUploader::PostReady()
{
	if (!Worker.IsValid())
	{
		return;
	}
	FC3DPosePart Part;
	while (Worker->PopPart(Part))
	{
		if (bWriteSendLog)
		{
			WriteSendLog(Part);
		}
		if (Provider.IsValid() && Provider->network.IsValid())
		{
			Provider->network->PostPose(MoveTemp(Part.Body), SessionId, Part.Part);
		}
		Part = FC3DPosePart();
	}
}

// Spec §10.4: every body posted, captured before sending, and one send-log line per block part,
// as `python -m c3d_stream_formatter.pose.uploads <dir> --send-log <dir>/send_log.json` reads them.
void FC3DPoseUploader::WriteSendLog(const FC3DPosePart& Part)
{
	FFileHelper::SaveArrayToFile(Part.Body, *FPaths::Combine(SendLogDirectory, FString::Printf(TEXT("part_%u.bin"), Part.Part)));
	if (Part.SendLogLine.IsEmpty())
	{
		return;
	}
	SendLogLines.Add(Part.SendLogLine);
	const FString Json = TEXT("[\n") + FString::Join(SendLogLines, TEXT(",\n")) + TEXT("\n]\n");
	FFileHelper::SaveStringToFile(Json, *FPaths::Combine(SendLogDirectory, TEXT("send_log.json")));
}
