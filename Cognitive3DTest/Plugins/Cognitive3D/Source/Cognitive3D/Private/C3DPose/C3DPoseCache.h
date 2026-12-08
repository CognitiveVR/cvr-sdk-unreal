/*
** Copyright (c) 2026 Cognitive3D, Inc. All rights reserved.
*/

// Pose parts that could not be posted, kept as files until they can be. FLocalCache stores
// lines of text, and a part is binary, so pose parts get a folder of their own beside it:
// <local cache dir>/pose/<sessionId>_<part>.bin, one file per part. Each body is a whole
// PosePayload (it names its own session, scene and part), so a cached part is posted as it is.
// The files count against the local cache's size limit, with its text files.
#pragma once

#include "CoreMinimal.h"

class FC3DPoseCache
{
public:
	explicit FC3DPoseCache(const FString& InDirectory);

	// False if the part would take the local cache past MaxBytes (with OtherBytes, the size of
	// the cache's other files), or the file could not be written.
	bool Write(const FString& SessionId, uint32 Part, const TArray<uint8>& Body, int64 OtherBytes, int64 MaxBytes);

	// Any cached part not named in Skip.
	bool Peek(const TSet<FString>& Skip, FString& OutPath, TArray<uint8>& OutBody);

	void Delete(const FString& Path);

	bool HasContent();
	int64 SizeOnDisk();

private:
	void List(TArray<FString>& OutPaths);

	FString Directory;
};
