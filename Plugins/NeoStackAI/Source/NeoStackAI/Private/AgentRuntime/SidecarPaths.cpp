// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/SidecarPaths.h"
#include "AgentRuntime/RuntimeBundle.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"

namespace NeoStackSidecarPaths
{
TArray<FString> BundledDirectories()
{
	TArray<FString> Directories;
	if (FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_RUNTIME_IGNORE_BUNDLED")) == TEXT("1"))
	{
		return Directories;
	}
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
	if (!Plugin)
	{
		return Directories;
	}
	const FString Platform = FPlatformProcess::GetBinariesSubdirectory();
	const FString BaseDir = Plugin->GetBaseDir();
	Directories.Add(FPaths::ConvertRelativePathToFull(BaseDir / TEXT("Binaries") / Platform));
	Directories.Add(FPaths::ConvertRelativePathToFull(BaseDir / TEXT("Source/ThirdParty/NeoStackConnect/bin") / Platform));
	return Directories;
}

TArray<FString> CandidateDirectories()
{
	TArray<FString> Directories = BundledDirectories();
	// Last, and only once its signed manifest and every file verified.
	const FString Downloaded = NeoStackRuntimeBundle::ActiveDirectory();
	if (!Downloaded.IsEmpty())
	{
		Directories.Add(Downloaded);
	}
	return Directories;
}

FString FindBundledFile(const TCHAR* FileName)
{
	for (const FString& Directory : CandidateDirectories())
	{
		const FString Path = Directory / FileName;
		if (FPaths::FileExists(Path))
		{
			return Path;
		}
	}
	return FString();
}

FString ConnectBundleDirectory()
{
	const TArray<FString> Directories = CandidateDirectories();
	for (const FString& Directory : Directories)
	{
		if (FPaths::FileExists(Directory / TEXT("neostack-connect.json")))
		{
			return Directory;
		}
	}
	return Directories.Num() > 0 ? Directories[0] : FString();
}

FString DesktopSharedStateRoot()
{
	const FString Override = FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_DESKTOP_STATE_DIR"));
	if (!Override.IsEmpty())
	{
		return Override;
	}
#if PLATFORM_WINDOWS
	const FString Base = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
	return Base.IsEmpty() ? FString()
		: FPaths::Combine(Base, TEXT("NeoStack"), TEXT("DesktopV2"));
#elif PLATFORM_MAC
	const FString Home = FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
	return Home.IsEmpty() ? FString()
		: FPaths::Combine(Home, TEXT("Library"), TEXT("Application Support"),
			TEXT("NeoStack"), TEXT("DesktopV2"));
#else
	// Linux uses XDG state with lowercased names (see default_state_path).
	const FString XdgState = FPlatformMisc::GetEnvironmentVariable(TEXT("XDG_STATE_HOME"));
	if (!XdgState.IsEmpty())
	{
		return FPaths::Combine(XdgState, TEXT("neostack"), TEXT("desktopv2"));
	}
	const FString Home = FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
	return Home.IsEmpty() ? FString()
		: FPaths::Combine(Home, TEXT(".local"), TEXT("state"),
			TEXT("neostack"), TEXT("desktopv2"));
#endif
}
}
