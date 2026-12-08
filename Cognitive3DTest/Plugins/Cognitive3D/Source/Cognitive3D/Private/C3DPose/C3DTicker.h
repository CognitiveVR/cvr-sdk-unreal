/*
** Copyright (c) 2026 Cognitive3D, Inc. All rights reserved.
*/

// The core ticker across engine versions: FTicker on 4.x, FTSTicker from 5.0. It ticks on the
// game thread every frame whatever world is loaded, and while the game is paused.
#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Runtime/Launch/Resources/Version.h"

#if ENGINE_MAJOR_VERSION >= 5
using FC3DTickerHandle = FTSTicker::FDelegateHandle;
inline FC3DTickerHandle C3DAddTicker(const FTickerDelegate& Delegate, float DelaySeconds = 0.0f)
{
	return FTSTicker::GetCoreTicker().AddTicker(Delegate, DelaySeconds);
}
inline void C3DRemoveTicker(FC3DTickerHandle& Handle)
{
	if (Handle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(Handle);
		Handle.Reset();
	}
}
#else
using FC3DTickerHandle = FDelegateHandle;
inline FC3DTickerHandle C3DAddTicker(const FTickerDelegate& Delegate, float DelaySeconds = 0.0f)
{
	return FTicker::GetCoreTicker().AddTicker(Delegate, DelaySeconds);
}
inline void C3DRemoveTicker(FC3DTickerHandle& Handle)
{
	if (Handle.IsValid())
	{
		FTicker::GetCoreTicker().RemoveTicker(Handle);
		Handle.Reset();
	}
}
#endif
