// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NeoStackUrl.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CoreDelegates.h"
#include "Misc/EngineVersion.h"
#include "NeoStackAIModule.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsPlatformMisc.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <shellapi.h>
#include <Shlwapi.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace NeoStackUrl
{
bool IsWebUrl(const FString& Url)
{
	if (Url.Len() > 8192) return false;
	const bool bScheme = Url.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase) || Url.StartsWith(TEXT("http://"), ESearchCase::IgnoreCase);
	if (!bScheme || Url.Len() <= 8) return false;
	for (const TCHAR Character : Url)
	{
		if (Character <= 0x20 || Character == 0x7f || Character == TEXT('"') || Character == TEXT('\'')
			|| Character == TEXT('<') || Character == TEXT('>') || Character == TEXT('`')) return false;
	}
	return true;
}

bool Open(const FString& Url, FString* OutError)
{
	if (OutError) OutError->Reset();
	if (Url.IsEmpty())
	{
		if (OutError) *OutError = TEXT("There is no link to open.");
		return false;
	}
#if PLATFORM_WINDOWS
	// Editor hooks (a custom URL handler, a veto) keep their meaning.
	const bool bHooked = FCoreDelegates::ShouldLaunchUrl.IsBound() || FCoreDelegates::LaunchCustomHandlerForURL.IsBound();
	if (!bHooked && IsWebUrl(Url))
	{
		// The shell resolves the protocol exactly as Windows Settings shows it.
		const INT_PTR Result = reinterpret_cast<INT_PTR>(::ShellExecuteW(nullptr, L"open", *Url, nullptr, nullptr, SW_SHOWNORMAL));
		if (Result > 32) return true;
		UE_LOG(LogNeoStackAI, Warning, TEXT("NeoStackUrl: Windows could not open a link (code %d); using the engine's browser lookup"), int32(Result));
	}
#endif
	FString Error;
	FPlatformProcess::LaunchURL(*Url, nullptr, &Error);
	if (OutError) *OutError = Error;
	return Error.IsEmpty();
}

#if PLATFORM_WINDOWS
namespace
{
// UE 5.5-5.7 build against an older Windows target where shlwapi.h hides these
// (Windows 8+). Their values are fixed by the Windows ABI.
constexpr DWORD AssocIsProtocol = 0x00001000; // ASSOCF_IS_PROTOCOL
constexpr ASSOCSTR AssocProgId = static_cast<ASSOCSTR>(20); // ASSOCSTR_PROGID

FString RegistryValue(const TCHAR* Key, const TCHAR* Name, bool bClassesRoot = false)
{
	FString Value;
	FWindowsPlatformMisc::QueryRegKey(bClassesRoot ? HKEY_CLASSES_ROOT : HKEY_CURRENT_USER, Key, Name, Value);
	return Value.IsEmpty() ? FString(TEXT("(missing)")) : Value;
}

FString ShellResolved(const TCHAR* Protocol, ASSOCSTR What)
{
	TCHAR Buffer[2048] = {};
	DWORD Size = UE_ARRAY_COUNT(Buffer);
	const HRESULT Result = ::AssocQueryStringW(AssocIsProtocol | ASSOCF_NOTRUNCATE, What, Protocol, TEXT("open"), Buffer, &Size);
	return Result == S_OK ? FString(Buffer) : FString::Printf(TEXT("(not resolved, 0x%08x)"), uint32(Result));
}
}
#endif

FString DescribeBrowserResolution()
{
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("Unreal Engine %s"), *FEngineVersion::Current().ToString(EVersionComponent::Patch)));
#if PLATFORM_WINDOWS
	const TCHAR* Base = TEXT("Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\");
	for (const TCHAR* Protocol : {TEXT("http"), TEXT("https")})
	{
		const FString Key = FString(Base) + Protocol;
		Lines.Add(FString::Printf(TEXT("%s: Windows opens %s (%s)"), Protocol,
			*ShellResolved(Protocol, ASSOCSTR_EXECUTABLE), *ShellResolved(Protocol, AssocProgId)));
		Lines.Add(FString::Printf(TEXT("%s: UserChoice=%s UserChoiceLatest=%s"), Protocol,
			*RegistryValue(*(Key + TEXT("\\UserChoice")), TEXT("ProgId")),
			*RegistryValue(*(Key + TEXT("\\UserChoiceLatest\\ProgId")), TEXT("ProgId"))));
	}
	Lines.Add(FString::Printf(TEXT("Engine fallback (HKCR http open): %s"), *RegistryValue(TEXT("http\\shell\\open\\command"), nullptr, true)));
	Lines.Add(TEXT("NeoStack opens web links through the Windows shell, so it uses the first line's browser."));
#else
	Lines.Add(TEXT("Links open through the engine's platform handler."));
#endif
	return FString::Join(Lines, TEXT("\n"));
}
}

// Console command: NSAI.BrowserInfo [open] — how this machine resolves the
// default browser, copied to the clipboard for support. `open` also opens a
// test page the way NeoStack opens every link.
static FAutoConsoleCommand GBrowserInfoCmd(
	TEXT("NSAI.BrowserInfo"),
	TEXT("Log how the default browser is resolved and copy it to the clipboard. Usage: NSAI.BrowserInfo [open]"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		const FString Report = NeoStackUrl::DescribeBrowserResolution();
		TArray<FString> Lines;
		Report.ParseIntoArrayLines(Lines);
		for (const FString& Line : Lines) UE_LOG(LogNeoStackAI, Display, TEXT("NSAI.BrowserInfo: %s"), *Line);
		FPlatformApplicationMisc::ClipboardCopy(*Report);
		UE_LOG(LogNeoStackAI, Display, TEXT("NSAI.BrowserInfo: copied to the clipboard"));
		if (Args.Num() > 0 && Args[0].Equals(TEXT("open"), ESearchCase::IgnoreCase))
		{
			FString Error;
			const bool bOpened = NeoStackUrl::Open(TEXT("https://neostack.dev"), &Error);
			UE_LOG(LogNeoStackAI, Display, TEXT("NSAI.BrowserInfo: test page %s%s"), bOpened ? TEXT("opened") : TEXT("failed: "), *Error);
		}
	})
);
