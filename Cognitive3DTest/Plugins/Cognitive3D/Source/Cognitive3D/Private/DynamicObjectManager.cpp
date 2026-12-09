/*
** Copyright (c) 2024 Cognitive3D, Inc. All rights reserved.
*/

#include "DynamicObjectManager.h"
#include "Cognitive3D/Public/Cognitive3D.h"
#include "Cognitive3D/Public/Cognitive3DProvider.h"
#include "Cognitive3D/Private/C3DNetwork/Network.h"
#include "Cognitive3D/Public/Cognitive3DBlueprints.h"
#include "Cognitive3D/Public/Cognitive3DActor.h"
#include "Cognitive3D/Public/DynamicObject.h"
#include "Analytics.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "UObject/UObjectIterator.h"
#include "Misc/CoreDelegates.h"
#include "Cognitive3D/Private/C3DPose/C3DPoseUploader.h"

namespace
{
	// How long session end and backgrounding wait for the pose flush's last part.
	constexpr double PoseFlushWaitSeconds = 3.0;

	FC3DPoseScene PoseSceneOf(const TSharedPtr<FSceneData>& Data)
	{
		FC3DPoseScene Scene;
		if (Data.IsValid())
		{
			Scene.Id = Data->Id;
			Scene.Version = Data->VersionNumber;
		}
		return Scene;
	}
}

FDynamicObjectManager::FDynamicObjectManager()
{
	cogProvider = FAnalyticsCognitive3D::Get().GetCognitive3DProvider().Pin();
}

FDynamicObjectManager::~FDynamicObjectManager()
{
	EndPoseStream();
}

void FDynamicObjectManager::OnSessionBegin()
{
	//should all these be reset? will dynamic object components correctly re-add themselves?
	//do they manage their registration outside of sessions?

	snapshots.Empty();
	manifest.Empty();
	newManifest.Empty();
	allObjectIds.Empty();
	jsonPart = 1;

	MaxSnapshots = 64;
	FString ValueReceived;

	FString C3DSettingsPath = cogProvider->GetSettingsFilePathRuntime();
	GConfig->LoadFile(C3DSettingsPath);

	ValueReceived = FAnalytics::Get().GetConfigValueFromIni(C3DSettingsPath, "/Script/Cognitive3D.Cognitive3DSettings", "DynamicDataLimit", false);
	if (ValueReceived.Len() > 0)
	{
		int32 dynamicLimit = FCString::Atoi(*ValueReceived);
		if (dynamicLimit > 0)
		{
			MaxSnapshots = dynamicLimit;
		}
	}

	ValueReceived = FAnalytics::Get().GetConfigValueFromIni(C3DSettingsPath, "/Script/Cognitive3D.Cognitive3DSettings", "DynamicAutoTimer", false);
	if (ValueReceived.Len() > 0)
	{
		int32 parsedValue = FCString::Atoi(*ValueReceived);
		if (parsedValue > 0)
		{
			AutoTimer = parsedValue;
		}
	}

	StartPoseStream();

	auto world = ACognitive3DActor::GetCognitiveSessionWorld();
	if (world == nullptr)
	{
		GLog->Log("FDynamicObjectManager::StartSession world from ACognitive3DActor is null!");
		return;
	}
	world->GetTimerManager().SetTimer(AutoSendHandle, FTimerDelegate::CreateRaw(this, &FDynamicObjectManager::SendData, false), AutoTimer, true);
}

//this is used when generating a simple unique id at runtime
TSharedPtr<FDynamicObjectId> FDynamicObjectManager::GetUniqueId(FString meshName)
{
	TSharedPtr<FDynamicObjectId> freeId;
	static int32 originalId = 1000;
	originalId++;

	freeId = MakeShareable(new FDynamicObjectId(FString::FromInt(originalId), meshName));
	return freeId;
}

void FDynamicObjectManager::UnregisterId(const FString id)
{
	for (int32 i = 0; i < allObjectIds.Num(); i++)
	{
		if (allObjectIds[i].IsValid() == false) { continue; }
		if (allObjectIds[i]->Id != id) { continue; }

		allObjectIds[i]->Used = false;
		break;
	}
}

