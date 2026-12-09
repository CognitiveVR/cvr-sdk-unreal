/*
** Copyright (c) 2024 Cognitive3D, Inc. All rights reserved.
*/

#include "DynamicObject.h"
#include "Cognitive3D/Public/Cognitive3D.h"
#include "DynamicIdPoolAsset.h"
#include "DynamicObjectManager.h"
#include "CustomEvent.h"
#include "Cognitive3D/Public/Cognitive3DProvider.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "EngineUtils.h"
#include "Engine/Blueprint.h"
#include "Misc/Optional.h"
#include "C3DUtil/Util.h"
#include "Cognitive3D/Private/C3DPose/C3DPoseUploader.h"
#include "Cognitive3D/Private/C3DUtil/CognitiveLog.h"
#include "Misc/DateTime.h"
#include "MotionControllerComponent.h"
#include "Engine/Engine.h"
#include "IXRTrackingSystem.h"
#include "HAL/PlatformTime.h"

namespace
{
bool HasUnavailableControllerPose(const UDynamicObject* Dynamic)
{
	if (!Dynamic->IsController) { return false; }
	if (FPlatformTime::Seconds() < Dynamic->ControllerSettleUntil) { return true; }
	if (!GEngine || !GEngine->XRSystem.IsValid() || !GEngine->XRSystem->IsHeadTrackingAllowed()) { return false; }
	bool bFoundMotionController = false;
	for (const USceneComponent* Parent = Dynamic->GetAttachParent(); Parent != nullptr; Parent = Parent->GetAttachParent())
	{
		if (const UMotionControllerComponent* Motion = Cast<UMotionControllerComponent>(Parent))
		{
			bFoundMotionController = true;
			if (FUtil::IsMotionControllerTracked(Motion)) { return Motion->GetRelativeLocation().IsNearlyZero(0.01f); }
		}
	}
	return bFoundMotionController;
}
}

UDynamicObject::UDynamicObject()
{
	PrimaryComponentTick.bCanEverTick = true;
}

#if WITH_EDITOR
bool UDynamicObject::Modify(bool alwaysMarkDirty)
{
	if (GetOwner() != NULL)
	{
		if (GetOwner()->IsUnreachable())
		{
			return Super::Modify(alwaysMarkDirty);
		}
		TryGenerateMeshName();
		TryGenerateCustomId();
		SetUniqueDynamicIds();
	}
	return Super::Modify(true);
}

void UDynamicObject::OnRegister()
{
	Super::OnRegister();

	const UClass* ActorClass = GetOwner()->GetClass();
	check(ActorClass != nullptr);

	UBlueprint* bp = UBlueprint::GetBlueprintFromClass(ActorClass);
	
	if (bp != nullptr) //class has a blueprint - don't overwrite the dynamic object custom id
	{
		return;
	}

	if (GetOwner() != NULL)
	{
		if (GetOwner()->IsUnreachable())
		{
			return;
		}
		TryGenerateMeshName();
		TryGenerateCustomId();
		SetUniqueDynamicIds();
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("DynamicObject component does not have a valid parent. This could be caused by incorrectly creating and registering the Dynamic Object component before attaching it to the parent actor. Pleasure ensure that you are calling AttachToParent before RegisterComponent when assigning controller Dynamic Objects with C++"));
	}
}
#endif

void UDynamicObject::SetUniqueDynamicIds()
{
	if (GWorld == NULL) { return; }

	//loop thorugh all dynamics in the scene
	TArray<UDynamicObject*> dynamics;

	//make a list of all the used objectids

	TArray<FDynamicObjectId> usedIds;

	//get all the dynamic objects in the scene
	for (TActorIterator<AActor> ActorItr(GWorld); ActorItr; ++ActorItr)
	{
		// Same as with the Object Iterator, access the subclass instance with the * or -> operators.
		//AStaticMeshActor *Mesh = *ActorItr;

		UActorComponent* actorComponent = (*ActorItr)->GetComponentByClass(UDynamicObject::StaticClass());
		if (actorComponent == NULL)
		{
			continue;
		}
		UDynamicObject* dynamic = Cast<UDynamicObject>(actorComponent);
		if (dynamic == NULL)
		{
			continue;
		}
		dynamics.Add(dynamic);
	}

	int32 changedDynamics = 0;

	//unassigned or invalid numbers
	TArray<UDynamicObject*> UnassignedDynamics;

	//try to put all ids back where they were
	for (auto& dynamic : dynamics)
	{
		//id dynamic custom id is not in usedids - add it

		if (dynamic->MeshName.IsEmpty())
		{
			dynamic->TryGenerateMeshName();
		}
		FString findId = dynamic->CustomId;

		FDynamicObjectId* FoundId = usedIds.FindByPredicate([findId](const FDynamicObjectId& InItem)
			{
				return InItem.Id == findId;
			});

		if (FoundId == NULL && dynamic->CustomId != "")
		{
			usedIds.Add(FDynamicObjectId(dynamic->CustomId, dynamic->MeshName));
		}
		else
		{
			//assign a new and unused id
			//GLog->Log("UDynamicObject::SetUniqueDynamicIds found Duplicate or Invalid Id: " + dynamic->CustomId);
			UnassignedDynamics.Add(dynamic);
		}
	}

	for (auto& dynamic : UnassignedDynamics)
	{
		dynamic->CustomId = FGuid::NewGuid().ToString();
		dynamic->IdSourceType = EIdSourceType::CustomId;
		usedIds.Add(FDynamicObjectId(dynamic->CustomId, dynamic->MeshName));
		changedDynamics++;
	}
}

