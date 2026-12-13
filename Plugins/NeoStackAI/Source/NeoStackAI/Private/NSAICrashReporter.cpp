// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NSAICrashReporter.h"
#include "NativeChat/NativePluginSettings.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Misc/ScopeExit.h"
#include "CrashReports/NativeCrashReportOperation.h"
#include "NeoTelemetry.h"
#include "ACPSettings.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"
#include "GenericPlatform/GenericPlatformCrashContext.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Interfaces/IPluginManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Misc/App.h"
#include "Misc/Compression.h"
#include "Misc/EngineVersion.h"
#include "Serialization/MemoryWriter.h"
#include "PlatformHttp.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <sys/stat.h>
#include <errno.h>
#endif

DEFINE_LOG_CATEGORY_STATIC(LogAIKCrash, Log, All);

// Static members
TMap<FString, FString> FNSAICrashReporter::CrashContextData;
FCriticalSection FNSAICrashReporter::ContextLock;

// Max crash history entries to keep
static constexpr int32 MaxCrashHistoryEntries = 30;


FNSAICrashReporter& FNSAICrashReporter::Get()
{
	static FNSAICrashReporter Instance;
	return Instance;
}

// ============================================
// Lifecycle
// ============================================

void FNSAICrashReporter::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;
	ManualReports = MakeShared<NeoStackCrashReports::FManualReportService>();
	ManualReports->Start();

	// Set persistent crash context so crash dumps include our plugin info
	FGenericCrashContext::SetEngineData(TEXT("NSAI.Loaded"), TEXT("true"));

	// Get plugin version
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
	if (Plugin.IsValid())
	{
		FGenericCrashContext::SetEngineData(TEXT("NSAI.Version"), Plugin->GetDescriptor().VersionName);
	}

	// Register crash delegates
	CrashDelegateHandle = FCoreDelegates::OnHandleSystemError.AddRaw(this, &FNSAICrashReporter::OnCrash);
	EnsureDelegateHandle = FCoreDelegates::OnHandleSystemEnsure.AddRaw(this, &FNSAICrashReporter::OnEnsure);
	ShutdownErrorHandle = FCoreDelegates::OnShutdownAfterError.AddRaw(this, &FNSAICrashReporter::OnShutdownAfterError);

	// Check for crashes from previous session (deferred to allow editor to finish loading)
	DetectionTicker = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([this](float) -> bool
		{
			DetectionTicker.Reset();
			if (bInitialized) DetectPreviousCrashes();
			return false; // One-shot
		}),
		3.0f); // 3 second delay after startup

	UE_LOG(LogAIKCrash, Log, TEXT("NeoStack AI crash reporter initialized"));
}

void FNSAICrashReporter::Shutdown()
{
	if (!bInitialized) return;

	if (DetectionTicker.IsValid()) { FTSTicker::GetCoreTicker().RemoveTicker(DetectionTicker); DetectionTicker.Reset(); }
	if (const auto Notice = ReviewNotification.Pin())
	{ Notice->SetEnabled(false); Notice->SetFadeOutDuration(0); Notice->SetExpireDuration(0); Notice->ExpireAndFadeout(); }
	ReviewNotification.Reset();
	// Native panels close first. Drain cancelled preparation before unloading.
	if (ManualReports) { ManualReports->Shutdown(); ManualReports.Reset(); }

	FCoreDelegates::OnHandleSystemError.Remove(CrashDelegateHandle);
	FCoreDelegates::OnHandleSystemEnsure.Remove(EnsureDelegateHandle);
	FCoreDelegates::OnShutdownAfterError.Remove(ShutdownErrorHandle);

	FGenericCrashContext::SetEngineData(TEXT("NSAI.Loaded"), TEXT(""));
	FGenericCrashContext::SetEngineData(TEXT("NSAI.Version"), TEXT(""));
	FGenericCrashContext::SetEngineData(TEXT("NSAI.Status"), TEXT(""));
	FGenericCrashContext::SetEngineData(TEXT("NSAI.CurrentTool"), TEXT(""));

	bInitialized = false;
}

// ============================================
// Crash context (called from tool execution code)
// ============================================

