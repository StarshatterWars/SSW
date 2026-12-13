// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/EngineVersionComparison.h"
#include "CrashReports/NativeCrashReportOperation.h"
#include "Runtime/Launch/Resources/Version.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Interfaces/IHttpResponse.h"
#include <atomic>

namespace NeoStackCrashReportTests
{
struct FOwnedFiles
{
	FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/CrashReportPreparation") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
	FString HistoryPath = Directory / TEXT("history.json");
	FString CrashRoot = Directory / TEXT("Crashes"), CrashId = TEXT("Crash-Owned");
	FString CrashFolder = CrashRoot / CrashId;
	FString Json = TEXT("[{\"crashId\":\"Crash-Owned\",\"errorMessage\":\"Owned diagnostics only\",\"fullLogSent\":false,\"unknown\":\"preserved\"}]");
	TArray<FString> OwnedFiles;
	bool bOwned = false, bCreatedRoot = false;
	FOwnedFiles()
	{
		bCreatedRoot = !IFileManager::Get().DirectoryExists(*Directory) && IFileManager::Get().MakeDirectory(*CrashFolder, true);
		bOwned = bCreatedRoot;
		if (bOwned) bOwned = WriteHistory(Json) && Write(TEXT("a.log"), { 'o', 'w', 'n', 'e', 'd', '\n' })
			&& Write(TEXT("b.dmp"), { 0, 1, 255 });
	}
	~FOwnedFiles()
	{
		// All names are created inside this fresh UUID root. No recursive delete,
		// ACL edits or access to the project's actual crash/history paths.
		if (!bCreatedRoot) return;
		for (const auto& Path : OwnedFiles) IFileManager::Get().Delete(*Path, false, false, true);
		IFileManager::Get().Delete(*HistoryPath, false, false, true);
        IFileManager::Get().Delete(*(HistoryPath + TEXT(".uploads.json")), false, false, true);
		IFileManager::Get().DeleteDirectory(*(CrashFolder / TEXT("nested")), false, false);
		IFileManager::Get().DeleteDirectory(*CrashFolder, false, false);
		IFileManager::Get().DeleteDirectory(*CrashRoot, false, false);
		IFileManager::Get().DeleteDirectory(*Directory, false, false);
	}
	bool WriteHistory(const FString& Text) const
	{ return FFileHelper::SaveStringToFile(Text, *HistoryPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM); }
	bool Write(const FString& Name, const TArray<uint8>& Bytes)
	{
		const FString Path = CrashFolder / Name;
		OwnedFiles.AddUnique(Path); return FFileHelper::SaveArrayToFile(Bytes, *Path);
	}
	NeoStackCrashReports::FManualReportInputs Inputs() const
	{
		NeoStackCrashReports::FManualReportInputs Result; Result.CrashId = CrashId; Result.HistoryPath = HistoryPath;
		Result.HistoryIdentity = NeoStackCrashReports::CrashHistoryIdentity(Json); Result.CrashRoots = { CrashRoot };
		Result.RequestUrl = TEXT("https://owned-fixture.invalid/crash"); return Result;
	}
	FString ReadHistory() const { FString Value; FFileHelper::LoadFileToString(Value, *HistoryPath); return Value; }
};
class FUploadResponse final : public IHttpResponse
{
public:
 explicit FUploadResponse(int32 InCode) : Code(InCode) {}
#if UE_VERSION_OLDER_THAN(5, 6, 0)
 FString GetURL() const override { ++PrivateReads; return Private; }
#else
 const FString& GetURL() const override { ++PrivateReads; return Private; }
#endif
 const FString& GetEffectiveURL() const override { ++PrivateReads; return Private; }
 EHttpRequestStatus::Type GetStatus() const override { return EHttpRequestStatus::Succeeded; }
 EHttpFailureReason GetFailureReason() const override { return EHttpFailureReason::None; }
 FString GetURLParameter(const FString&) const override { ++PrivateReads; return Private; }
 FString GetHeader(const FString&) const override { ++PrivateReads; return Private; }
 TArray<FString> GetAllHeaders() const override { ++PrivateReads; return {Private}; }
 FString GetContentType() const override { return TEXT("text/plain"); }
 uint64 GetContentLength() const override { return 0; }
 const TArray<uint8>& GetContent() const override { ++PrivateReads; return Bytes; }
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 8
 TArray<uint8> TakeContent() override { ++PrivateReads; return {}; }
#endif
 int32 GetResponseCode() const override { return Code; }
 FString GetContentAsString() const override { ++PrivateReads; return Private; }
#if !UE_VERSION_OLDER_THAN(5, 6, 0)
 FUtf8StringView GetContentAsUtf8StringView() const override { ++PrivateReads; return {}; }
#endif
 mutable int32 PrivateReads = 0;
private:
 int32 Code; FString Private = TEXT("must-not-read-private-response-material"); TArray<uint8> Bytes;
};
struct FPreparationGate
{
	FEventRef Entered{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	std::atomic<bool> bTimedOut{false}, bWasGameThread{false}, bCancelled{false};
	void Wait(const NeoStackNativeChat::FBackgroundJobCancellation& Cancellation)
	{
		bWasGameThread.store(IsInGameThread()); Entered->Trigger();
		const double Deadline = FPlatformTime::Seconds() + 10;
		while (!Cancellation.IsCancelled() && FPlatformTime::Seconds() < Deadline)
			if (Release->Wait(5)) return;
		bCancelled.store(Cancellation.IsCancelled()); bTimedOut.store(!Cancellation.IsCancelled());
	}
};
}
#endif
