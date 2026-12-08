/*
** Copyright (c) 2026 Cognitive3D, Inc. All rights reserved.
*/

using System.IO;
using UnrealBuildTool;

// The pose stream's portable core: the block encoder, the upload queue and the manifest checks,
// copied from c3d-sdk-ros2 by sync_pose_core.py, and the libzstd they compress with
// (ThirdParty/zstd, compression only, every symbol renamed to c3d_*). None of it is Unreal
// code: it uses only the C++ standard library, no exceptions and no RTTI.
public class C3DPoseCore : ModuleRules
{
	public C3DPoseCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;
		bLegacyPublicIncludePaths = false;
		bUseUnity = false;

#if !UE_5_0_OR_LATER
		// The core uses std::optional. UE 5 builds C++17 or later already.
		CppStandard = CppStandardVersion.Cpp17;
#endif

		PrivateDependencyModuleNames.Add("Core");
		PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "ThirdParty", "zstd"));
	}
}