TSharedPtr<FDynamicObjectId> FDynamicObjectManager::GetUniqueObjectId(const FString meshName)
{
	//ObjectId from DynamicObject and ObjectId in allObjectIds aren't pointing to the same object
	//look for an unused dynamic object id instance
	for (int32 i = 0; i < allObjectIds.Num(); i++)
	{
		if (allObjectIds[i].IsValid() == false) { continue; }
		if (allObjectIds[i]->Used == true) { continue; }
		if (allObjectIds[i]->MeshName != meshName) { continue; }

		allObjectIds[i]->Used = true;
		return allObjectIds[i];
	}

	//create a new dynamic object id instance. it will be registered into allObjectIds when the dynamic calls RegisterObjectId
	TSharedPtr<FDynamicObjectId> freeId;
	static int32 originalId = 1000;
	originalId++;
	freeId = MakeShareable(new FDynamicObjectId(FString::FromInt(originalId), meshName));
	return freeId;
}


bool FDynamicObjectManager::HasRegisteredObjectId(FString id)
{
	FDynamicObjectManifestEntry entry;
	bool foundEntry = false;
	for (int32 i = 0; i < manifest.Num(); i++)
	{
		if (manifest[i].Id == id)
		{
			foundEntry = true;
			break;
		}
	}
	return foundEntry;
}

//should be rewritten to return an objectid and take some arguments
void FDynamicObjectManager::RegisterObjectId(FString MeshName, FString Id, FString ActorName, bool IsController, bool IsRightController, FString ControllerType)
{
	if (Id.IsEmpty())
	{
		return;
	}

	//check if object with Id already existst in allObjectIds. if so, don't add it to the list again
	bool containsId = false;
	for (int32 i = 0; i < allObjectIds.Num(); i++)
	{
		if (!allObjectIds[i].IsValid())
		{
			//temporary fix. see T-8820 for details
			continue;
		}
		if (allObjectIds[i]->Id == Id)
		{
			containsId = true;
			break;
		}
	}
	if (containsId == false)
	{
		TSharedPtr<FDynamicObjectId> ObjectID = MakeShareable(new FDynamicObjectId(Id, MeshName));
		allObjectIds.Add(ObjectID);
	}

	FDynamicObjectManifestEntry entry = FDynamicObjectManifestEntry(Id, ActorName, MeshName);
	if (IsController)
	{
		entry.ControllerType = ControllerType;
		entry.IsRight = IsRightController;
	}
	manifest.Add(entry);
	newManifest.Add(entry);
}

void FDynamicObjectManager::CacheControllerPointer(UDynamicObject* object, bool isRight)
{
	if (isRight)
	{
		RightHandController = object;
	}
	else
	{
		LeftHandController = object;
	}
}

