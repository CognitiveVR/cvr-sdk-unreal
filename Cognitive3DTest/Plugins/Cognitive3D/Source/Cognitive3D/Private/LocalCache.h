/*
** Copyright (c) 2024 Cognitive3D, Inc. All rights reserved.
*/

#pragma once

#include "Interfaces/IAnalyticsProviderModule.h"
#include "Cognitive3D/Private/C3DUtil/CognitiveLog.h"
#include "HAL/FileManagerGeneric.h" // For FFileManagerGeneric

#if PLATFORM_ANDROID
#include "Android/AndroidPlatformMisc.h"
#else
#include "Windows/WindowsPlatformMisc.h"
#endif

class FLocalCache
{
	public:

		FLocalCache(FString path);

		bool WriteData(FString destination, FString body);

		bool Reopen();

		int32 NumberOfBatches();
		bool HasContent();
		
		//gets content without removing it
		bool PeekContent(FString& url, FString& content);
		//remove content
		void PopContent();
		bool RemoveEntry(const FString& url, FString body);

		//close filestreams
		void Close();
		
		//checks for max file size
		bool IsEnabled();
		bool CanWrite(int64 byteCount);
		// The size limit, in bytes, shared with the pose cache (c3dlocal/pose/).
		int64 GetMaxSize() const { return MaxCacheSize; }
		// The text cache files' size on disk.
		int64 GetSizeOnDisk() const;
		//
		void SerializeToFile();
	private:
		IFileManager& FileManager = FFileManagerGeneric::Get();
		FArchive* WriterArchive = nullptr;
		TArray<FString> readContent;

		void MergeDataFiles();
		FString writeFilePath;
		FString readFilePath;
		//simple tracker for how many entires (url + content) are in the write file without doing IO stuff
		int32 numberWriteBatches = 0;
		bool localCacheEnabled = true;
		int64 MaxCacheSize = 0;
};