//utility used in editor
void UDynamicObject::TryGenerateMeshName()
{
	if (GetOwner() == NULL || GetAttachParent() == NULL)
	{
		return;
	}

	if (MeshName.IsEmpty())
	{
		if (GetAttachParent()->IsA<UStaticMeshComponent>())
		{
			USceneComponent* actorComponent = Cast<USceneComponent>(GetAttachParent());
			if (actorComponent != NULL)
			{
				UStaticMeshComponent* staticmeshComponent = Cast<UStaticMeshComponent>(actorComponent);
				if (staticmeshComponent != NULL && staticmeshComponent->GetStaticMesh() != NULL)
				{
					MeshName = staticmeshComponent->GetStaticMesh()->GetName();
					return;
				}
			}
		}
		
		if (GetAttachParent()->IsA<USkeletalMeshComponent>())
		{
			USceneComponent* actorSkeletalComponent = Cast<USceneComponent>(GetAttachParent());
			if (actorSkeletalComponent != NULL)
			{
				USkeletalMeshComponent* skeletalmeshComponent = Cast<USkeletalMeshComponent>(actorSkeletalComponent);
				if (skeletalmeshComponent != NULL && skeletalmeshComponent->SkeletalMesh != NULL)
				{
					MeshName = skeletalmeshComponent->SkeletalMesh->GetName();
					return;
				}
			}
		}
		
	}
}

//utility used in editor
void UDynamicObject::TryGenerateCustomId()
{
	if (GetOwner() == NULL)
	{
		return;
	}
	if (CustomId.IsEmpty() && IdSourceType == EIdSourceType::CustomId)
	{
		CustomId = FGuid::NewGuid().ToString();
	}
}

void UDynamicObject::BeginPlay()
{
	Super::BeginPlay();

	cogProvider = FAnalyticsCognitive3D::Get().GetCognitive3DProvider().Pin();
	if (cogProvider->HasStartedSession())
	{
		Initialize();
	}

	//listen for session begin delegate. cognitive provider persists, so add/remove delegate on normal unreal begin/end play lifecycle
	//each time OnSessionBegin is broadcast, run through the startup process

	cogProvider->OnSessionBegin.AddDynamic(this, &UDynamicObject::Initialize);
	cogProvider->OnPostSessionEnd.AddDynamic(this, &UDynamicObject::OnPostSessionEnd);
	cogProvider->OnPreSessionEnd.AddDynamic(this, &UDynamicObject::OnPreSessionEnd);
	if (AActor* OwnerActor = GetOwner())
	{
		OwnerActor->OnDestroyed.AddDynamic(this, &UDynamicObject::HandleOwnerDestroyed);
	}

	PreviousRotation = GetOwner()->GetActorRotation();

	if (bTrackSkeleton)
	{
		// Sample after animation has posed the meshes (each also a tick prerequisite, added when
		// the rig is built), and on while the game is paused: a visible rig is sampled at least
		// every 25 s (spec rule 3.11).
		SetTickGroup(TG_PostUpdateWork);
		SetTickableWhenPaused(true);
	}
}

void UDynamicObject::OnPreSessionEnd()
{
	CleanupDynamicObject();
	cogProvider->OnCognitiveInterval.RemoveDynamic(this, &UDynamicObject::UpdateSyncWithPlayer);
}

//reset so this dynamic can be re-registered in the next session (which might happen in the same game instance)
void UDynamicObject::OnPostSessionEnd()
{
	HasInitialized = false;
	dynamicObjectManager = nullptr;
	ObjectID.Reset();
}