TSharedPtr<FJsonValueObject> FDynamicObjectManager::WriteSnapshotToJson(FDynamicObjectSnapshot snapshot)
{
	TSharedPtr<FJsonObject>snapObj = MakeShareable(new FJsonObject);

	//id
	snapObj->SetStringField("id", snapshot.id);

	//time
	snapObj->SetNumberField("time", snapshot.timestamp);

	//return MakeShareable(new FJsonValueObject(snapObj));

	//positions
	TArray<TSharedPtr<FJsonValue>> posArray;
	TArray<TSharedPtr<FJsonValue>> scaleArray;
	TSharedPtr<FJsonValueNumber> JsonValue;

	const double unitScale = cogProvider.IsValid() ? cogProvider->GetPositionUnitScale() : 1.0;
	JsonValue = MakeShareable(new FJsonValueNumber(snapshot.position.X * unitScale)); //right
	posArray.Add(JsonValue);
	JsonValue = MakeShareable(new FJsonValueNumber(snapshot.position.Y * unitScale)); //up
	posArray.Add(JsonValue);
	JsonValue = MakeShareable(new FJsonValueNumber(snapshot.position.Z * unitScale));  //forward
	posArray.Add(JsonValue);

	snapObj->SetArrayField("p", posArray);

	//rotation
	TArray<TSharedPtr<FJsonValue>> rotArray;

	JsonValue = MakeShareable(new FJsonValueNumber(-snapshot.rotation.X));
	rotArray.Add(JsonValue);
	JsonValue = MakeShareable(new FJsonValueNumber(snapshot.rotation.Y));
	rotArray.Add(JsonValue);
	JsonValue = MakeShareable(new FJsonValueNumber(snapshot.rotation.Z));
	rotArray.Add(JsonValue);
	JsonValue = MakeShareable(new FJsonValueNumber(snapshot.rotation.W));
	rotArray.Add(JsonValue);

	snapObj->SetArrayField("r", rotArray);

	if (snapshot.hasScaleChanged)
	{
		//scale
		JsonValue = MakeShareable(new FJsonValueNumber(snapshot.scale.X));
		scaleArray.Add(JsonValue);
		JsonValue = MakeShareable(new FJsonValueNumber(snapshot.scale.Z));
		scaleArray.Add(JsonValue);
		JsonValue = MakeShareable(new FJsonValueNumber(snapshot.scale.Y));
		scaleArray.Add(JsonValue);

		snapObj->SetArrayField("s", scaleArray);
	}

	TArray<TSharedPtr<FJsonValueObject>> properties;

	TSharedPtr<FJsonObject> tempProperty = MakeShareable(new FJsonObject);
	for (auto& Elem : snapshot.BoolProperties)
	{
		tempProperty.Get()->Values.Empty();
		tempProperty->SetBoolField(Elem.Key, Elem.Value);
		TSharedPtr< FJsonValueObject > propertiesValue = MakeShareable(new FJsonValueObject(tempProperty));
		properties.Add(propertiesValue);
	}
	for (auto& Elem : snapshot.IntegerProperties)
	{
		tempProperty.Get()->Values.Empty();
		tempProperty->SetNumberField(Elem.Key, Elem.Value);
		TSharedPtr< FJsonValueObject > propertiesValue = MakeShareable(new FJsonValueObject(tempProperty));
		properties.Add(propertiesValue);
	}
	for (auto& Elem : snapshot.FloatProperties)
	{
		tempProperty.Get()->Values.Empty();
		tempProperty->SetNumberField(Elem.Key, Elem.Value);
		TSharedPtr< FJsonValueObject > propertiesValue = MakeShareable(new FJsonValueObject(tempProperty));
		properties.Add(propertiesValue);
	}
	for (auto& Elem : snapshot.StringProperties)
	{
		tempProperty.Get()->Values.Empty();
		tempProperty->SetStringField(Elem.Key, Elem.Value);
		TSharedPtr< FJsonValueObject > propertiesValue = MakeShareable(new FJsonValueObject(tempProperty));
		properties.Add(propertiesValue);
	}

	TArray< TSharedPtr<FJsonValue> > ObjArray;
	for (int32 i = 0; i < properties.Num(); i++)
	{
		ObjArray.Add(properties[i]);
	}

	if (ObjArray.Num() > 0)
	{
		snapObj->SetArrayField("properties", ObjArray);
	}

	if (snapshot.Buttons.Num() > 0)
	{
		//write button properties

		TSharedPtr<FJsonObject> buttons = MakeShareable(new FJsonObject);
		
		for (auto& Elem : snapshot.Buttons)
		{
			TSharedPtr<FJsonObject> button = MakeShareable(new FJsonObject);

			if (Elem.Value.IsVector)
			{
				button->SetNumberField("buttonPercent", Elem.Value.AxisValue);
				button->SetNumberField("x", Elem.Value.X);
				button->SetNumberField("y", Elem.Value.Y);
			}
			else
			{
				button->SetNumberField("buttonPercent", Elem.Value.AxisValue);
			}
			buttons->SetObjectField(Elem.Key, button);
		}

		snapObj->SetObjectField("buttons", buttons);
	}
	return MakeShareable(new FJsonValueObject(snapObj));
}

