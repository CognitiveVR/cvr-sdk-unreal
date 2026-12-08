/*
** Copyright (c) 2026 Cognitive3D, Inc. All rights reserved.
*/

#include "C3DPoseCache.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

FC3DPoseCache::FC3DPoseCache(const FString& InDirectory)
	: Directory(InDirectory)
{
}

void FC3DPoseCache::List(TArray<FString>& OutPaths)
{
	OutPaths.Reset();
	TArray<FString> Names;
	IFileManager::Get().FindFiles(Names, *FPaths::Combine(Directory, TEXT("*.bin")), true, false);
	for (const FString& Name : Names)
	{
		OutPaths.Add(FPaths::Combine(Directory, Name));
	}
}

int64 FC3DPoseCache::SizeOnDisk()
{
	TArray<FString> Paths;
	List(Paths);
	int64 Total = 0;
	for (const FString& Path : Paths)
	{
		Total += FMath::Max<int64>(IFileManager::Get().FileSize(*Path), 0);
	}
	return Total;
}

bool FC3DPoseCache::HasContent()
{
	TArray<FString> Paths;
	List(Paths);
	return Paths.Num() > 0;
}

bool FC3DPoseCache::Write(const FString& SessionId, uint32 Part, const TArray<uint8>& Body, int64 OtherBytes, int64 MaxBytes)
{
	if (OtherBytes + SizeOnDisk() + Body.Num() > MaxBytes)
	{
		return false;
	}
	const FString Name = FPaths::MakeValidFileName(FString::Printf(TEXT("%s_%u.bin"), *SessionId, Part), TEXT('_'));
	return FFileHelper::SaveArrayToFile(Body, *FPaths::Combine(Directory, Name));
}

bool FC3DPoseCache::Peek(const TSet<FString>& Skip, FString& OutPath, TArray<uint8>& OutBody)
{
	TArray<FString> Paths;
	List(Paths);
	for (const FString& Path : Paths)
	{
		if (Skip.Contains(Path))
		{
			continue;
		}
		if (FFileHelper::LoadFileToArray(OutBody, *Path))
		{
			OutPath = Path;
			return true;
		}
		// Unreadable: it would block the others for ever.
		Delete(Path);
	}
	return false;
}

void FC3DPoseCache::Delete(const FString& Path)
{
	IFileManager::Get().Delete(*Path, false, true, true);
}