void UDynamicObject::Initialize()
{
	if (HasInitialized)
	{
		return;
	}
	
	if (cogProvider == nullptr) { return; }

	dynamicObjectManager = cogProvider->dynamicObjectManager;

	if (dynamicObjectManager == nullptr) { return; }

	//even if session has not started, still collect data
	//session must be started to send
	//scene id must be valid to send

	//scene component
	if (GetAttachParent() != nullptr)
	{
		if (!HasUnavailableControllerPose(this))
		{
			LastPosition = GetAttachParent()->GetComponentLocation();
			LastRotation = GetAttachParent()->GetComponentRotation().Quaternion();
		}
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("DynamicObject component does not have a valid parent. This could be caused by incorrectly creating and registering the Dynamic Object component before attaching it to the parent actor. Pleasure ensure that you are calling AttachToParent before RegisterComponent when assigning controller Dynamic Objects with C++"));
	}
	LastScale = FVector(1, 1, 1);

	if (IsController)
	{
		switch (ControllerType)
		{
		case EC3DControllerType::Vive:
			ControllerInputImageName = "vivecontroller";
			MeshName = "vivecontroller";
			break;
		case EC3DControllerType::OculusRift:
			if (IsRightController)
			{
				ControllerInputImageName = "oculustouchright";
				MeshName = "oculustouchright";
			}
			else
			{
				ControllerInputImageName = "oculustouchleft";
				MeshName = "oculustouchleft";
			}
			break;
		case EC3DControllerType::Quest2:
			if (IsRightController)
			{
				ControllerInputImageName = "oculusquesttouchright";
				MeshName = "OculusQuestTouchRight";
			}
			else
			{
				ControllerInputImageName = "oculusquesttouchleft";
				MeshName = "OculusQuestTouchLeft";
			}
			break;
		case EC3DControllerType::Quest3:
			if (IsRightController)
			{
				ControllerInputImageName = "quest_plus_touch_right";
				MeshName = "QuestPlusTouchRight";
			}
			else
			{
				ControllerInputImageName = "quest_plus_touch_left";
				MeshName = "QuestPlusTouchLeft";
			}
			break;
		case EC3DControllerType::QuestPro:
			if (IsRightController)
			{
				ControllerInputImageName = "quest_pro_touch_right";
				MeshName = "QuestProTouchRight";
			}
			else
			{
				ControllerInputImageName = "quest_pro_touch_left";
				MeshName = "QuestProTouchLeft";
			}
			break;
		case EC3DControllerType::WindowsMixedReality:
			if (IsRightController)
			{
				ControllerInputImageName = "windows_mixed_reality_controller_right";
				MeshName = "windows_mixed_reality_controller_right";
			}
			else
			{
				ControllerInputImageName = "windows_mixed_reality_controller_left";
				MeshName = "windows_mixed_reality_controller_left";
			}
			break;
		case EC3DControllerType::PicoNeo2:
			if (IsRightController)
			{
				ControllerInputImageName = "pico_neo_2_eye_controller_right";
				MeshName = "pico_neo_2_eye_controller_right";
			}
			else
			{
				ControllerInputImageName = "pico_neo_2_eye_controller_left";
				MeshName = "pico_neo_2_eye_controller_left";
			}
			break;
		case EC3DControllerType::PicoNeo3:
			if (IsRightController)
			{
				ControllerInputImageName = "pico_neo_3_eye_controller_right";
				MeshName = "pico_neo_3_eye_controller_right";
			}
			else
			{
				ControllerInputImageName = "pico_neo_3_eye_controller_left";
				MeshName = "pico_neo_3_eye_controller_left";
			}
			break;
		case EC3DControllerType::PicoNeo4:
			if (IsRightController)
			{
				ControllerInputImageName = "pico_neo_4_eye_controller_right";
				MeshName = "PicoNeo4ControllerRight";
			}
			else
			{
				ControllerInputImageName = "pico_neo_4_eye_controller_left";
				MeshName = "PicoNeo4ControllerLeft";
			}
			break;
		default:
			if (IsRightController)
			{
				ControllerInputImageName = "oculusquesttouchright";
				MeshName = "OculusQuestTouchRight";
			}
			else
			{
				ControllerInputImageName = "oculusquesttouchleft";
				MeshName = "OculusQuestTouchLeft";
			}
			break;
		}
	}

	ValidateObjectId();
	dynamicObjectManager->RegisterObjectId(MeshName, ObjectID->Id, GetOwner()->GetName(),IsController,IsRightController, ControllerInputImageName);

	if (IsController)
	{
		dynamicObjectManager->CacheControllerPointer(this, IsRightController);
	}

	bPendingEnableSnapshot = HasUnavailableControllerPose(this);
	if (!bPendingEnableSnapshot)
	{
		FDynamicObjectSnapshot initSnapshot = MakeSnapshot(true);
		SnapshotBoolProperty(initSnapshot, "enabled", true);
		dynamicObjectManager->AddSnapshot(initSnapshot);
	}
	HasInitialized = true;
	if (SyncUpdateWithPlayer)
	{
		cogProvider->OnCognitiveInterval.AddUniqueDynamic(this, &UDynamicObject::UpdateSyncWithPlayer);
	}
	if (bTrackSkeleton && IsActive())
	{
		dynamicObjectManager->RegisterRig(this);
	}
}

TSharedPtr<FDynamicObjectId> UDynamicObject::GetObjectId()
{
	return ObjectID;
}