void FNSAICrashReporter::SetCrashContext(const FString& Key, const FString& Value)
{
	{
		FScopeLock Lock(&ContextLock);
		CrashContextData.Add(Key, Value);
	}
	FGenericCrashContext::SetEngineData(*FString::Printf(TEXT("NSAI.%s"), *Key), Value);
}

void FNSAICrashReporter::ClearCrashContext(const FString& Key)
{
	{
		FScopeLock Lock(&ContextLock);
		CrashContextData.Remove(Key);
	}
	FGenericCrashContext::SetEngineData(*FString::Printf(TEXT("NSAI.%s"), *Key), TEXT(""));
}

// ============================================
// Crash delegate callbacks
// ============================================

void FNSAICrashReporter::OnCrash()
{
	// CRASH HANDLER — minimal work, no allocations if possible
	// A loaded plugin does not make an arbitrary editor crash ours. Only leave
	// a breadcrumb while a NeoStack operation has non-empty active context.
	if (HasActiveCrashContext())
	{
		WriteBreadcrumb();
	}
}

void FNSAICrashReporter::OnEnsure()
{
	// Ensures are non-fatal — safe to do normal operations
	if (HasActiveCrashContext())
	{
		FNeoTelemetry::Get().Capture(TEXT("ensure_fired"));
	}
}

void FNSAICrashReporter::OnShutdownAfterError()
{
	// Last chance before process dies — breadcrumb should already be written
}

bool FNSAICrashReporter::HasActiveCrashContext()
{
	FScopeLock Lock(&ContextLock);
	for (const TPair<FString, FString>& Pair : CrashContextData)
	{
		if (!Pair.Value.IsEmpty())
		{
			return true;
		}
	}
	return false;
}

// ============================================
// Breadcrumb (written during crash)
// ============================================

FString FNSAICrashReporter::GetBreadcrumbPath() const
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("AIK"), TEXT("crash_breadcrumb.json"));
}

void FNSAICrashReporter::WriteBreadcrumb()
{
	// CRASH HANDLER — keep this minimal and safe
	// Build a simple JSON string manually (no TSharedPtr allocation)
	FString Json = TEXT("{\n");
	Json += FString::Printf(TEXT("  \"timestamp\": \"%s\",\n"), *FDateTime::UtcNow().ToIso8601());

	{
		FScopeLock Lock(&ContextLock);
		for (const auto& Pair : CrashContextData)
		{
			// Escape quotes in values
			FString SafeValue = Pair.Value.Replace(TEXT("\""), TEXT("\\\""));
			Json += FString::Printf(TEXT("  \"%s\": \"%s\",\n"), *Pair.Key, *SafeValue);
		}
	}

	Json += TEXT("  \"aik_active\": true\n");
	Json += TEXT("}\n");

	// Direct file write — FFileHelper should be safe in crash handlers
	FString Path = GetBreadcrumbPath();
	FString Dir = FPaths::GetPath(Path);
	IFileManager::Get().MakeDirectory(*Dir, true);
	FFileHelper::SaveStringToFile(Json, *Path);
}

// ============================================
// Crash history persistence
// ============================================

FString FNSAICrashReporter::GetCrashHistoryPath() const
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("AIK"), TEXT("crash_history.json"));
}

TArray<FNSAICrashReporter::FCrashRecord> FNSAICrashReporter::LoadCrashHistory() const
{
	TArray<FCrashRecord> Records;
	FString JsonString;
	if (!FFileHelper::LoadFileToString(JsonString, *GetCrashHistoryPath()))
	{
		return Records;
	}

	TSharedPtr<FJsonValue> Parsed;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
	if (!FJsonSerializer::Deserialize(Reader, Parsed) || !Parsed.IsValid())
	{
		return Records;
	}

	const TArray<TSharedPtr<FJsonValue>>* ArrayPtr;
	if (!Parsed->TryGetArray(ArrayPtr)) return Records;

	for (const TSharedPtr<FJsonValue>& Item : *ArrayPtr)
	{
		const TSharedPtr<FJsonObject>* ObjPtr;
		if (!Item->TryGetObject(ObjPtr)) continue;
		const TSharedPtr<FJsonObject>& Obj = *ObjPtr;

		FCrashRecord R;
		R.CrashId = Obj->GetStringField(TEXT("crashId"));
		R.Timestamp = Obj->GetStringField(TEXT("timestamp"));
		R.ErrorMessage = Obj->GetStringField(TEXT("errorMessage"));
		R.CrashType = Obj->GetStringField(TEXT("crashType"));
		R.CallstackSummary = Obj->GetStringField(TEXT("callstackSummary"));
		R.bBasicReported = Obj->GetBoolField(TEXT("basicReported"));
		R.bFullLogSent = Obj->GetBoolField(TEXT("fullLogSent"));
		R.bFullLogDeclined = Obj->GetBoolField(TEXT("fullLogDeclined"));
		R.bManuallyReported = Obj->GetBoolField(TEXT("manuallyReported"));
		Records.Add(MoveTemp(R));
	}

	return Records;
}