void FDynamicObjectManager::SendData(bool copyDataToCache)
{
	if (!cogProvider.IsValid() || !cogProvider->HasStartedSession())
	{
		return;
	}

	TSharedPtr<FSceneData> currentscenedata = cogProvider->GetCurrentSceneData();
	if (!currentscenedata.IsValid())
	{
		return;
	}

	if (newManifest.Num() + snapshots.Num() == 0)
	{
		return;
	}

	LastSendTime = UCognitive3DBlueprints::GetSessionDuration();

	TArray<TSharedPtr<FJsonValueObject>> EventArray = FDynamicObjectManager::DynamicSnapshotsToString();

	TSharedPtr<FJsonObject>wholeObj = MakeShareable(new FJsonObject);

	wholeObj->SetStringField("userid", cogProvider->GetDeviceID());
	if (!cogProvider->LobbyId.IsEmpty())
	{
		wholeObj->SetStringField("lobbyId", cogProvider->LobbyId);
	}
	wholeObj->SetNumberField("timestamp", cogProvider->GetSessionTimestamp());
	wholeObj->SetStringField("sessionid", cogProvider->GetSessionID());
	wholeObj->SetStringField("formatversion", "1.0");
	wholeObj->SetNumberField("part", jsonPart);
	jsonPart++;	

	if (newManifest.Num() > 0)
	{
		TSharedPtr<FJsonObject> ManifestObject = FDynamicObjectManager::DynamicObjectManifestToString();
		wholeObj->SetObjectField("manifest", ManifestObject);
		newManifest.Empty();
	}

	TArray< TSharedPtr<FJsonValue> > ObjArray;
	for (int32 i = 0; i < EventArray.Num(); i++)
	{
		ObjArray.Add(EventArray[i]);
	}

	if (ObjArray.Num() > 0)
	{
		wholeObj->SetArrayField("data", ObjArray);
	}


	FString OutputString;
	auto Writer = TJsonWriterFactory<>::Create(&OutputString);
	FJsonSerializer::Serialize(wholeObj.ToSharedRef(), Writer);
	cogProvider->network->NetworkCall("dynamics", OutputString, copyDataToCache);

	snapshots.Empty();
}

TArray<FDynamicObjectManifestEntry> FDynamicObjectManager::GetDynamicsManifest()
{
	return manifest;
}

TSharedPtr<FJsonObject> FDynamicObjectManager::DynamicObjectManifestToString()
{
	TSharedPtr<FJsonObject> manifestObject = MakeShareable(new FJsonObject);

	for (int32 i = 0; i != newManifest.Num(); ++i)
	{
		TSharedPtr<FJsonObject>entry = MakeShareable(new FJsonObject);
		entry->SetStringField("name", newManifest[i].Name);
		entry->SetStringField("mesh", newManifest[i].MeshName);
		entry->SetStringField("fileType", "gltf");
		if (!newManifest[i].ControllerType.IsEmpty())
		{
			entry->SetStringField("controllerType", newManifest[i].ControllerType);
			TSharedPtr<FJsonObject>controllerProps = MakeShareable(new FJsonObject);
			controllerProps->SetStringField("controller", newManifest[i].IsRight ? "right" : "left");
			entry->SetObjectField("properties", controllerProps);
		}

		manifestObject->SetObjectField(newManifest[i].Id, entry);
	}

	return manifestObject;
}

TArray<TSharedPtr<FJsonValueObject>> FDynamicObjectManager::DynamicSnapshotsToString()
{
	TArray<TSharedPtr<FJsonValueObject>> dataArray;

	for (int32 i = 0; i != snapshots.Num(); ++i)
	{
		dataArray.Add(FDynamicObjectManager::WriteSnapshotToJson(snapshots[i]));
	}
	return dataArray;
}

