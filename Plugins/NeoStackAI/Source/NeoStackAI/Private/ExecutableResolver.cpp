// Copyright 2026 Betide Studio. All Rights Reserved.

#include "ExecutableResolver.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"

namespace
{
TArray<FString> GetSearchPaths()
{
	TArray<FString> Paths;

	// The process PATH first — but GUI processes (the editor launched from a
	// desktop shortcut) often carry a truncated PATH, hence the fallbacks.
	{
		const FString PathEnv = FPlatformMisc::GetEnvironmentVariable(TEXT("PATH"));
		TArray<FString> PathEntries;
#if PLATFORM_WINDOWS
		PathEnv.ParseIntoArray(PathEntries, TEXT(";"), true);
#else
		PathEnv.ParseIntoArray(PathEntries, TEXT(":"), true);
#endif
		Paths.Append(PathEntries);
	}

#if PLATFORM_MAC
	FString HomeDir = FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
	if (!HomeDir.IsEmpty())
	{
		Paths.Add(FPaths::Combine(HomeDir, TEXT("bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".bun/bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".npm-global/bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".nvm/current/bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT("n/bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".local/share/pnpm")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".local/bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".asdf/shims")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".volta/bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".fnm/current/bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".proto/shims")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".local/share/mise/shims")));
	}
	Paths.Add(TEXT("/usr/local/bin"));
	Paths.Add(TEXT("/opt/homebrew/bin"));
	Paths.Add(TEXT("/usr/bin"));
#elif PLATFORM_WINDOWS
	FString UserProfile = FPlatformMisc::GetEnvironmentVariable(TEXT("USERPROFILE"));
	if (!UserProfile.IsEmpty())
	{
		// Claude Code installs here via winget/install.ps1 (often not on PATH)
		Paths.Add(FPaths::Combine(UserProfile, TEXT(".local/bin")));
		Paths.Add(FPaths::Combine(UserProfile, TEXT(".codex/bin")));
		Paths.Add(FPaths::Combine(UserProfile, TEXT(".bun/bin")));
		Paths.Add(FPaths::Combine(UserProfile, TEXT(".volta/bin")));
		Paths.Add(FPaths::Combine(UserProfile, TEXT(".fnm/current/bin")));
		Paths.Add(FPaths::Combine(UserProfile, TEXT(".proto/shims")));
	}
	FString AppData = FPlatformMisc::GetEnvironmentVariable(TEXT("APPDATA"));
	if (!AppData.IsEmpty())
	{
		Paths.Add(FPaths::Combine(AppData, TEXT("npm")));
	}
#else
	FString HomeDir = FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
	if (!HomeDir.IsEmpty())
	{
		Paths.Add(FPaths::Combine(HomeDir, TEXT("bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".bun/bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".npm-global/bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".local/bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".asdf/shims")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".volta/bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".fnm/current/bin")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".proto/shims")));
		Paths.Add(FPaths::Combine(HomeDir, TEXT(".local/share/mise/shims")));
	}
	Paths.Add(TEXT("/usr/local/bin"));
	Paths.Add(TEXT("/usr/bin"));
#endif

	return Paths;
}
}

namespace NeoExecutableResolver
{
bool Resolve(const FString& ExecutableName, FString& OutResolvedPath)
{
	if (ExecutableName.IsEmpty())
	{
		return false;
	}

	// Explicit path: verify it exists.
	if (!FPaths::IsRelative(ExecutableName)
		|| ExecutableName.Contains(TEXT("/")) || ExecutableName.Contains(TEXT("\\")))
	{
		FString NormalizedPath = ExecutableName;
		FPaths::NormalizeFilename(NormalizedPath);
		if (IFileManager::Get().FileExists(*NormalizedPath))
		{
			OutResolvedPath = NormalizedPath;
			return true;
		}
		return false;
	}

	for (const FString& BasePath : GetSearchPaths())
	{
		const FString FullPath = FPaths::Combine(BasePath, ExecutableName);

#if PLATFORM_WINDOWS
		// Extensions FIRST, bare name last. npm installs BOTH `npx` (a Unix
		// shell script, unrunnable by CreateProcess) and `npx.cmd`; matching
		// the bare name would pick the shell script and ExecProcess on it
		// fails with ERROR_BAD_EXE_FORMAT (0xC1).
		for (const TCHAR* Extension : { TEXT(".cmd"), TEXT(".exe"), TEXT(".bat") })
		{
			const FString Candidate = FullPath + Extension;
			if (IFileManager::Get().FileExists(*Candidate))
			{
				OutResolvedPath = Candidate;
				return true;
			}
		}
#endif

		if (IFileManager::Get().FileExists(*FullPath))
		{
			OutResolvedPath = FullPath;
			return true;
		}
	}

	return false;
}
}