namespace { TAtomic<uint64> CrashHistoryWriteGeneration{0}; }
uint64 FNSAICrashReporter::GetCrashHistoryWriteGeneration() { return CrashHistoryWriteGeneration.Load(); }
void FNSAICrashReporter::AdvanceCrashHistoryWriteGeneration() { check(IsInGameThread()); ++CrashHistoryWriteGeneration; }
TSharedPtr<const NeoStackCrashReports::FManualReportReceipt> FNSAICrashReporter::GetManualCrashReceipt(const FString& CrashId, const FString& HistoryIdentity) const
{
 check(IsInGameThread());
 return ManualReports ? ManualReports->FindReceipt(FPaths::ConvertRelativePathToFull(GetCrashHistoryPath()), CrashId, HistoryIdentity) : nullptr;
}
void FNSAICrashReporter::SaveCrashHistory(const TArray<FCrashRecord>& Records) const
{
 AdvanceCrashHistoryWriteGeneration();
 ON_SCOPE_EXIT { AdvanceCrashHistoryWriteGeneration(); };
	TArray<TSharedPtr<FJsonValue>> Array;
	for (const FCrashRecord& R : Records)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("crashId"), R.CrashId);
		Obj->SetStringField(TEXT("timestamp"), R.Timestamp);
		Obj->SetStringField(TEXT("errorMessage"), R.ErrorMessage);
		Obj->SetStringField(TEXT("crashType"), R.CrashType);
		Obj->SetStringField(TEXT("callstackSummary"), R.CallstackSummary);
		Obj->SetBoolField(TEXT("basicReported"), R.bBasicReported);
		Obj->SetBoolField(TEXT("fullLogSent"), R.bFullLogSent);
		Obj->SetBoolField(TEXT("fullLogDeclined"), R.bFullLogDeclined);
		Obj->SetBoolField(TEXT("manuallyReported"), R.bManuallyReported);
		Array.Add(MakeShared<FJsonValueObject>(Obj));
	}

	FString JsonString;
	TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&JsonString);

	FJsonSerializer::Serialize(Array, Writer);

	FString Path = GetCrashHistoryPath();
	FString Dir = FPaths::GetPath(Path);
	IFileManager::Get().MakeDirectory(*Dir, true);
	FFileHelper::SaveStringToFile(JsonString, *Path);
}