void UDynamicObject::UpdateSyncWithPlayer()
{
	if (!HasInitialized || !cogProvider.IsValid() || !cogProvider->HasStartedSession()) { return; }
	if (dynamicObjectManager == nullptr) { return; }
	// A rig's pose goes on the pose stream, not here.
	if (bTrackSkeleton) { return; }
	if (cogProvider->CurrentTrackingSceneId.IsEmpty()) { return; }
	if (HasUnavailableControllerPose(this)) { return; }
	if (bPendingEnableSnapshot)
	{
		bPendingEnableSnapshot = false;
		LastPosition = GetAttachParent()->GetComponentLocation();
		LastRotation = GetAttachParent()->GetComponentRotation().Quaternion();
		FDynamicObjectSnapshot enableSnapshot = MakeSnapshot(true);
		SnapshotBoolProperty(enableSnapshot, "enabled", true);
		dynamicObjectManager->AddSnapshot(enableSnapshot);
		return;
	}

	FRotator parentRotator;
	//rotation angle to degrees
	if (GetAttachParent() != nullptr)
	{
		parentRotator = GetAttachParent()->GetComponentRotation();
	}
	
	float quatDot = parentRotator.Quaternion() | LastRotation;
	quatDot = FMath::Abs(quatDot);
	quatDot = FMath::Min(quatDot, 1.0f);
	float quatDegrees = FMath::RadiansToDegrees(FMath::Acos(quatDot)) * 2;
	bool hasScaleChanged = false;

	if (GetAttachParent() != nullptr)
	{

		if (FMath::Abs(LastScale.Size() - GetAttachParent()->GetComponentTransform().GetScale3D().Size()) > ScaleThreshold)
		{
			hasScaleChanged = true;
		}
	}

	if (!hasScaleChanged)
	{
		if (GetAttachParent() != nullptr)
		{
			if ((LastPosition - GetAttachParent()->GetComponentLocation()).Size() > PositionThreshold)
			{
				//moved
			}
		}
		else if (quatDegrees > RotationThreshold) //rotator stuff
		{
			//rotated
		}
		else
		{
			//hasn't moved enough
			return;
		}
	}

	//scene component
	if (GetAttachParent() != nullptr)
	{
		LastPosition = GetAttachParent()->GetComponentLocation();
		LastRotation = GetAttachParent()->GetComponentRotation().Quaternion();
		if (hasScaleChanged)
		{
			LastScale = GetAttachParent()->GetComponentScale();
		}
	}

	FDynamicObjectSnapshot snapObj = MakeSnapshot(hasScaleChanged);
	dynamicObjectManager->AddSnapshot(snapObj);
}

void UDynamicObject::TickComponent( float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction )
{
	Super::TickComponent( DeltaTime, TickType, ThisTickFunction );

	if (!HasInitialized) { return; }
	if (dynamicObjectManager == nullptr) { return; }

	// A rig's pose goes on the pose stream; its transform is not sent here.
	if (bTrackSkeleton)
	{
		if (bRigRegistered && !dynamicObjectManager->IsAppBackgrounded())
		{
			SampleRig(TOptional<bool>(), false);
		}
		return;
	}

	if (cogProvider->CurrentTrackingSceneId.IsEmpty()) { return; }

	if (SyncUpdateWithPlayer){return;}
	if (HasUnavailableControllerPose(this)) { return; }
	if (bPendingEnableSnapshot)
	{
		bPendingEnableSnapshot = false;
		LastPosition = GetAttachParent()->GetComponentLocation();
		LastRotation = GetAttachParent()->GetComponentRotation().Quaternion();
		FDynamicObjectSnapshot enableSnapshot = MakeSnapshot(true);
		SnapshotBoolProperty(enableSnapshot, "enabled", true);
		dynamicObjectManager->AddSnapshot(enableSnapshot);
		return;
	}

	currentTime += DeltaTime;

	if (currentTime > ControllerUpdateInterval)
	{
		
		if (IsController)
			currentTime -= ControllerUpdateInterval;
		else
			currentTime -= DynamicUpdateInterval;

		//rotation angle to degrees
		FRotator parentRotator;
		if (GetAttachParent() != nullptr)
		{

			parentRotator = GetAttachParent()->GetComponentRotation();
		}
		float quatDot = parentRotator.Quaternion() | LastRotation;
		quatDot = FMath::Abs(quatDot);
		quatDot = FMath::Min(quatDot, 1.0f);
		float quatDegrees = FMath::RadiansToDegrees(FMath::Acos(quatDot)) * 2;
		bool hasScaleChanged = false;

		if (GetAttachParent() != nullptr)
		{
			if (FMath::Abs(LastScale.Size() - GetAttachParent()->GetComponentTransform().GetScale3D().Size()) > ScaleThreshold)
			{
				hasScaleChanged = true;
			}
		}

		if (!hasScaleChanged)
		{
			if (GetAttachParent() != nullptr)
			{
				if ((LastPosition - GetAttachParent()->GetComponentLocation()).Size() > PositionThreshold)
				{
					//moved
				}
			}
			else if (quatDegrees > RotationThreshold) //rotator stuff
			{
				//rotated
			}
			else
			{
				//hasn't moved enough
				return;
			}
		}

		//scene component
		if (GetAttachParent() != nullptr)
		{
			LastPosition = GetAttachParent()->GetComponentLocation();
			LastRotation = GetAttachParent()->GetComponentRotation().Quaternion();
			if (hasScaleChanged)
			{
				LastScale = GetAttachParent()->GetComponentScale();
			}
		}

		FDynamicObjectSnapshot snapObj = MakeSnapshot(hasScaleChanged);
		dynamicObjectManager->AddSnapshot(snapObj);
		
	}
}