void FDynamicObjectManager::OnPreSessionEnd()
{
	//Q: should this delete the session manifest of dynamic objects? or just the outstanding snapshots?
	//A: clean up everything. this uobject will be destroyed as part of the Cognitive3Dprovider sessionEnd process

	// Runs before the components' own OnPreSessionEnd, so the pose stream's end flush does not
	// depend on the order they are called in.
	EndPoseStream();

	//record snapshots for all dynamic object components
	auto world = ACognitive3DActor::GetCognitiveSessionWorld();
	if (world == nullptr) { return; }

	for (TObjectIterator<UDynamicObject> Itr; Itr; ++Itr)
	{
		if (!IsValid(*Itr) || Itr->IsTemplate()) { continue; }
		if (Itr->GetWorld() != world) { continue; }
		Itr->MakeSnapshot(false);
	}
	world->GetTimerManager().ClearTimer(AutoSendHandle);
}

void FDynamicObjectManager::OnPostSessionEnd()
{
	//clean up variables
	allObjectIds.Empty();
	manifest.Empty();
	newManifest.Empty();
	jsonPart = 1;
}

void FDynamicObjectManager::AddSnapshot(FDynamicObjectSnapshot snapshot)
{
	snapshots.Add(snapshot);
	if (snapshots.Num() + newManifest.Num() > MaxSnapshots)
	{
		SendData(false);
	}
}

// ---- Rigged characters (the pose stream) --------------------------------------------------------

void FDynamicObjectManager::StartPoseStream()
{
	EndPoseStream();
	if (!cogProvider.IsValid())
	{
		return;
	}

	FString C3DSettingsPath = cogProvider->GetSettingsFilePathRuntime();
	FString ValueReceived = FAnalytics::Get().GetConfigValueFromIni(C3DSettingsPath, "/Script/Cognitive3D.Cognitive3DSettings", "bEnablePoseStream", false);
	if (ValueReceived.Len() > 0 && !FCString::ToBool(*ValueReceived))
	{
		return;
	}

	float IntervalSeconds = 5.0f;
	ValueReceived = FAnalytics::Get().GetConfigValueFromIni(C3DSettingsPath, "/Script/Cognitive3D.Cognitive3DSettings", "PoseBlockIntervalSeconds", false);
	if (ValueReceived.Len() > 0)
	{
		IntervalSeconds = FCString::Atof(*ValueReceived);
	}
	// The spec allows 0.1 to 10 s; the interval is fixed for the session.
	const int64 IntervalMs = FMath::Clamp<int64>(FMath::RoundToInt(IntervalSeconds * 1000.0f), 100, 10000);

	bool bWriteSendLog = false;
	ValueReceived = FAnalytics::Get().GetConfigValueFromIni(C3DSettingsPath, "/Script/Cognitive3D.Cognitive3DSettings", "bWritePoseSendLog", false);
	if (ValueReceived.Len() > 0)
	{
		bWriteSendLog = FCString::ToBool(*ValueReceived);
	}

	TSharedPtr<FSceneData> SceneData = cogProvider->GetCurrentSceneData();
	PoseSceneData = SceneData;
	bAppBackgrounded = false;
	PoseUploader = MakeUnique<FC3DPoseUploader>(cogProvider, PoseSceneOf(SceneData), IntervalMs * 1000, bWriteSendLog,
		[this]() { CheckPoseScene(); });
	cogProvider->SetSessionProperty("c3d.stream.pose.blockIntervalMs", static_cast<int32>(IntervalMs));

	BackgroundHandle = FCoreDelegates::ApplicationWillEnterBackgroundDelegate.AddRaw(this, &FDynamicObjectManager::HandleApplicationWillEnterBackground);
	ForegroundHandle = FCoreDelegates::ApplicationHasEnteredForegroundDelegate.AddRaw(this, &FDynamicObjectManager::HandleApplicationHasEnteredForeground);
}

