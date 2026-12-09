/*
** Copyright (c) 2024 Cognitive3D, Inc. All rights reserved.
*/

#pragma once

#include "Cognitive3D/Public/C3DCommonTypes.h"
#include "Components/SceneComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Cognitive3D/Public/C3DRigUtil.h"
#include "Misc/Optional.h"

#include "Engine/EngineTypes.h"
#include "DynamicObject.generated.h"

class UCustomEvent;
class UCognitive3DBlueprints;
class FDynamicObjectManager;
class FDynamicObjectId;
class UDynamicIdPoolAsset;
class FAnalyticsProviderCognitive3D;
class FAnalyticsCognitive3D;
namespace c3d { namespace pose { struct Manifest; } }

UENUM(BlueprintType)
enum class EIdSourceType : uint8
{
	CustomId,
	GeneratedId,
	PoolId
};

UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class COGNITIVE3D_API UDynamicObject : public USceneComponent
{
	friend class FAnalyticsProviderCognitive3D;
	friend class FDynamicObjectManager;

	GENERATED_BODY()

private:

	TSharedPtr<FAnalyticsProviderCognitive3D> cogProvider;
	FDynamicObjectManager* dynamicObjectManager = nullptr;
	float currentTime = 0;
	TSharedPtr<FDynamicObjectId> ObjectID;
	FVector LastPosition;
	FQuat LastRotation;
	FVector LastScale;
	bool HasInitialized = false;
	bool bPendingEnableSnapshot = false;
	FQuat LastSnapshotQuat = FQuat::Identity;

	//used to set unique object id from snapshot or when accessed from elsewhere
	void ValidateObjectId();

	//must be called after session begins - dynamicObjectManager doesn't exist until then - and holds all the dynamic object data
	UFUNCTION()
	void Initialize();
	UFUNCTION()
	void OnPostSessionEnd();
	UFUNCTION()
	void OnPreSessionEnd();

public:

	double ControllerSettleUntil = 0.0;

	FString ControllerInputImageName;

	//the name of the mesh to render on the dashboard
	UPROPERTY(EditAnywhere, Category = "Cognitive3D Analytics")
		FString MeshName;

	//group and id

	UPROPERTY(EditAnywhere, Category = "Cognitive3D Analytics")
		EIdSourceType IdSourceType;

	//the custom id for registering this dynamic object. recommended for non-spawned actors
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cognitive3D Analytics")
		FString CustomId = "";

	bool HasValidPoolId = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Cognitive3D Analytics")
		UDynamicIdPoolAsset* IDPool;

	//controllers

	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Cognitive3D Analytics")
		bool IsController = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Cognitive3D Analytics")
		bool IsRightController = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Cognitive3D Analytics")
		EC3DControllerType ControllerType;

	//snapshots

	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Cognitive3D Analytics")
		bool SyncUpdateWithPlayer = false;

	//time in seconds between checking if position and rotation updates need to be recorded
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Cognitive3D Analytics")
		float ControllerUpdateInterval = 0.1;

	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Cognitive3D Analytics")
		float DynamicUpdateInterval = 0.1;

	//distance in cm the object needs to move before sending an update
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Cognitive3D Analytics")
		float PositionThreshold = 1;

	//rotation in degrees the object needs to rotate before sending an update
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Cognitive3D Analytics")
		float RotationThreshold = 1;
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Cognitive3D Analytics")
	FRotator PreviousRotation; //initialized in beginplay

	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Cognitive3D Analytics")
		float ScaleThreshold = 0.1;

	//skeleton

	// Record this object's skeleton on the pose stream: every bone of the skinned meshes at and
	// below the component it is attached to, every frame. Its transform is not sent on the
	// dynamic object stream while this is set. Export it again after changing this.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cognitive3D Analytics|Skeleton")
		bool bTrackSkeleton = false;

	// Applied to the tracked meshes (the leader of each) when the rig is built. A cheaper option
	// saves CPU, but while the character is off-screen its pose freezes and the recording shows
	// it frozen.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = SetRigAnimTickOption, Category = "Cognitive3D Analytics|Skeleton", meta = (EditCondition = "bTrackSkeleton", EditConditionHides))
		EVisibilityBasedAnimTickOption RigAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;

	// Shows or hides the rig in the recording from the next sample on. Sampling goes on.
	UFUNCTION(BlueprintCallable, Category = "Cognitive3D Analytics|Skeleton")
		void SetRigTracked(bool bTracked);

	UFUNCTION(BlueprintPure, Category = "Cognitive3D Analytics|Skeleton")
		bool IsRigTracked() const { return bRigUserTracked; }

	UFUNCTION(BlueprintCallable, Category = "Cognitive3D Analytics|Skeleton")
		void SetRigAnimTickOption(EVisibilityBasedAnimTickOption Option);

	UDynamicObject();
	void TryGenerateMeshName();
	void TryGenerateCustomId();

	//engagements
	UPROPERTY()//need uproperty to keep from custom events from being garbage collected
		TMap<FString, UCustomEvent*> Engagements;

	// Alternate method for beginning a Custom Event and setting a Dynamic Object as the target using the DynamicObjectID
	// engagement name will be displayed as the event name
	// engagement id should be used when multiple events of the same type are active on a dynamic object
	void BeginEngagementId(FString parentDynamicObjectId, FString engagementName, FString UniqueEngagementId);

	// Alternate method for ending a Custom Event by DynamicObjectID
	// the name of the event to end. if there isn't an active event, will immediately create and end the event
	// engagement id should be used to cancel a specific event on a dynamic object if multiple with the same name are present
	void EndEngagementId(FString parentDynamicObjectId, FString engagementName, FString UniqueEngagementId);

	virtual void BeginPlay() override;
#if WITH_EDITOR
	virtual bool Modify(bool alwaysMarkDirty) override;
	virtual void OnRegister() override;
#endif

	TSharedPtr<FDynamicObjectId> GetObjectId();

	UFUNCTION(BlueprintCallable, Category = "Cognitive3D Analytics|Dynamic Object")
		FDynamicObjectSnapshot MakeSnapshot(bool hasChangedScale);

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	UFUNCTION(BlueprintCallable, Category = "Cognitive3D Analytics|Dynamic Object")
		FDynamicObjectSnapshot SnapshotStringProperty(UPARAM(ref) FDynamicObjectSnapshot& target, FString key, FString stringValue);

	UFUNCTION(BlueprintCallable, Category = "Cognitive3D Analytics|Dynamic Object")
		FDynamicObjectSnapshot SnapshotBoolProperty(UPARAM(ref) FDynamicObjectSnapshot& target, FString key, bool boolValue);

	UFUNCTION(BlueprintCallable, Category = "Cognitive3D Analytics|Dynamic Object")
		FDynamicObjectSnapshot SnapshotIntegerProperty(UPARAM(ref) FDynamicObjectSnapshot& target, FString key, int32 intValue);

	UFUNCTION(BlueprintCallable, Category = "Cognitive3D Analytics|Dynamic Object")
		FDynamicObjectSnapshot SnapshotFloatProperty(UPARAM(ref) FDynamicObjectSnapshot& target, FString key, float floatValue);

	//IMPROVEMENT investigate CallableWithoutWorldContext ufunction keyword
	// Alternate method for beginning a Custom Event and setting this Dynamic Object as the target
	// engagement name will be displayed as the event name
	// engagement id should be used when multiple events of the same type are active on a dynamic object
	UFUNCTION(BlueprintCallable, Category = "Cognitive3D Analytics|Dynamic Object")
		static void BeginEngagement(UDynamicObject* target, FString engagementName, FString UniqueEngagementId);

	// Alternate method for ending a Custom Event on a specific dynamic object
	// the name of the event to end. if there isn't an active event, will immediately create and end the event
	// engagement id should be used to cancel a specific event on a dynamic object if multiple with the same name are present
	UFUNCTION(BlueprintCallable, Category = "Cognitive3D Analytics|Dynamic Object")
		static void EndEngagement(UDynamicObject* target, FString engagementType, FString UniqueEngagementId);

	//this does not directly send a snapshot - it stores it until Flush is called or the number of stored dynamic snapshots reaches its limit
	UFUNCTION(BlueprintCallable, Category = "Cognitive3D Analytics|Dynamic Object", DisplayName = "Record Dynamic Object")
		void SendDynamicObjectSnapshot(UPARAM(ref) FDynamicObjectSnapshot& target);

	//write all controller input states to snapshot to be written to json next frame
	void FlushButtons(FControllerInputStateCollection& target);

	UFUNCTION()
	void UpdateSyncWithPlayer();
	void EndPlay(const EEndPlayReason::Type EndPlayReason);
	void CleanupDynamicObject();

	//On Owner Destroyed handler
	UFUNCTION()
	void HandleOwnerDestroyed(AActor* DestroyedActor);

	virtual void Activate(bool bReset = false) override;
	virtual void Deactivate() override;

	private:
		void SetUniqueDynamicIds();

		// ---- rigged characters (the pose stream; FDynamicObjectManager drives these) ----
		// Builds the joint list (C3DRig) and fills its manifest. False if there is nothing to track.
		bool BuildRig(c3d::pose::Manifest& OutManifest);
		// One sample of every joint. Skipped if this frame has one already, unless forced (a
		// final enabled=false sample).
		void SampleRig(const TOptional<bool>& Enabled, bool bForce);
		void ApplyRigAnimTickOption();

		TArray<FC3DRigJoint> RigJoints;
		TArray<TWeakObjectPtr<USkinnedMeshComponent>> RigMeshes;
		TArray<FTransform> RigWorld;
		FString RigManifestId;
		bool bRigRegistered = false;
		bool bRigUserTracked = true;
		TOptional<bool> RigPendingEnabled;
		int64 RigLastSampleUs = 0;
		uint64 RigLastSampleFrame = MAX_uint64;
};