void UDynamicObject::ValidateObjectId()
{
	//skip if id is already valid
	if (ObjectID.IsValid() && !ObjectID->Id.IsEmpty())
	{
		return;
	}

	//if id pool isn't set up correctly, fall back to generating an id from a guid
	if (IdSourceType == EIdSourceType::PoolId && IDPool == NULL)
	{
		IdSourceType = EIdSourceType::GeneratedId;
	}

	if (IdSourceType == EIdSourceType::PoolId)
	{
		FString id;
		IDPool->GetId(id);
		ObjectID = MakeShareable(new FDynamicObjectId(id, MeshName));
		CustomId = "";
	}
	else if (IdSourceType == EIdSourceType::CustomId)
	{
		ObjectID = MakeShareable(new FDynamicObjectId(CustomId, MeshName));
	}
	else if (IdSourceType == EIdSourceType::GeneratedId)
	{
		//see if there's a free id instance in dynamic manager. otherwise generate a new unique id
		ObjectID = dynamicObjectManager->GetUniqueObjectId(MeshName);
	}
}

FDynamicObjectSnapshot UDynamicObject::MakeSnapshot(bool hasChangedScale)
{
	if (dynamicObjectManager == nullptr || !IsValid(GetOwner()))
	{
		return FDynamicObjectSnapshot();
	}
	//decide if the object needs a new entry in the manifest
	bool needObjectId = false;
	if (!ObjectID.IsValid() || ObjectID->Id.IsEmpty())
	{
		needObjectId = true;
	}
	else
	{
		//check that this objectid is in the manifest
		if (dynamicObjectManager->HasRegisteredObjectId(ObjectID->Id) == false)
		{
			needObjectId = true;
		}
	}

	if (needObjectId)
	{
		ValidateObjectId();
		dynamicObjectManager->RegisterObjectId(MeshName, GetObjectId()->Id, GetOwner()->GetName(), IsController, IsRightController, ControllerInputImageName);
	}

	FDynamicObjectSnapshot snapshot = FDynamicObjectSnapshot();

	double ts = FUtil::GetTimestamp();

	snapshot.timestamp = ts;
	snapshot.id = ObjectID->Id;
	const bool bUseLastPose = HasUnavailableControllerPose(this);
	if (GetAttachParent() != nullptr)
	{
		const FVector Location = bUseLastPose ? LastPosition : GetAttachParent()->GetComponentLocation();
		snapshot.position = FVector(-Location.X, Location.Z, Location.Y);
	}

	if (hasChangedScale)
	{
		snapshot.hasScaleChanged = true;
		if (GetAttachParent() != nullptr)
		{
			snapshot.scale = GetAttachParent()->GetComponentScale();
		}
	}

	FQuat quat;

	FRotator rot;

	if (GetAttachParent() != nullptr)
	{
		rot = bUseLastPose ? LastRotation.Rotator() : GetAttachParent()->GetComponentRotation();
	}
	
	quat = rot.Quaternion();
	if (IsController)
	{
		quat = quat * FQuat(FVector::UpVector, FMath::DegreesToRadians(-90.f));
	}
	if ((quat | LastSnapshotQuat) < 0.f) { quat = FQuat(-quat.X, -quat.Y, -quat.Z, -quat.W); }
	LastSnapshotQuat = quat;

	snapshot.rotation = FQuat(quat.X, quat.Z, quat.Y, quat.W);

	return snapshot;
}

FDynamicObjectSnapshot UDynamicObject::SnapshotStringProperty(UPARAM(ref)FDynamicObjectSnapshot& snapshot, FString key, FString stringValue)
{
	snapshot.StringProperties.Add(key, stringValue);
	return snapshot;
}

FDynamicObjectSnapshot UDynamicObject::SnapshotBoolProperty(UPARAM(ref) FDynamicObjectSnapshot& snapshot, FString key, bool boolValue)
{
	snapshot.BoolProperties.Add(key, boolValue);
	return snapshot;
}

