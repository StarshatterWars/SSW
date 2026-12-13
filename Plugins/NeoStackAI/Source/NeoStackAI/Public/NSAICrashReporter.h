// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
namespace NeoStackCrashReports { class FManualReportOperation; class FManualReportService; struct FManualReportReceipt; }
class SNotificationItem;

enum class ENSAICrashHistoryReadState : uint8 { Readable, Missing, EmptyFile, Unreadable, TooLarge, Cancelled };
struct FNSAICrashHistoryRead
{
	ENSAICrashHistoryReadState State = ENSAICrashHistoryReadState::Unreadable;
	FString Json;
};

/**
 * Crash detection and reporting for NeoStackAI.
 *
 * Detects crashes caused by the plugin and reports them:
 * - Basic crash data (error, callstack summary) sent automatically if analytics are on
 * - Full logs prepared and sent only through the native review flow
 * - Crash history stored locally in crash_history.json for native viewing
 *
 * Flow:
 * 1. OnHandleSystemError: write breadcrumb file with plugin state
 * 2. On next launch: scan Saved/Crashes/, detect the plugin in the callstack
 * 3. Auto-send basic report if enabled
 * 4. Show a nonblocking link to native crash history
 * 5. User reviews files and explicitly sends from native settings
 */
class NEOSTACKAI_API FNSAICrashReporter
{
public:
	static FNSAICrashReporter& Get();

	/** Call from StartupModule after analytics init. Registers crash delegates and checks for previous crashes. */
	void Initialize();

	/** Call from ShutdownModule. Unregisters delegates. */
	void Shutdown();

	/** Get crash history as JSON string (for Web UI) */
	FString GetCrashHistoryJson() const;

	// Read-only, bounded local source. Call on an owned background worker. Missing
	// is reported only after an OS metadata lookup proves the path absent; a
	// denied/failed lookup or read is Unreadable, never an empty JSON array.
	static constexpr int32 MaxHistoryReadBytes = 4 * 1024 * 1024;
	FString GetCrashHistoryFilePath() const { return GetCrashHistoryPath(); }
	// Monotonic in-process writer admission; readers can revalidate on GT without disk I/O.
 static uint64 GetCrashHistoryWriteGeneration();
 TSharedPtr<const NeoStackCrashReports::FManualReportReceipt> GetManualCrashReceipt(const FString& CrashId, const FString& HistoryIdentity) const;
 static FNSAICrashHistoryRead ReadCrashHistoryFile(const FString& Path, TFunctionRef<bool()> IsCancelled);

	/** True means the HTTP service admitted the explicit request, not delivered it. */
	bool ManuallyReportCrash(const FString& CrashId);

	// Native explicit send: file collection/compression runs on a cancellable
	// worker. A live owner must Poll the returned operation to admit the upload.
	TSharedRef<NeoStackCrashReports::FManualReportOperation> PrepareManualCrash(
		const FString& CrashId, const FString& HistoryIdentity);

	/** Update plugin crash context (call before risky operations like Lua execution) */
	static void SetCrashContext(const FString& Key, const FString& Value);

	/** Clear plugin crash context key */
	static void ClearCrashContext(const FString& Key);

private:
	friend class FNativeCrashUploadGenerationTest;
	static void AdvanceCrashHistoryWriteGeneration();
	FNSAICrashReporter() = default;

	// --- Crash delegate callbacks ---
	void OnCrash();
	void OnEnsure();
	void OnShutdownAfterError();
	static bool HasActiveCrashContext();

	// --- Crash detection on startup ---
	void DetectPreviousCrashes();
	bool ParseCrashContextXml(const FString& XmlPath, FString& OutErrorMessage, FString& OutCrashType,
		FString& OutCallstack, bool& bOutAIKInCallstack);

	// --- Breadcrumb file ---
	void WriteBreadcrumb();
	FString GetBreadcrumbPath() const;

	// --- Crash history ---
	struct FCrashRecord
	{
		FString CrashId;           // UECC-GUID folder name
		FString Timestamp;         // ISO 8601
		FString ErrorMessage;      // Sanitized error
		FString CrashType;         // Crash, Assert, Ensure, etc.
		FString CallstackSummary;  // First few plugin frames
		bool bBasicReported = false;
		bool bFullLogSent = false;
		bool bFullLogDeclined = false;
		bool bManuallyReported = false;
	};

	FString GetCrashHistoryPath() const;
	TArray<FCrashRecord> LoadCrashHistory() const;
	void SaveCrashHistory(const TArray<FCrashRecord>& Records) const;

	// --- Reporting ---
	void SendBasicCrashReport(const FCrashRecord& Record);
	FString FindCrashFolderForId(const FString& CrashId) const;

	// --- Prompt ---
	struct FPendingCrash
	{
		FCrashRecord Record;
		FString FolderPath;
	};
	void ShowBatchCrashPrompt(const TArray<FPendingCrash>& PendingCrashes);

	// --- State ---
	bool bInitialized = false;
	FTSTicker::FDelegateHandle DetectionTicker;
	TWeakPtr<SNotificationItem> ReviewNotification;
	TSharedPtr<NeoStackCrashReports::FManualReportService> ManualReports;
	FDelegateHandle CrashDelegateHandle;
	FDelegateHandle EnsureDelegateHandle;
	FDelegateHandle ShutdownErrorHandle;

	/** Current plugin operation context — written into breadcrumb on crash */
	static TMap<FString, FString> CrashContextData;
	static FCriticalSection ContextLock;
};
