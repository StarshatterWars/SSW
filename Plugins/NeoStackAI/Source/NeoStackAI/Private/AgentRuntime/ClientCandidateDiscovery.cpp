// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/ClientCandidateDiscovery.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include <appmodel.h>
#endif

namespace NeoStackClientReadiness
{
namespace
{
bool ValidLocalPath(const FString& Path)
{
	if (Path.IsEmpty() || Path.Len() > MaxPathCharacters || FPaths::IsRelative(Path)) return false;
	for (TCHAR C : Path) if (C < 32 || C == 127 || C == TEXT('"')) return false;
#if PLATFORM_WINDOWS
	// Do not send automatic discovery to UNC shares or device paths. Browse is
	// separate, and an individual local OS call still cannot be forcibly stopped.
	if (Path.Len() < 3 || !FChar::IsAlpha(Path[0]) || Path[1] != TEXT(':')
		|| (Path[2] != TEXT('/') && Path[2] != TEXT('\\'))) return false;
#endif
	return true;
}

class FLocalDiscoveryIO final : public IClientDiscoveryIO
{
public:
	virtual FRegisteredDesktopCandidates FindRegisteredDesktop(EClient Client, TFunctionRef<bool()> IsCancelled) override;
	virtual FExecutableInspection InspectExecutable(const FString& Path, TFunctionRef<bool()> IsCancelled) override;
};

#if PLATFORM_WINDOWS
FString CaptureEnvironment(const TCHAR* Name, int32 Limit, bool& Truncated)
{
	TArray<TCHAR> Buffer; Buffer.SetNumZeroed(Limit + 1);
	const DWORD Length = ::GetEnvironmentVariableW(Name, Buffer.GetData(), static_cast<DWORD>(Buffer.Num()));
	if (Length >= static_cast<DWORD>(Buffer.Num())) { Truncated = true; return {}; }
	return FString(static_cast<int32>(Length), Buffer.GetData());
}

// Four exact registry values at most, never an uninstall/config tree scan.
void ReadAppPath(EClient Client, const TCHAR* ExecutableName, FRegisteredDesktopCandidates& Result,
	TFunctionRef<bool()> IsCancelled)
{
	const FString SubKey = FString(TEXT("Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\")) + ExecutableName;
	for (HKEY Root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
	{
		for (REGSAM View : {KEY_WOW64_64KEY, KEY_WOW64_32KEY})
		{
			if (IsCancelled()) return;
			HKEY Key = nullptr;
			const LSTATUS Open = ::RegOpenKeyExW(Root, *SubKey, 0, KEY_QUERY_VALUE | View, &Key);
			if (Open == ERROR_FILE_NOT_FOUND || Open == ERROR_PATH_NOT_FOUND) continue;
			if (Open != ERROR_SUCCESS) { Result.bIncomplete = true; continue; }
			TCHAR Buffer[MaxPathCharacters + 1] = {};
			DWORD Bytes = sizeof(Buffer), Type = 0;
			const LSTATUS Read = ::RegQueryValueExW(Key, nullptr, nullptr, &Type, reinterpret_cast<BYTE*>(Buffer), &Bytes);
			::RegCloseKey(Key);
			if (IsCancelled()) return;
			if (Read != ERROR_SUCCESS || Type != REG_SZ || Bytes < sizeof(TCHAR) || Bytes > sizeof(Buffer)
				|| Bytes % sizeof(TCHAR) != 0 || Buffer[Bytes / sizeof(TCHAR) - 1] != 0)
			{ Result.bIncomplete = true; continue; }
			FString Path(static_cast<int32>(Bytes / sizeof(TCHAR) - 1), Buffer);
			if (Path.StartsWith(TEXT("\"")) && Path.EndsWith(TEXT("\""))) Path = Path.Mid(1, Path.Len() - 2);
			if (!ValidLocalPath(Path)) { Result.bIncomplete = true; continue; }
			Result.Candidates.Add({Client, ESurface::Desktop, ECandidateSource::AppRegistration, MoveTemp(Path)});
		}
	}
}

void ReadPackage(EClient Client, const TCHAR* Family, const TCHAR* RelativeExecutable,
	FRegisteredDesktopCandidates& Result, TFunctionRef<bool()> IsCancelled)
{
	if (IsCancelled()) return;
	// Current-user family registration, not a WindowsApps directory enumeration.
	// Family/executable pairs match the published Appx manifests.
	constexpr UINT32 MaxPackages = 4, MaxPackageCharacters = 16384;
	PWSTR Names[MaxPackages] = {};
	TArray<TCHAR> Buffer; Buffer.SetNumZeroed(MaxPackageCharacters);
	UINT32 Count = MaxPackages, Characters = MaxPackageCharacters;
	const LONG Found = ::GetPackagesByPackageFamily(Family, &Count, Names, &Characters, Buffer.GetData());
	if (IsCancelled()) return;
	if (Found != ERROR_SUCCESS || Count > MaxPackages || Characters > MaxPackageCharacters)
	{ Result.bIncomplete = true; return; }
	for (UINT32 Index = 0; Index < Count; ++Index)
	{
		if (IsCancelled()) return;
		TCHAR Directory[MaxPathCharacters + 1] = {};
		UINT32 Length = UE_ARRAY_COUNT(Directory);
		const LONG Read = ::GetPackagePathByFullName(Names[Index], &Length, Directory);
		if (IsCancelled()) return;
		if (Read != ERROR_SUCCESS || Length == 0 || Length > UE_ARRAY_COUNT(Directory) || Directory[Length - 1] != 0)
		{ Result.bIncomplete = true; continue; }
		const FString Path = FString(static_cast<int32>(Length - 1), Directory) / RelativeExecutable;
		if (!ValidLocalPath(Path)) { Result.bIncomplete = true; continue; }
		Result.Candidates.Add({Client, ESurface::Desktop, ECandidateSource::InstalledPackage, Path});
	}
}

FString ReadBoundedFileVersion(const FString& Path, TFunctionRef<bool()> IsCancelled)
{
	if (IsCancelled()) return {};
	// Core's GetFileVersion allocates the resource-reported size without a cap.
	// Load only the system DLL, and cap this metadata read independently of PE size.
	TCHAR SystemDirectory[MAX_PATH + 1] = {};
	const UINT Length = ::GetSystemDirectoryW(SystemDirectory, UE_ARRAY_COUNT(SystemDirectory));
	if (Length == 0 || Length >= UE_ARRAY_COUNT(SystemDirectory)) return {};
	const FString LibraryPath = FString(static_cast<int32>(Length), SystemDirectory) / TEXT("version.dll");
	HMODULE Library = ::LoadLibraryExW(*LibraryPath, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (!Library) return {};
	using FSize = DWORD(WINAPI*)(LPCWSTR, LPDWORD);
	using FRead = BOOL(WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
	using FQuery = BOOL(WINAPI*)(LPCVOID, LPCWSTR, LPVOID*, PUINT);
	const auto Size = reinterpret_cast<FSize>(FPlatformProcess::GetDllExport(Library, TEXT("GetFileVersionInfoSizeW")));
	const auto Read = reinterpret_cast<FRead>(FPlatformProcess::GetDllExport(Library, TEXT("GetFileVersionInfoW")));
	const auto Query = reinterpret_cast<FQuery>(FPlatformProcess::GetDllExport(Library, TEXT("VerQueryValueW")));
	FString Version;
	if (Size && Read && Query && !IsCancelled())
	{
		const DWORD Bytes = Size(*Path, nullptr);
		if (Bytes > 0 && Bytes <= 64 * 1024 && !IsCancelled())
		{
			TArray<uint8> Buffer; Buffer.SetNumZeroed(static_cast<int32>(Bytes));
			if (Read(*Path, 0, Bytes, Buffer.GetData()) && !IsCancelled())
			{
				VS_FIXEDFILEINFO* Info = nullptr; UINT InfoBytes = 0;
				if (Query(Buffer.GetData(), TEXT("\\"), reinterpret_cast<LPVOID*>(&Info), &InfoBytes)
					&& Info && InfoBytes >= sizeof(VS_FIXEDFILEINFO) && Info->dwSignature == 0xfeef04bd)
				{
					Version = FString::Printf(TEXT("%u.%u.%u.%u"), HIWORD(Info->dwFileVersionMS), LOWORD(Info->dwFileVersionMS),
						HIWORD(Info->dwFileVersionLS), LOWORD(Info->dwFileVersionLS));
				}
			}
		}
	}
	::FreeLibrary(Library);
	return Version;
}
#endif

FRegisteredDesktopCandidates FLocalDiscoveryIO::FindRegisteredDesktop(EClient Client, TFunctionRef<bool()> IsCancelled)
{
	FRegisteredDesktopCandidates Result;
#if PLATFORM_WINDOWS
	switch (Client)
	{
	case EClient::Claude:
		ReadPackage(Client, TEXT("Claude_pzs8sxrjxfjjc"), TEXT("app/Claude.exe"), Result, IsCancelled);
		ReadAppPath(Client, TEXT("Claude.exe"), Result, IsCancelled); break;
	case EClient::Codex:
		ReadPackage(Client, TEXT("OpenAI.Codex_2p2nqsd0c76g0"), TEXT("app/ChatGPT.exe"), Result, IsCancelled); break;
	case EClient::Antigravity: ReadAppPath(Client, TEXT("Antigravity.exe"), Result, IsCancelled); break;
	// A copilot CLI is not evidence of GitHub's separately packaged desktop app.
	default: Result.bSupported = false; break;
	}
#else
	Result.bSupported = false;
#endif
	return Result;
}

FExecutableInspection FLocalDiscoveryIO::InspectExecutable(const FString& Path, TFunctionRef<bool()> IsCancelled)
{
	FExecutableInspection Result;
	if (IsCancelled()) return Result;
#if PLATFORM_WINDOWS
	const DWORD Attributes = ::GetFileAttributesW(*Path);
	if (Attributes == INVALID_FILE_ATTRIBUTES)
	{
		const DWORD Error = ::GetLastError();
		Result.bInspectionFailed = Error != ERROR_FILE_NOT_FOUND && Error != ERROR_PATH_NOT_FOUND;
		return Result;
	}
	Result.bExists = true;
	if ((Attributes & FILE_ATTRIBUTE_DIRECTORY) || IsCancelled()) return Result;
#endif
	TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path));
	if (!File) { Result.bInspectionFailed = true; return Result; }
	if (IsCancelled()) return Result;
	Result.bExists = true;
#if PLATFORM_WINDOWS
	const int64 FileSize = File->Size();
	if (Path.EndsWith(TEXT(".cmd"), ESearchCase::IgnoreCase) || Path.EndsWith(TEXT(".bat"), ESearchCase::IgnoreCase))
	{
		uint8 Prefix[32] = {};
		const int32 Bytes = static_cast<int32>(FMath::Min<int64>(FileSize, sizeof(Prefix)));
		if (Bytes >= 9 && !IsCancelled() && File->Read(Prefix, Bytes) && !IsCancelled())
		{
			// npm's Windows launcher format. No config or arbitrary script is run.
			static constexpr ANSICHAR Expected[] = "@echo off";
			bool Matches = true;
			for (int32 I = 0; I < 9; ++I) Matches &= FChar::ToLower(static_cast<TCHAR>(Prefix[I])) == Expected[I];
			Result.bCommandScript = Matches && (Bytes == 9 || Prefix[9] == '\r' || Prefix[9] == '\n');
		}
		return Result;
	}
	// Two tiny reads, no mapping/loading/executing the application. Zero-byte
	// app-execution aliases and console-only CLIs cannot establish desktop evidence.
	uint8 Dos[64] = {}, Header[94] = {};
	auto U16 = [](const uint8* P) { return uint16(P[0]) | (uint16(P[1]) << 8); };
	if (FileSize < sizeof(Dos) || IsCancelled() || !File->Read(Dos, sizeof(Dos)) || IsCancelled()
		|| U16(Dos) != 0x5a4d) return Result;
	const uint32 Offset = uint32(Dos[60]) | (uint32(Dos[61]) << 8) | (uint32(Dos[62]) << 16) | (uint32(Dos[63]) << 24);
	if (Offset < sizeof(Dos) || Offset > 64 * 1024 || !File->Seek(Offset) || IsCancelled()
		|| !File->Read(Header, sizeof(Header)) || IsCancelled()) return Result;
	if (Header[0] != 'P' || Header[1] != 'E' || Header[2] != 0 || Header[3] != 0 || U16(Header + 20) < 70
		|| !(U16(Header + 22) & IMAGE_FILE_EXECUTABLE_IMAGE) || (U16(Header + 22) & IMAGE_FILE_DLL)
		|| (U16(Header + 24) != 0x10b && U16(Header + 24) != 0x20b)) return Result;
	Result.bNativeExecutable = true;
	Result.bGraphicalExecutable = U16(Header + 24 + 68) == IMAGE_SUBSYSTEM_WINDOWS_GUI;
	File.Reset();
	Result.FileVersion = ReadBoundedFileVersion(Path, IsCancelled);
#endif
	return Result;
}
}

bool FLocalDiscoveryInputs::operator==(const FLocalDiscoveryInputs& Other) const
{
	return Key == Other.Key && bCaptureTruncated == Other.bCaptureTruncated
		&& UserHome.Equals(Other.UserHome, ESearchCase::CaseSensitive)
		&& LocalAppData.Equals(Other.LocalAppData, ESearchCase::CaseSensitive)
		&& RoamingAppData.Equals(Other.RoamingAppData, ESearchCase::CaseSensitive)
		&& ProgramFiles.Equals(Other.ProgramFiles, ESearchCase::CaseSensitive)
		&& ProgramFilesX86.Equals(Other.ProgramFilesX86, ESearchCase::CaseSensitive)
		&& ExplicitExecutablePath.Equals(Other.ExplicitExecutablePath, ESearchCase::CaseSensitive)
		&& ExecutableSearchPath.Equals(Other.ExecutableSearchPath, ESearchCase::CaseSensitive);
}
FLocalDiscoveryInputs CaptureLocalDiscoveryInputs(const FKey& Key)
{
	check(IsInGameThread());
	FLocalDiscoveryInputs Inputs; Inputs.Key = Key;
#if PLATFORM_WINDOWS
	if (Key.Environment == EEnvironment::Windows)
	{
		Inputs.UserHome = CaptureEnvironment(TEXT("USERPROFILE"), MaxPathCharacters, Inputs.bCaptureTruncated);
		Inputs.LocalAppData = CaptureEnvironment(TEXT("LOCALAPPDATA"), MaxPathCharacters, Inputs.bCaptureTruncated);
		Inputs.RoamingAppData = CaptureEnvironment(TEXT("APPDATA"), MaxPathCharacters, Inputs.bCaptureTruncated);
		Inputs.ProgramFiles = CaptureEnvironment(TEXT("ProgramFiles"), MaxPathCharacters, Inputs.bCaptureTruncated);
		Inputs.ProgramFilesX86 = CaptureEnvironment(TEXT("ProgramFiles(x86)"), MaxPathCharacters, Inputs.bCaptureTruncated);
		Inputs.ExecutableSearchPath = CaptureEnvironment(TEXT("PATH"), MaxCapturedPathCharacters, Inputs.bCaptureTruncated);
	}
#endif
	return Inputs;
}
EReason ValidateLocalDiscoveryInputs(const FLocalDiscoveryInputs& Inputs)
{
	if (Inputs.Key.CanonicalProject.Len() > MaxPathCharacters) return EReason::InvalidIdentity;
	FInput Shape; Shape.Key = Inputs.Key;
	const EReason Identity = ValidateInput(Shape);
	if (Identity != EReason::None) return Identity;
	if (!Inputs.ExplicitExecutablePath.IsEmpty() && !ValidLocalPath(Inputs.ExplicitExecutablePath)) return EReason::InvalidCandidate;
	for (const FString* Path : {&Inputs.UserHome, &Inputs.LocalAppData, &Inputs.RoamingAppData, &Inputs.ProgramFiles, &Inputs.ProgramFilesX86})
		if (Path->Len() > MaxPathCharacters) return EReason::InvalidCandidate;
	return Inputs.ExecutableSearchPath.Len() > MaxCapturedPathCharacters ? EReason::InvalidCandidate : EReason::None;
}
FSnapshot DiscoverLocalClient(const FLocalDiscoveryInputs& Inputs, TFunctionRef<bool()> IsCancelled,
	const TSharedPtr<IClientDiscoveryIO, ESPMode::ThreadSafe>& InjectedIO)
{
	FSnapshot Result;
	Result.Reason = ValidateLocalDiscoveryInputs(Inputs);
	if (Result.Reason != EReason::None) { Result.Status = EStatus::InvalidInput; return Result; }
	Result.Key = Inputs.Key;
	if (CurrentEnvironment() == EEnvironment::Unknown || Inputs.Key.Environment != CurrentEnvironment())
	{ Result.Status = EStatus::UnsupportedEnvironment; Result.Reason = EReason::EnvironmentNotLocal; return Result; }
	if (Inputs.Key.Environment != EEnvironment::Windows)
	{ Result.Status = EStatus::NoCandidates; Result.Reason = EReason::AutomaticDiscoveryUnsupported; return Result; }
	TSharedPtr<IClientDiscoveryIO, ESPMode::ThreadSafe> IO = InjectedIO;
	if (!IO) IO = MakeShared<FLocalDiscoveryIO, ESPMode::ThreadSafe>();
	FInput Candidates; Candidates.Key = Inputs.Key;
	bool Incomplete = Inputs.bCaptureTruncated && Inputs.ExplicitExecutablePath.IsEmpty(), Supported = true, InvalidExecutable = false;
	auto Add = [&](FString Path, ECandidateSource Source)
	{
		if (!ValidLocalPath(Path)) { Incomplete = true; return; }
		FPaths::NormalizeFilename(Path);
		for (const FCandidate& Prior : Candidates.Candidates)
			if (Prior.ExecutablePath.Equals(Path, ESearchCase::IgnoreCase)) return;
		if (Candidates.Candidates.Num() == MaxCandidates) { Incomplete = true; return; }
		Candidates.Candidates.Add({Inputs.Key.Client, Inputs.Key.Surface, Source, MoveTemp(Path)});
	};
	auto Standard = [&](const FString& Root, const TCHAR* Relative)
	{ if (!Root.IsEmpty()) Add(Root / Relative, ECandidateSource::StandardLocation); };
	if (IsCancelled()) { Result.Status = EStatus::Cancelled; Result.Reason = EReason::Cancelled; return Result; }
	if (!Inputs.ExplicitExecutablePath.IsEmpty()) Add(Inputs.ExplicitExecutablePath, ECandidateSource::ExplicitPath);
	else if (Inputs.Key.Surface == ESurface::Desktop)
	{
		const FRegisteredDesktopCandidates Registered = IO->FindRegisteredDesktop(Inputs.Key.Client, IsCancelled);
		Incomplete |= Registered.bIncomplete; Supported = Registered.bSupported;
		if (Registered.Candidates.Num() > MaxCandidates) Incomplete = true;
		else for (const FCandidate& Candidate : Registered.Candidates)
		{
			if (Candidate.Client != Inputs.Key.Client || Candidate.Surface != ESurface::Desktop
				|| (Candidate.Source != ECandidateSource::AppRegistration && Candidate.Source != ECandidateSource::InstalledPackage))
			{ Incomplete = true; continue; }
			Add(Candidate.ExecutablePath, Candidate.Source);
		}
		if (Inputs.Key.Client == EClient::Claude) Standard(Inputs.LocalAppData, TEXT("AnthropicClaude/claude.exe"));
		if (Inputs.Key.Client == EClient::Antigravity)
		{
			Standard(Inputs.LocalAppData, TEXT("Programs/Antigravity/Antigravity.exe"));
			Standard(Inputs.ProgramFiles, TEXT("Antigravity/Antigravity.exe"));
			Standard(Inputs.ProgramFilesX86, TEXT("Antigravity/Antigravity.exe"));
		}
	}
	else
	{
		const TCHAR* Command = nullptr;
		switch (Inputs.Key.Client)
		{
		case EClient::Claude: Command = TEXT("claude"); break;
		case EClient::Codex: Command = TEXT("codex"); break;
		case EClient::Copilot: Command = TEXT("copilot"); break;
		case EClient::Antigravity: Command = TEXT("agy"); break;
		}
		const FString Exe = FString(Command) + TEXT(".exe"), Cmd = FString(Command) + TEXT(".cmd");
		Standard(Inputs.UserHome, *(TEXT(".local/bin/") + Exe));
		Standard(Inputs.RoamingAppData, *(TEXT("npm/") + Cmd));
		if (Inputs.Key.Client == EClient::Antigravity) Standard(Inputs.LocalAppData, TEXT("agy/bin/agy.exe"));
		// Parse only the bounded captured PATH; do not ask a shell, consult PATHEXT,
		// expand variables, resolve the current directory, or traverse directories.
		int32 Begin = 0;
		for (int32 End = 0; End <= Inputs.ExecutableSearchPath.Len(); ++End)
		{
			if (IsCancelled()) break;
			if (End != Inputs.ExecutableSearchPath.Len() && Inputs.ExecutableSearchPath[End] != TEXT(';')) continue;
			FString Directory = Inputs.ExecutableSearchPath.Mid(Begin, End - Begin).TrimStartAndEnd(); Begin = End + 1;
			if (Directory.IsEmpty()) continue;
			if (Directory.StartsWith(TEXT("\"")) && Directory.EndsWith(TEXT("\""))) Directory = Directory.Mid(1, Directory.Len() - 2);
			if (!ValidLocalPath(Directory)) { Incomplete = true; continue; }
			Add(Directory / Exe, ECandidateSource::CommandSearchPath); Add(Directory / Cmd, ECandidateSource::CommandSearchPath);
			if (Candidates.Candidates.Num() == MaxCandidates && End < Inputs.ExecutableSearchPath.Len()) { Incomplete = true; break; }
		}
	}
	for (const FCandidate& Candidate : Candidates.Candidates)
	{
		if (IsCancelled()) break;
		const FExecutableInspection File = IO->InspectExecutable(Candidate.ExecutablePath, IsCancelled);
		++Result.Installation.CheckedCandidates;
		if (IsCancelled()) break;
		if (File.bInspectionFailed) { Incomplete = true; continue; }
		// CLI .cmd scripts are only file evidence. Desktop requires a native GUI
		// executable from its own candidate set; no desktop inference from a CLI.
		if (!File.bExists) continue;
		const bool ValidExecutable = Inputs.Key.Surface == ESurface::Desktop
			? File.bNativeExecutable && File.bGraphicalExecutable : File.bNativeExecutable || File.bCommandScript;
		if (!ValidExecutable) { InvalidExecutable = true; continue; }
		Result.Installation.State = EFileEvidence::Found;
		Result.Installation.ExecutablePath = Candidate.ExecutablePath; Result.Installation.Source = Candidate.Source;
		if (File.bNativeExecutable && !File.FileVersion.IsEmpty() && File.FileVersion.Len() <= 64)
		{ Result.Version.State = EVersionEvidence::Observed; Result.Version.Version = File.FileVersion; }
		break;
	}
	if (IsCancelled()) { Result.Installation = {}; Result.Version = {}; Result.Status = EStatus::Cancelled; Result.Reason = EReason::Cancelled; return Result; }
	if (Result.Installation.State == EFileEvidence::Found) Result.Status = EStatus::Complete;
	else if (Incomplete) { Result.Status = EStatus::Unavailable; Result.Reason = EReason::DiscoveryIncomplete; }
	else if (InvalidExecutable) { Result.Status = EStatus::Unavailable; Result.Reason = EReason::CandidateNotExecutable; }
	else if (!Supported) { Result.Status = EStatus::NoCandidates; Result.Reason = EReason::AutomaticDiscoveryUnsupported; }
	else if (Candidates.Candidates.IsEmpty()) { Result.Status = EStatus::NoCandidates; Result.Reason = EReason::NoMatchingCandidates; }
	else { Result.Status = EStatus::Complete; Result.Installation.State = EFileEvidence::NotFound; }
	if (Result.Status == EStatus::Complete) Result.ObservedAtUtc = FDateTime::UtcNow();
	return Result;
}
}
