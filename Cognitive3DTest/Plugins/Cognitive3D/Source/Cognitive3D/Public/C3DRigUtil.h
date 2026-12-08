/*
** Copyright (c) 2026 Cognitive3D, Inc. All rights reserved.
*/

// Rigged characters on the pose stream: which skinned meshes a Dynamic Object's rig is made of,
// the order of its joints, and the axis conversion its values go out in.
//
// The single source of truth for the joint order. The runtime samples joints in this order and
// sends it as the manifest ("jointID" mapping); the editor export merges the meshes in the
// same order, so the exported skin's joints line up. Change it in one place only.
#pragma once

#include "CoreMinimal.h"
#include "Runtime/Launch/Resources/Version.h"

class UDynamicObject;
class USkinnedMeshComponent;
class USkeletalMesh;
struct FReferenceSkeleton;

// One joint of a rig, in manifest order: index 0 is the root.
struct FC3DRigJoint
{
	FName Name;
	// The joint index of the nearest ancestor bone already in the list; INDEX_NONE for joint 0.
	int32 ParentJoint = INDEX_NONE;
	// The first mesh (in GetRigMeshes order) that has this bone, and the bone's index in that
	// mesh's reference skeleton. A mesh that follows a leader is read through
	// USkinnedMeshComponent::GetBoneTransform, which maps the bone to the leader's pose.
	TWeakObjectPtr<USkinnedMeshComponent> SourceComponent;
	int32 BoneIndex = INDEX_NONE;
};

namespace C3DRig
{
	// The skinned mesh components that make up the rig of `Dynamic`, sorted by component name:
	//   * the Dynamic Object's attach parent, if it is skinned, and every skinned component
	//     attached below it, of the same actor;
	//   * not those hidden (not visible, or hidden in game) or on a hidden sublevel;
	//   * not those under another skinned component that has its own Dynamic Object: they are
	//     that object's rig.
	// Editor and runtime see the same list for the same actor.
	COGNITIVE3D_API void GetRigMeshes(const UDynamicObject* Dynamic, TArray<USkinnedMeshComponent*>& OutMeshes);

	// Each mesh's reference skeleton in bone-index order, every bone name once. Joint 0 is the
	// first mesh's root bone.
	COGNITIVE3D_API void BuildJointList(const TArray<USkinnedMeshComponent*>& Meshes, TArray<FC3DRigJoint>& OutJoints);

	// GetRigMeshes then BuildJointList.
	COGNITIVE3D_API void BuildJointList(const UDynamicObject* Dynamic, TArray<FC3DRigJoint>& OutJoints);

	COGNITIVE3D_API USkeletalMesh* GetMeshAsset(const USkinnedMeshComponent* Component);
	COGNITIVE3D_API const FReferenceSkeleton* GetRefSkeleton(const USkinnedMeshComponent* Component);
	// The component whose pose `Component` follows, or null.
	COGNITIVE3D_API USkinnedMeshComponent* GetLeader(const USkinnedMeshComponent* Component);

	// Unreal to Cognitive3D axes, as Dynamic Objects send them (UDynamicObject::MakeSnapshot and
	// FDynamicObjectManager::WriteSnapshotToJson): position (-X, Z, Y) in centimetres, rotation
	// (-X, Z, Y, W), scale (X, Z, Y). The same for the world-space root and every local joint.
	inline FVector ToC3DPosition(const FVector& P) { return FVector(-P.X, P.Z, P.Y); }
	// MakeSnapshot's stored form (X, Z, Y, W); WriteSnapshotToJson then negates X.
	inline FQuat ToSnapshotRotation(const FQuat& Q) { return FQuat(Q.X, Q.Z, Q.Y, Q.W); }
	inline FQuat ToC3DRotation(const FQuat& Q) { const FQuat S = ToSnapshotRotation(Q); return FQuat(-S.X, S.Y, S.Z, S.W); }
	inline FVector ToC3DScale(const FVector& S) { return FVector(S.X, S.Z, S.Y); }
}
