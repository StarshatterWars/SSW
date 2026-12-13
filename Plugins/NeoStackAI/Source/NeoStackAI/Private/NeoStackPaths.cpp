// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NeoStackPaths.h"

#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"

FString FNeoStackPaths::GetUserDataRoot()
{
#if PLATFORM_WINDOWS
	const FString HomeDir = FPlatformMisc::GetEnvironmentVariable(TEXT("USERPROFILE"));
#else
	const FString HomeDir = FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
#endif

	if (!HomeDir.IsEmpty())
	{
		return FPaths::Combine(HomeDir, TEXT(".neostack"));
	}

	return FPaths::Combine(FPlatformProcess::UserSettingsDir(), TEXT("NeoStack"));
}

FString FNeoStackPaths::GetUserDataPath(const FString& RelativePath)
{
	return FPaths::Combine(GetUserDataRoot(), RelativePath);
}
