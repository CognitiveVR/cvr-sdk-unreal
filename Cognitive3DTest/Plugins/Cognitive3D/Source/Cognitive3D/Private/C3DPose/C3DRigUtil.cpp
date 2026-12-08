/*
** Copyright (c) 2026 Cognitive3D, Inc. All rights reserved.
*/

#include "Cognitive3D/Public/C3DRigUtil.h"
#include "Cognitive3D/Public/DynamicObject.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Level.h"
#include "GameFramework/Actor.h"
#include "ReferenceSkeleton.h"

namespace
{
	bool IsHidden(const USceneComponent* Component)
	{
		if (!Component->GetVisibleFlag() || Component->bHiddenInGame)
		{
			return true;
		}
		const ULevel* Level = Component->GetComponentLevel();
		return Level != nullptr && !Level->bIsVisible;
	}

	// A Dynamic Object other than `Self` attached directly to `Component`.
	bool HasOtherDynamic(const USceneComponent* Component, const UDynamicObject* Self)
	{
		for (const USceneComponent* Child : Component->GetAttachChildren())
		{
			if (Child != nullptr && Child != Self && Child->IsA<UDynamicObject>())
			{
				return true;
			}
		}
		return false;
	}

	void Collect(USceneComponent* Component, const UDynamicObject* Self, const AActor* Owner, bool bIsRoot, TArray<USkinnedMeshComponent*>& Out)
	{
		if (Component == nullptr || Component->GetOwner() != Owner)
		{
			return;
		}
		// A skinned component below the root with its own Dynamic Object is that object's rig,
		// with everything under it.
		if (!bIsRoot && Component->IsA<USkinnedMeshComponent>() && HasOtherDynamic(Component, Self))
		{
			return;
		}
		if (USkinnedMeshComponent* Skinned = Cast<USkinnedMeshComponent>(Component))
		{
			if (!IsHidden(Skinned) && C3DRig::GetRefSkeleton(Skinned) != nullptr)
			{
				Out.Add(Skinned);
			}
		}
		for (USceneComponent* Child : Component->GetAttachChildren())
		{
			Collect(Child, Self, Owner, false, Out);
		}
	}
}

USkeletalMesh* C3DRig::GetMeshAsset(const USkinnedMeshComponent* Component)
{
	if (Component == nullptr)
	{
		return nullptr;
	}
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1)
	return Cast<USkeletalMesh>(Component->GetSkinnedAsset());
#else
	return Component->SkeletalMesh;
#endif
}

const FReferenceSkeleton* C3DRig::GetRefSkeleton(const USkinnedMeshComponent* Component)
{
	const USkeletalMesh* Mesh = GetMeshAsset(Component);
	if (Mesh == nullptr)
	{
		return nullptr;
	}
#if ENGINE_MAJOR_VERSION == 4 && ENGINE_MINOR_VERSION < 27
	return &Mesh->RefSkeleton;
#else
	return &Mesh->GetRefSkeleton();
#endif
}

USkinnedMeshComponent* C3DRig::GetLeader(const USkinnedMeshComponent* Component)
{
	if (Component == nullptr)
	{
		return nullptr;
	}
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1)
	return Component->LeaderPoseComponent.Get();
#else
	return Component->MasterPoseComponent.Get();
#endif
}

void C3DRig::GetRigMeshes(const UDynamicObject* Dynamic, TArray<USkinnedMeshComponent*>& OutMeshes)
{
	OutMeshes.Reset();
	if (Dynamic == nullptr || Dynamic->GetOwner() == nullptr)
	{
		return;
	}
	USceneComponent* Root = Dynamic->GetAttachParent();
	if (Root == nullptr)
	{
		return;
	}
	Collect(Root, Dynamic, Dynamic->GetOwner(), true, OutMeshes);
	OutMeshes.Sort([](const USkinnedMeshComponent& A, const USkinnedMeshComponent& B)
	{
		return A.GetName() < B.GetName();
	});
}

void C3DRig::BuildJointList(const TArray<USkinnedMeshComponent*>& Meshes, TArray<FC3DRigJoint>& OutJoints)
{
	OutJoints.Reset();
	TMap<FName, int32> JointByName;

	for (USkinnedMeshComponent* Mesh : Meshes)
	{
		const FReferenceSkeleton* RefSkeleton = GetRefSkeleton(Mesh);
		if (RefSkeleton == nullptr)
		{
			continue;
		}
		const int32 BoneCount = RefSkeleton->GetNum();
		for (int32 Bone = 0; Bone < BoneCount; ++Bone)
		{
			const FName BoneName = RefSkeleton->GetBoneName(Bone);
			if (JointByName.Contains(BoneName))
			{
				continue;
			}

			// The nearest ancestor already in the list; a bone with none hangs off joint 0.
			int32 ParentJoint = OutJoints.Num() == 0 ? INDEX_NONE : 0;
			for (int32 Ancestor = RefSkeleton->GetParentIndex(Bone); Ancestor != INDEX_NONE; Ancestor = RefSkeleton->GetParentIndex(Ancestor))
			{
				if (const int32* Found = JointByName.Find(RefSkeleton->GetBoneName(Ancestor)))
				{
					ParentJoint = *Found;
					break;
				}
			}

			FC3DRigJoint Joint;
			Joint.Name = BoneName;
			Joint.ParentJoint = ParentJoint;
			Joint.SourceComponent = Mesh;
			Joint.BoneIndex = Bone;
			JointByName.Add(BoneName, OutJoints.Add(Joint));
		}
	}
}

void C3DRig::BuildJointList(const UDynamicObject* Dynamic, TArray<FC3DRigJoint>& OutJoints)
{
	TArray<USkinnedMeshComponent*> Meshes;
	GetRigMeshes(Dynamic, Meshes);
	BuildJointList(Meshes, OutJoints);
}