FDynamicObjectSnapshot UDynamicObject::SnapshotFloatProperty(UPARAM(ref)FDynamicObjectSnapshot& snapshot, FString key, float floatValue)
{
	snapshot.FloatProperties.Add(key, floatValue);
	return snapshot;
}

FDynamicObjectSnapshot UDynamicObject::SnapshotIntegerProperty(UPARAM(ref)FDynamicObjectSnapshot& snapshot, FString key, int32 intValue)
{
	snapshot.IntegerProperties.Add(key, intValue);
	return snapshot;
}

void UDynamicObject::SendDynamicObjectSnapshot(UPARAM(ref)FDynamicObjectSnapshot& snapshot)
{
	if (dynamicObjectManager == nullptr) { return; }
	dynamicObjectManager->AddSnapshot(snapshot);
}

void UDynamicObject::BeginEngagement(UDynamicObject* target, FString engagementName, FString UniqueEngagementId)
{
	if (target != nullptr)
	{
		target->ValidateObjectId();
		target->BeginEngagementId(target->ObjectID->Id, engagementName, UniqueEngagementId);
	}
}

void UDynamicObject::BeginEngagementId(FString parentDynamicObjectId, FString engagementName, FString UniqueEngagementId)
{
	if (UniqueEngagementId.IsEmpty())
	{
		UniqueEngagementId = parentDynamicObjectId + " " + engagementName;
	}

	UCustomEvent* ce = NewObject<UCustomEvent>(this);
	ce->SetCategory(engagementName);
	ce->SetDynamicObject(parentDynamicObjectId);
	if (!Engagements.Contains(UniqueEngagementId))
	{
		Engagements.Add(UniqueEngagementId, ce);
	}
	else
	{
		if (GetAttachParent() != nullptr)
		{
			Engagements[UniqueEngagementId]->SetPosition(GetAttachParent()->GetComponentLocation());
		}
		Engagements[UniqueEngagementId]->Send();
		Engagements[UniqueEngagementId] = ce;
	}
}

void UDynamicObject::EndEngagement(UDynamicObject* target, FString engagementName, FString UniqueEngagementId)
{
	if (target != nullptr)
	{
		target->ValidateObjectId();
		target->EndEngagementId(target->ObjectID->Id, engagementName, UniqueEngagementId);
	}
}

void UDynamicObject::EndEngagementId(FString parentDynamicObjectId, FString engagementName, FString UniqueEngagementId)
{
	if (UniqueEngagementId.IsEmpty())
	{
		UniqueEngagementId = parentDynamicObjectId + " " + engagementName;
	}

	if (Engagements.Contains(UniqueEngagementId))
	{
		if (GetAttachParent() != nullptr)
		{
			Engagements[UniqueEngagementId]->SetPosition(GetAttachParent()->GetComponentLocation());
		}
		Engagements[UniqueEngagementId]->Send();
		Engagements.Remove(UniqueEngagementId);
	}
	else
	{
		//start and end event
		UCustomEvent* ce = NewObject<UCustomEvent>(this);
		ce->SetCategory(engagementName);
		ce->SetDynamicObject(parentDynamicObjectId);
		if (GetAttachParent() != nullptr)
		{
			ce->SetPosition(GetAttachParent()->GetComponentLocation());
		}
		ce->Send();
	}
}

void UDynamicObject::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);

	//only write ending snapshot if component is destroyed during gameplay
	bool shouldWriteEndSnapshot = false;
	switch (EndPlayReason)
	{
	case EEndPlayReason::Destroyed:
		shouldWriteEndSnapshot = true;
		//this should normally never be destroyed. 4.19 bug - this is called instead of level transition
		//cog->FlushEvents();
		break;
	case EEndPlayReason::EndPlayInEditor:
		break;
	case EEndPlayReason::LevelTransition:
		shouldWriteEndSnapshot = true;
		break;
	case EEndPlayReason::Quit:
		break;
	case EEndPlayReason::RemovedFromWorld:
		//removed from a sublevel unloading
		shouldWriteEndSnapshot = true;
		break;
	default:
		break;
	}

	if (shouldWriteEndSnapshot) CleanupDynamicObject();
	if (cogProvider.IsValid())
	{
		cogProvider->OnSessionBegin.RemoveDynamic(this, &UDynamicObject::Initialize);
		cogProvider->OnPostSessionEnd.RemoveDynamic(this, &UDynamicObject::OnPostSessionEnd);
		cogProvider->OnPreSessionEnd.RemoveDynamic(this, &UDynamicObject::OnPreSessionEnd);
		cogProvider->OnCognitiveInterval.RemoveDynamic(this, &UDynamicObject::UpdateSyncWithPlayer);
	}
	if (IsValid(GetOwner())) GetOwner()->OnDestroyed.RemoveDynamic(this, &UDynamicObject::HandleOwnerDestroyed);
	HasInitialized = false;
	dynamicObjectManager = nullptr;
}