FNSAICrashHistoryRead FNSAICrashReporter::ReadCrashHistoryFile(const FString& Path, TFunctionRef<bool()> IsCancelled)
{
	FNSAICrashHistoryRead Result;
	auto Cancelled = [&]() { if (!IsCancelled()) return false; Result.State = ENSAICrashHistoryReadState::Cancelled; Result.Json.Reset(); return true; };
	if (Cancelled()) return Result;
	const FString AbsolutePath = FPaths::ConvertRelativePathToFull(Path);
	// Do not infer absence from FileExists(false): permission and sharing errors
	// must remain actionable. This source is the physical project Saved file.
#if PLATFORM_WINDOWS
	const DWORD Attributes = ::GetFileAttributesW(*AbsolutePath);
	if (Attributes == INVALID_FILE_ATTRIBUTES)
	{
		const DWORD Error = ::GetLastError();
		if (Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND) Result.State = ENSAICrashHistoryReadState::Missing;
		return Result;
	}
	if ((Attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return Result;
#else
	struct stat FileStat;
	if (::stat(TCHAR_TO_UTF8(*AbsolutePath), &FileStat) != 0)
	{
		if (errno == ENOENT) Result.State = ENSAICrashHistoryReadState::Missing;
		return Result;
	}
	if (!S_ISREG(FileStat.st_mode)) return Result;
#endif
	TUniquePtr<IFileHandle> Handle(IPlatformFile::GetPlatformPhysical().OpenRead(*AbsolutePath));
	if (!Handle || Cancelled()) return Result;
	const int64 Size = Handle->Size();
	if (Size < 0) return Result;
	if (Size > MaxHistoryReadBytes) { Result.State = ENSAICrashHistoryReadState::TooLarge; return Result; }
	if (Size == 0) { Result.State = ENSAICrashHistoryReadState::EmptyFile; return Result; }
	TArray<uint8> Bytes; Bytes.SetNumUninitialized(static_cast<int32>(Size));
	for (int64 Offset = 0; Offset < Size;)
	{
		if (Cancelled()) return Result;
		const int64 Count = FMath::Min<int64>(64 * 1024, Size - Offset);
		if (!Handle->Read(Bytes.GetData() + Offset, Count)) return Result;
		Offset += Count;
	}
	// Refuse a size change observed at the source path. IFileHandle::Size can
	// be cached; this extra metadata read is not a claim of atomic file contents.
	if (IPlatformFile::GetPlatformPhysical().FileSize(*AbsolutePath) != Size || Cancelled()) return Result;
	FFileHelper::BufferToString(Result.Json, Bytes.GetData(), Bytes.Num());
	Result.State = ENSAICrashHistoryReadState::Readable;
	return Result;
}

FString FNSAICrashReporter::GetCrashHistoryJson() const
{
	FString JsonString;
	if (FFileHelper::LoadFileToString(JsonString, *GetCrashHistoryPath()))
	{
		return JsonString;
	}
	return TEXT("[]");
}

// ============================================
// Crash detection on startup
// ============================================

void FNSAICrashReporter::DetectPreviousCrashes()
{
	// Check for breadcrumb first
	FString BreadcrumbPath = GetBreadcrumbPath();
	bool bBreadcrumbExists = FPaths::FileExists(BreadcrumbPath);

	// Scan crash directories — location differs by platform
	// Windows: <Project>/Saved/Crashes/
	// Mac: ~/Library/Application Support/Epic/UnrealEngine/<Version>/Saved/Crashes/
	TArray<FString> CrashDirs;
	CrashDirs.Add(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Crashes")));

#if PLATFORM_MAC
	// Mac stores crashes in ~/Library/Application Support/Epic/UnrealEngine/<Version>/Saved/Crashes/
	CrashDirs.Add(FPaths::Combine(FPaths::EngineUserDir(), TEXT("Saved"), TEXT("Crashes")));
#endif

	bool bAnyCrashDirExists = false;
	for (const FString& Dir : CrashDirs)
	{
		if (FPaths::DirectoryExists(Dir)) bAnyCrashDirExists = true;
	}
	if (!bAnyCrashDirExists && !bBreadcrumbExists)
	{
		return;
	}

	TArray<FCrashRecord> History = LoadCrashHistory();

	// Build set of known crash IDs
	TSet<FString> KnownCrashIds;
	for (const FCrashRecord& R : History)
	{
		KnownCrashIds.Add(R.CrashId);
	}

	// Find crash folders from all directories
	TArray<TPair<FString, FString>> CrashFoldersWithPaths; // FolderName -> FullPath
	for (const FString& CrashDir : CrashDirs)
	{
		if (!FPaths::DirectoryExists(CrashDir)) continue;
		TArray<FString> Folders;
		IFileManager::Get().FindFiles(Folders, *(CrashDir / TEXT("*")), false, true);
		for (const FString& F : Folders)
		{
			CrashFoldersWithPaths.Add(TPair<FString, FString>(F, CrashDir / F));
		}
	}

	// Collect new crashes that need prompting
	TArray<FPendingCrash> PendingPrompts;

	const UACPSettings* Settings = UACPSettings::Get();

	for (const TPair<FString, FString>& Entry : CrashFoldersWithPaths)
	{
		const FString& FolderName = Entry.Key;
		const FString& CrashFolderPath = Entry.Value;
		if (KnownCrashIds.Contains(FolderName)) continue;

		// Skip ensure reports — only prompt for actual crashes
		if (FolderName.StartsWith(TEXT("EnsureReport"))) continue;

		FString XmlPath = CrashFolderPath / TEXT("CrashContext.runtime-xml");
		if (!FPaths::FileExists(XmlPath)) continue;

		FString ErrorMessage, CrashType, Callstack;
		bool bAIKInCallstack = false;

		if (!ParseCrashContextXml(XmlPath, ErrorMessage, CrashType, Callstack, bAIKInCallstack))
		{
			continue;
		}

		// Only track crashes where the plugin is in the callstack OR a breadcrumb was written
		if (!bAIKInCallstack && !bBreadcrumbExists)
		{
			continue;
		}

		FCrashRecord Record;
		Record.CrashId = FolderName;
		Record.Timestamp = FDateTime::UtcNow().ToIso8601();
		Record.ErrorMessage = ErrorMessage.Left(500);
		Record.CrashType = CrashType;
		Record.CallstackSummary = Callstack.Left(1000);

		// Auto-send basic report if enabled
		if (Settings && Settings->bEnableAnalytics && Settings->bEnableCrashReporting)
		{
			SendBasicCrashReport(Record);
			Record.bBasicReported = true;
		}

		// Full logs always use the bounded native review/upload service.
		if (Settings && Settings->bEnableCrashReporting)
		{
			// Queue for batched prompt
			FPendingCrash Pending;
			Pending.Record = Record;
			Pending.FolderPath = CrashFolderPath;
			PendingPrompts.Add(MoveTemp(Pending));
			History.Add(Record);
		}
		else
		{
			History.Add(MoveTemp(Record));
		}
	}

	// Show ONE batched prompt for all pending crashes
	if (PendingPrompts.Num() > 0)
	{
		SaveCrashHistory(History);

		// Capture data for the lambda
		TArray<FPendingCrash> CapturedPending = MoveTemp(PendingPrompts);
		DetectionTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateLambda([this, CapturedPending](float) -> bool
			{
				DetectionTicker.Reset();
				if (bInitialized) ShowBatchCrashPrompt(CapturedPending);
				return false;
			}),
			1.0f);
	}

	// Trim history to max entries
	while (History.Num() > MaxCrashHistoryEntries)
	{
		History.RemoveAt(0);
	}

	SaveCrashHistory(History);

	// Clean up breadcrumb
	if (bBreadcrumbExists)
	{
		IFileManager::Get().Delete(*BreadcrumbPath);
	}
}

// ============================================
// XML parsing
// ============================================

bool FNSAICrashReporter::ParseCrashContextXml(const FString& XmlPath, FString& OutErrorMessage,
	FString& OutCrashType, FString& OutCallstack, bool& bOutAIKInCallstack)
{
	FString XmlContent;
	if (!FFileHelper::LoadFileToString(XmlContent, *XmlPath))
	{
		return false;
	}

	// Simple tag extraction (crash context XML is well-formed, no need for full parser)
	auto ExtractTag = [&XmlContent](const FString& TagName) -> FString
	{
		FString OpenTag = FString::Printf(TEXT("<%s>"), *TagName);
		FString CloseTag = FString::Printf(TEXT("</%s>"), *TagName);
		int32 Start = XmlContent.Find(OpenTag);
		if (Start == INDEX_NONE) return FString();
		Start += OpenTag.Len();
		int32 End = XmlContent.Find(CloseTag, ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
		if (End == INDEX_NONE) return FString();
		return XmlContent.Mid(Start, End - Start).TrimStartAndEnd();
	};

	OutErrorMessage = ExtractTag(TEXT("ErrorMessage"));
	OutCrashType = ExtractTag(TEXT("CrashType"));
	OutCallstack = ExtractTag(TEXT("PCallStack"));

	// Check if our module appears in the portable callstack
	bOutAIKInCallstack = OutCallstack.Contains(TEXT("NeoStackAI"));

	// NSAI.Loaded only means the plugin module was present. It must never turn
	// an unrelated editor crash into a NeoStack crash; active-operation
	// involvement is represented by the separately written breadcrumb.

	return !OutErrorMessage.IsEmpty() || !OutCrashType.IsEmpty();
}

// ============================================
// Crash artifact discovery
// ============================================
FString FNSAICrashReporter::FindCrashFolderForId(const FString& CrashId) const
{
	TArray<FString> CrashDirs;
	CrashDirs.Add(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Crashes")));
#if PLATFORM_MAC
	CrashDirs.Add(FPaths::Combine(FPaths::EngineUserDir(), TEXT("Saved"), TEXT("Crashes")));
#endif
	for (const FString& Dir : CrashDirs)
	{
		FString Candidate = Dir / CrashId;
		if (FPaths::DirectoryExists(Candidate))
		{
			return Candidate;
		}
	}
	return FString();
}

// ============================================
// Reporting
// ============================================

void FNSAICrashReporter::SendBasicCrashReport(const FCrashRecord& Record)
{
	TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
	Props->SetStringField(TEXT("crash_type"), Record.CrashType);
	Props->SetStringField(TEXT("crash_id"), Record.CrashId);
	Props->SetBoolField(TEXT("error_present"), !Record.ErrorMessage.IsEmpty());
	Props->SetBoolField(TEXT("callstack_present"), !Record.CallstackSummary.IsEmpty());

	FNeoTelemetry::Get().Capture(TEXT("engine_crash"), Props);

	UE_LOG(LogAIKCrash, Log, TEXT("Basic crash report sent for %s"), *Record.CrashId);
}

// ============================================
// Manual report from Web UI
// ============================================

TSharedRef<NeoStackCrashReports::FManualReportOperation> FNSAICrashReporter::PrepareManualCrash(
	const FString& CrashId, const FString& HistoryIdentity)
{
	check(IsInGameThread());
	const UACPSettings* Settings = UACPSettings::Get();
	if (!bInitialized || !ManualReports || !Settings || Settings->CrashReportUrl.IsEmpty())
		return NeoStackCrashReports::FManualReportOperation::Failed(TEXT("Crash report preparation is unavailable. Check the report service settings."));
	NeoStackCrashReports::FManualReportInputs Inputs;
	Inputs.CrashId = CrashId; Inputs.HistoryIdentity = HistoryIdentity;
	Inputs.HistoryPath = FPaths::ConvertRelativePathToFull(GetCrashHistoryPath());
	Inputs.RequestUrl = Settings->CrashReportUrl;
	const FString InstallId = FNeoTelemetry::Get().GetInstallId();
	if (!InstallId.IsEmpty()) Inputs.RequestUrl += (Inputs.RequestUrl.Contains(TEXT("?")) ? TEXT("&UserID=") : TEXT("?UserID=")) + FGenericPlatformHttp::UrlEncode(InstallId);
	Inputs.CrashRoots.Add(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Crashes")));
#if PLATFORM_MAC
	Inputs.CrashRoots.Add(FPaths::ConvertRelativePathToFull(FPaths::EngineUserDir() / TEXT("Saved/Crashes")));
#endif
	return ManualReports->Begin(MoveTemp(Inputs));
}

bool FNSAICrashReporter::ManuallyReportCrash(const FString& CrashId)
{
	// Compatibility entry point: navigation is not an upload receipt.
	NeoStackNativeChat::OpenStandaloneNativeSettings("Crashes");
	return false;
}

void FNSAICrashReporter::ShowBatchCrashPrompt(const TArray<FPendingCrash>& PendingCrashes)
{
	if (PendingCrashes.IsEmpty() || !FSlateApplication::IsInitialized()) return;
	FNotificationInfo Info(FText::FromString(TEXT("A previous Unreal crash was found. Review its diagnostics in NeoStack.")));
	Info.bFireAndForget = true;
	Info.ExpireDuration = 12.f;
	Info.ButtonDetails.Add(FNotificationButtonInfo(FText::FromString(TEXT("Review crash reports")), FText::FromString(TEXT("Choose a report and review its files before sending.")),
		FSimpleDelegate::CreateLambda([] { NeoStackNativeChat::OpenStandaloneNativeSettings("Crashes"); })));
	ReviewNotification = FSlateNotificationManager::Get().AddNotification(Info);
}