void FDynamicObjectManager::EndPoseStream()
{
	if (BackgroundHandle.IsValid())
	{
		FCoreDelegates::ApplicationWillEnterBackgroundDelegate.Remove(BackgroundHandle);
		BackgroundHandle.Reset();
	}
	if (ForegroundHandle.IsValid())
	{
		FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Remove(ForegroundHandle);
		ForegroundHandle.Reset();
	}

	for (const TWeakObjectPtr<UDynamicObject>& Rig : ActiveRigs)
	{
		if (Rig.IsValid())
		{
			Rig->bRigRegistered = false;
		}
	}
	ActiveRigs.Empty();

	if (!PoseUploader.IsValid())
	{
		return;
	}
	// Session end and quit: send the queue as it is, close every rig's block, wait for the
	// encode thread, send what it closed.
	PoseUploader->End(PoseFlushWaitSeconds);
	if (cogProvider.IsValid() && cogProvider->HasStartedSession())
	{
		// Before the session's properties go out (FlushAndCacheEvents, after this).
		cogProvider->SetSessionProperty("c3d.stream.pose.repairedRotations", static_cast<int32>(FMath::Min<uint64>(PoseUploader->RepairedRotations(), MAX_int32)));
	}
	PoseUploader.Reset();
}

void FDynamicObjectManager::CheckPoseScene()
{
	if (!PoseUploader.IsValid() || !cogProvider.IsValid())
	{
		return;
	}
	TSharedPtr<FSceneData> SceneData = cogProvider->GetCurrentSceneData();
	if (SceneData == PoseSceneData.Pin())
	{
		return;
	}
	PoseSceneData = SceneData;
	const FC3DPoseScene Scene = PoseSceneOf(SceneData);
	if (Scene == PoseUploader->GetScene())
	{
		return;
	}
	// The old scene's blocks go out under the old scene, then every rig's manifest is sent again
	// under the new one.
	PoseUploader->Flush(c3d::pose::FlushTrigger::kScene, &Scene, 0.0);
}

void FDynamicObjectManager::RegisterRig(UDynamicObject* Rig)
{
	if (Rig == nullptr || !PoseUploader.IsValid() || Rig->bRigRegistered)
	{
		return;
	}
	CheckPoseScene();

	c3d::pose::Manifest Manifest;
	if (!Rig->BuildRig(Manifest))
	{
		return;
	}
	PoseUploader->QueueManifest(MoveTemp(Manifest));
	Rig->bRigRegistered = true;
	// Restated on the first sample: true, or false if tracking was turned off or the app is in
	// the background.
	Rig->RigPendingEnabled = Rig->bRigUserTracked && !bAppBackgrounded;
	ActiveRigs.AddUnique(Rig);
}

void FDynamicObjectManager::UnregisterRig(UDynamicObject* Rig)
{
	if (Rig == nullptr || !Rig->bRigRegistered)
	{
		return;
	}
	Rig->bRigRegistered = false;
	ActiveRigs.Remove(Rig);
	if (!PoseUploader.IsValid())
	{
		return;
	}
	// Spec rule 3.11: before sampling stops, the object's enabled=false sample.
	Rig->SampleRig(TOptional<bool>(false), true);
	PoseUploader->Remove(std::string(TCHAR_TO_UTF8(*Rig->RigManifestId)));
}

void FDynamicObjectManager::HandleApplicationWillEnterBackground()
{
	if (!PoseUploader.IsValid() || bAppBackgrounded)
	{
		return;
	}
	CheckPoseScene();
	for (const TWeakObjectPtr<UDynamicObject>& Rig : ActiveRigs)
	{
		if (Rig.IsValid())
		{
			Rig->SampleRig(TOptional<bool>(false), true);
		}
	}
	bAppBackgrounded = true;
	// A backgrounded app can be killed without warning: send everything now.
	PoseUploader->Flush(c3d::pose::FlushTrigger::kPause, nullptr, PoseFlushWaitSeconds);
}

void FDynamicObjectManager::HandleApplicationHasEnteredForeground()
{
	if (!bAppBackgrounded)
	{
		return;
	}
	bAppBackgrounded = false;
	for (const TWeakObjectPtr<UDynamicObject>& Rig : ActiveRigs)
	{
		if (Rig.IsValid())
		{
			Rig->RigPendingEnabled = Rig->bRigUserTracked;
		}
	}
}