//also called from cognitive actor broadcast end session
void UDynamicObject::CleanupDynamicObject()
{
	if (!HasInitialized || !cogProvider.IsValid()) { return; }
	if (IdSourceType == EIdSourceType::PoolId && HasValidPoolId && IDPool != NULL)
	{
		if (ObjectID.IsValid() && !ObjectID->Id.IsEmpty())
		{
			IDPool->ReturnId(ObjectID->Id);
			HasValidPoolId = false;
		}
	}

	cogProvider->OnCognitiveInterval.RemoveDynamic(this, &UDynamicObject::UpdateSyncWithPlayer);
	HasInitialized = false;

	if (dynamicObjectManager == nullptr) { return; }

	dynamicObjectManager->UnregisterRig(this);

	FDynamicObjectSnapshot initSnapshot = MakeSnapshot(false);
	SnapshotBoolProperty(initSnapshot, "enabled", false);
	dynamicObjectManager->AddSnapshot(initSnapshot);

	//allow reusing generated dynamic ids (controllers, transient objects for SE only)
	if (IdSourceType == EIdSourceType::GeneratedId)
	{
		ObjectID->Used = false;
		dynamicObjectManager->UnregisterId(ObjectID->Id);
	}

	//go through all engagements and send any that match this objectid
	for (auto& Elem : Engagements)
	{
		if (!ObjectID.IsValid() || ObjectID->Id.IsEmpty())
		{
			continue;
		}
		if (Elem.Value->GetDynamicId() == ObjectID->Id)
		{
			if (GetAttachParent() != nullptr)
			{
				Elem.Value->SetPosition(GetAttachParent()->GetComponentLocation());
			}
			Elem.Value->Send();
		}
	}
}

void UDynamicObject::HandleOwnerDestroyed(AActor* DestroyedActor)
{
	//send snapshot with "enabled" set to false
	CleanupDynamicObject();
}

//called from optional input tracker to serialize button states
void UDynamicObject::FlushButtons(FControllerInputStateCollection& target)
{
	//write an new snapshot and append input state
	if (target.States.Num() == 0)
	{
		return;
	}
	if (dynamicObjectManager == NULL)
	{
		return;
	}
	
	if (cogProvider->CurrentTrackingSceneId.IsEmpty()) { return; }
	if (bPendingEnableSnapshot) { return; }

	FDynamicObjectSnapshot snap = MakeSnapshot(false);
	snap.Buttons = target.States;
	target.States.Empty();

	dynamicObjectManager->AddSnapshot(snap);
}


FDynamicObjectManifestEntry* FDynamicObjectManifestEntry::SetProperty(FString key, FString value)
{
	this->StringProperties.Add(key, value);
	return this;
}// ---- rigged characters ---------------------------------------------------------------------

void UDynamicObject::Activate(bool bReset)
{
	Super::Activate(bReset);
	if (bTrackSkeleton && HasInitialized && dynamicObjectManager != nullptr)
	{
		dynamicObjectManager->RegisterRig(this);
	}
}

void UDynamicObject::Deactivate()
{
	if (bRigRegistered && dynamicObjectManager != nullptr)
	{
		dynamicObjectManager->UnregisterRig(this);
	}
	Super::Deactivate();
}

void UDynamicObject::SetRigTracked(bool bTracked)
{
	if (bRigUserTracked == bTracked)
	{
		return;
	}
	bRigUserTracked = bTracked;
	if (bRigRegistered && (dynamicObjectManager == nullptr || !dynamicObjectManager->IsAppBackgrounded()))
	{
		RigPendingEnabled = bTracked;
	}
}

void UDynamicObject::SetRigAnimTickOption(EVisibilityBasedAnimTickOption Option)
{
	RigAnimTickOption = Option;
	ApplyRigAnimTickOption();
}

void UDynamicObject::ApplyRigAnimTickOption()
{
	for (const TWeakObjectPtr<USkinnedMeshComponent>& Mesh : RigMeshes)
	{
		if (!Mesh.IsValid())
		{
			continue;
		}
		USkinnedMeshComponent* Leader = C3DRig::GetLeader(Mesh.Get());
		(Leader != nullptr ? Leader : Mesh.Get())->VisibilityBasedAnimTickOption = RigAnimTickOption;
	}
}

