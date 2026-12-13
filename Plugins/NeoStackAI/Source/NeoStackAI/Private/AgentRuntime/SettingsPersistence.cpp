// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/SettingsPersistence.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <cstdio>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#endif
bool NeoStackSettingsPersistence::ReplacePreparedSibling(const FString& Path, const FString& PreparedPath)
{
#if PLATFORM_WINDOWS
	return !!::MoveFileExW(*PreparedPath, *Path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
#else
	return std::rename(TCHAR_TO_UTF8(*PreparedPath), TCHAR_TO_UTF8(*Path)) == 0;
#endif
}

bool NeoStackSettingsPersistence::WriteChecked(const FString& Path, const FString& Contents, FString& Error)
{
	Error.Reset();
	auto& Files = IFileManager::Get();
	if (Files.FileExists(*Path) && Files.IsReadOnly(*Path)) { Error = TEXT("Settings file is read-only. Changes were not saved."); return false; }
	if (!Files.MakeDirectory(*FPaths::GetPath(Path), true)) { Error = TEXT("Settings directory is unavailable."); return false; }
	const FString Temporary = Path + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
#if !PLATFORM_WINDOWS
	const int Descriptor = ::open(TCHAR_TO_UTF8(*Temporary), O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
	if (Descriptor < 0) { Error = TEXT("Could not create private settings file."); return false; }
	::close(Descriptor);
#endif
	FString Verified;
	if (!FFileHelper::SaveStringToFile(Contents, *Temporary, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		|| !FFileHelper::LoadFileToString(Verified, *Temporary) || Verified != Contents)
	{
		Files.Delete(*Temporary); Error = TEXT("Settings write verification failed. Previous settings were preserved."); return false;
	}
#if !PLATFORM_WINDOWS
	if (::chmod(TCHAR_TO_UTF8(*Temporary), S_IRUSR | S_IWUSR) != 0)
	{
		Files.Delete(*Temporary); Error = TEXT("Could not restrict settings file permissions. Previous settings were preserved."); return false;
	}
#endif
	const bool Moved = ReplacePreparedSibling(Path, Temporary);
	if (!Moved) { Files.Delete(*Temporary); Error = TEXT("Could not replace settings. Previous settings were preserved."); return false; }
	return true;
}
