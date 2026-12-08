/*
** Copyright (c) 2024 Cognitive3D, Inc. All rights reserved.
*/

#pragma once

#include "Cognitive3D/Public/C3DCommonTypes.h"
#include "TimerManager.h"

class UCognitive3DBlueprints;
class UDynamicObject;
class FAnalyticsProviderCognitive3D;
class FJsonObject;
class FJsonValueObject;
class FC3DPoseUploader;
class FSceneData;

class COGNITIVE3D_API FDynamicObjectManager
{
	friend class FAnalyticsProviderCognitive3D;
	friend class FAnalyticsCognitive3D;

private:
	TArray<FDynamicObjectSnapshot> snapshots;
	TArray<FDynamicObjectManifestEntry> manifest;
	TArray<FDynamicObjectManifestEntry> newManifest;
	TArray<TSharedPtr<FDynamicObjectId>> allObjectIds;
	int32 jsonPart = 1;
	int32 MaxSnapshots = 64;

	int32 AutoTimer = 10;
	float LastSendTime = -60;
	FTimerHandle AutoSendHandle;
	FString DynamicObjectFileType;

	TSharedPtr<FAnalyticsProviderCognitive3D> cogProvider;

	FDynamicObjectManager();
	UFUNCTION()
	void OnSessionBegin();
	UFUNCTION()
	void OnPreSessionEnd();
	UFUNCTION()
	void OnPostSessionEnd();

public:
	void AddSnapshot(FDynamicObjectSnapshot snapshot);
	bool HasRegisteredObjectId(const FString id);
	void RegisterObjectId(FString MeshName, FString Id, FString ActorName, bool IsController, bool IsRightController, FString ControllerName);
	void CacheControllerPointer(UDynamicObject* object, bool isRight);
	UFUNCTION()
	void SendData(bool copyDataToCache);
	TArray<FDynamicObjectManifestEntry> GetDynamicsManifest();

	///returns a DynamicObjectId instance. Generates a new instance (can reuse an unused instance if id source is generated)
	TSharedPtr<FDynamicObjectId> GetUniqueObjectId(const FString meshName);
	void UnregisterId(const FString id);
private:
	TArray<TSharedPtr<FJsonValueObject>> DynamicSnapshotsToString();
	TSharedPtr<FJsonObject> DynamicObjectManifestToString();
	TSharedPtr<FDynamicObjectId> GetUniqueId(FString meshName);
	TSharedPtr<FJsonValueObject> WriteSnapshotToJson(FDynamicObjectSnapshot snapshot);

public:
	float GetLastSendTime() { return LastSendTime; }
	int32 GetPartNumber() { return jsonPart; }
	int32 GetDataPoints() { return snapshots.Num(); }
	int32 GetDynamicObjectCount() { return manifest.Num(); }

private:
	TWeakObjectPtr<UDynamicObject> LeftHandController;
	TWeakObjectPtr<UDynamicObject> RightHandController;

	// ---- Rigged characters (the pose stream) ----
public:
	~FDynamicObjectManager();

	// A Dynamic Object with bTrackSkeleton, once initialized in a session: builds its joints and
	// sends its manifest. Does nothing if the pose stream is off or the rig is already active.
	void RegisterRig(UDynamicObject* Rig);
	// Removed (destroyed, unloaded, deactivated): records its final sample, enabled=false, and
	// closes its open block.
	void UnregisterRig(UDynamicObject* Rig);
	// Flushes the pose stream (reason "scene") if the tracking scene changed since it last
	// looked. Rigs call it before every sample, so no sample is recorded under the wrong scene.
	void CheckPoseScene();
	FC3DPoseUploader* GetPoseUploader() const { return PoseUploader.Get(); }
	bool IsAppBackgrounded() const { return bAppBackgrounded; }
	int32 GetActiveRigCount() const { return ActiveRigs.Num(); }

private:
	void StartPoseStream();
	void EndPoseStream();
	void HandleApplicationWillEnterBackground();
	void HandleApplicationHasEnteredForeground();

	TUniquePtr<FC3DPoseUploader> PoseUploader;
	TArray<TWeakObjectPtr<UDynamicObject>> ActiveRigs;
	// The scene data the pose stream last saw, to notice a change cheaply.
	TWeakPtr<FSceneData> PoseSceneData;
	bool bAppBackgrounded = false;
	FDelegateHandle BackgroundHandle;
	FDelegateHandle ForegroundHandle;
};