bool UDynamicObject::BuildRig(c3d::pose::Manifest& OutManifest)
{
	TArray<USkinnedMeshComponent*> Meshes;
	C3DRig::GetRigMeshes(this, Meshes);
	C3DRig::BuildJointList(Meshes, RigJoints);
	if (RigJoints.Num() == 0 || GetOwner() == nullptr)
	{
		FCognitiveLog::Warning("UDynamicObject::BuildRig " + (GetOwner() != nullptr ? GetOwner()->GetName() : GetName()) +
			" has Track Skeleton set, but no visible skinned mesh at or below the component it is attached to. Its skeleton is not recorded.");
		return false;
	}

	RigMeshes.Reset();
	for (USkinnedMeshComponent* Mesh : Meshes)
	{
		RigMeshes.Add(Mesh);
		AddTickPrerequisiteComponent(Mesh);
		if (USkinnedMeshComponent* Leader = C3DRig::GetLeader(Mesh))
		{
			AddTickPrerequisiteComponent(Leader);
		}
	}
	ApplyRigAnimTickOption();

	ValidateObjectId();
	RigManifestId = ObjectID->Id;

	OutManifest = c3d::pose::Manifest();
	OutManifest.manifest_id = TCHAR_TO_UTF8(*RigManifestId);
	OutManifest.name = TCHAR_TO_UTF8(*GetOwner()->GetName());
	if (!MeshName.IsEmpty())
	{
		OutManifest.mesh = TCHAR_TO_UTF8(*MeshName);
		OutManifest.file_type = "gltf";
	}
	OutManifest.rigging_mapping_type = "jointID";
	OutManifest.joints.resize(RigJoints.Num());
	for (int32 j = 0; j < RigJoints.Num(); ++j)
	{
		OutManifest.joints[j].mesh_name = TCHAR_TO_UTF8(*RigJoints[j].Name.ToString());
		// The root is in the world and carries no scale (the actor's scale is not sent, as in
		// Unity); every other joint is local to its parent joint.
		OutManifest.joints[j].groups = j == 0
			? (c3d::pose::kPosition | c3d::pose::kRotation)
			: (c3d::pose::kPosition | c3d::pose::kRotation | c3d::pose::kScale);
	}

	RigLastSampleFrame = MAX_uint64;
	return true;
}

void UDynamicObject::SampleRig(const TOptional<bool>& Enabled, bool bForce)
{
	if (dynamicObjectManager == nullptr || RigJoints.Num() == 0)
	{
		return;
	}
	if (!bForce && RigLastSampleFrame == GFrameCounter)
	{
		return;
	}
	dynamicObjectManager->CheckPoseScene();
	FC3DPoseUploader* Uploader = dynamicObjectManager->GetPoseUploader();
	if (Uploader == nullptr || !cogProvider.IsValid() || cogProvider->CurrentTrackingSceneId.IsEmpty())
	{
		return;
	}

	// World transforms, each from its mesh's pose this frame (a follower's through its leader).
	const int32 JointCount = RigJoints.Num();
	RigWorld.SetNum(JointCount);
	for (int32 j = 0; j < JointCount; ++j)
	{
		const USkinnedMeshComponent* Source = RigJoints[j].SourceComponent.Get();
		if (Source == nullptr || !Source->IsRegistered())
		{
			return;
		}
		RigWorld[j] = Source->GetBoneTransform(RigJoints[j].BoneIndex);
	}

	c3d::pose::PoseSample Sample;
	Uploader->AcquireSample(Sample);
	Sample.joints.resize(JointCount);
	for (int32 j = 0; j < JointCount; ++j)
	{
		const int32 Parent = RigJoints[j].ParentJoint;
		const FTransform Local = (j == 0 || Parent == INDEX_NONE) ? RigWorld[j] : RigWorld[j].GetRelativeTransform(RigWorld[Parent]);
		const FVector P = C3DRig::ToC3DPosition(Local.GetLocation());
		const FQuat R = C3DRig::ToC3DRotation(Local.GetRotation());
		const FVector S = C3DRig::ToC3DScale(Local.GetScale3D());
		c3d::pose::JointPose& Pose = Sample.joints[j];
		Pose.position.x = P.X; Pose.position.y = P.Y; Pose.position.z = P.Z;
		Pose.rotation.x = R.X; Pose.rotation.y = R.Y; Pose.rotation.z = R.Z; Pose.rotation.w = R.W;
		Pose.scale.x = S.X; Pose.scale.y = S.Y; Pose.scale.z = S.Z;
	}

	// Microseconds since the Unix epoch, never going backwards for this rig.
	static const int64 UnixEpochTicks = FDateTime(1970, 1, 1).GetTicks();
	const int64 NowUs = FMath::Max((FDateTime::UtcNow().GetTicks() - UnixEpochTicks) / ETimespan::TicksPerMicrosecond, RigLastSampleUs);
	Sample.t_us = NowUs;

	if (Enabled.IsSet())
	{
		Sample.enabled = Enabled.GetValue();
	}
	else if (RigPendingEnabled.IsSet())
	{
		Sample.enabled = RigPendingEnabled.GetValue();
	}
	RigPendingEnabled.Reset();

	Uploader->AddSample(std::string(TCHAR_TO_UTF8(*RigManifestId)), MoveTemp(Sample), FC3DPoseWorker::NowUs());
	RigLastSampleUs = NowUs;
	RigLastSampleFrame = GFrameCounter;
}
