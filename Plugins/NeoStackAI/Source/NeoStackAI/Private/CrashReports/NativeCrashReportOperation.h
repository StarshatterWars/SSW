// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Auth/AuthRequestOwner.h"
#include "NativeChat/NativeChatBackgroundJobs.h"

namespace NeoStackCrashReports
{
enum class EManualReportState : uint8 { Preparing, Pending, Sending, Sent, Failed, Cancelled };
struct FManualReportReceipt
{
	FGuid Id = FGuid::NewGuid();
	EManualReportState State = EManualReportState::Preparing;
	FString Message = TEXT("Preparing the crash report...");
	// Sent means HTTP 2xx acceptance, never confirmed downstream processing.
 int32 HttpStatus = 0;
 bool bReceiptRecorded = false;
 bool IsPending() const { return State == EManualReportState::Preparing || State == EManualReportState::Pending; }
 bool IsActive() const { return IsPending() || State == EManualReportState::Sending; }
};
struct FManualReportInputs
{
	// Captured on GT. No settings, telemetry singleton or widget is read by the worker.
	FString CrashId, HistoryPath, HistoryIdentity, RequestUrl;
	TArray<FString> CrashRoots;
};
struct FPreparedManualReport
{
	FManualReportInputs Inputs;
	TArray<uint8> Payload;
	FString Error;
	int32 UncompressedBytes = 0, FileCount = 0;
	bool bPrepared = false;
};
// Full diagnostic data must fit these limits. Oversized, unreadable, nested or
// linked input fails preparation; no file is silently omitted or truncated.
constexpr int32 MaxReportFiles = 64;
constexpr int64 MaxReportFileBytes = 64LL * 1024 * 1024;
FString CrashHistoryIdentity(const FString& Json);
FPreparedManualReport PrepareManualReport(FManualReportInputs Inputs, TFunctionRef<bool()> IsCancelled);

class FManualReportService;
// GT-owned operation; cancellation/destruction never joins the worker. Poll is
// called only by a live panel's active-work timer. No automatic send continuation
// exists, so closing a panel before admission cannot later start its upload.
class FManualReportOperation final
{
public:
	~FManualReportOperation();
	const FManualReportReceipt& GetReceipt() const { return *Receipt; }
	void Poll();
	void Cancel();
	static TSharedRef<FManualReportOperation> Failed(const FString& Message);
#if WITH_DEV_AUTOMATION_TESTS
 bool IsPreparationReadyForTest() const { return Future.IsValid() && Future.IsReady(); }
 bool IsValidationReadyForTest() const { return Validation.IsValid() && Validation.IsReady(); }
#endif
private:
	friend class FManualReportService;
	TSharedRef<FManualReportReceipt> Receipt = MakeShared<FManualReportReceipt>();
 TOptional<FPreparedManualReport> Prepared;
 struct FValidation { bool bUnchanged = false; uint64 Generation = 0; FString Error; TOptional<FManualReportReceipt> Accepted; };
 TFuture<TOptional<FValidation>> Validation;
	NeoStackNativeChat::FBackgroundJobScope Scope;
	TFuture<TOptional<FPreparedManualReport>> Future;
	TWeakPtr<FManualReportService> Service;
};

// Owned by FNSAICrashReporter. Native panels cancel first; reporter Shutdown
// cancels request callbacks and drains this dedicated preparation worker before
// module unload. A bounded OS read or one zlib call is not forcibly interrupted.
class FManualReportService final : public TSharedFromThis<FManualReportService>
{
public:
	~FManualReportService();
	bool Start();
	void Shutdown();
	TSharedRef<FManualReportOperation> Begin(FManualReportInputs Inputs);
 // Small GT cache only: no retained report buffers, credentials or response bodies.
 static constexpr int32 MaxReceipts = 32;
 TSharedPtr<const FManualReportReceipt> FindReceipt(const FString& HistoryPath, const FString& CrashId, const FString& HistoryIdentity) const;
#if WITH_DEV_AUTOMATION_TESTS
	// An owned fixture must supply its dispatch sink; this instance never falls
	// through to ProcessRequest when the sink is absent or returns false.
	using FPreparationGate = TFunction<void(const NeoStackNativeChat::FBackgroundJobCancellation&)>;
	bool StartForTest(NeoStackAuthAsync::FRequestOwner::FDispatch Dispatch, FPreparationGate Gate = {}, FPreparationGate ValidationGate = {}, TFunction<double()> Now = {});
 void ExpireDueForTest() { if (Requests) Requests->ExpireDue(); }
 int32 ReceiptCountForTest() const { return Receipts.Num(); }
 bool HasPersistenceForTest() const { return Persistence.IsSet(); }
 int32 OutstandingJobsForTest() const { return Jobs.GetOutstandingJobs(); }
#endif
private:
	friend class FManualReportOperation;
	void Admit(FPreparedManualReport Prepared, const TSharedRef<FManualReportReceipt>& Receipt, uint64 ValidatedGeneration);
 void Complete(const FGuid& Id, FHttpResponsePtr Response, bool bConnected);
 bool PollPersistence(float);
 struct FPersistence
 {
  FString HistoryPath, CrashId, HistoryIdentity;
  TSharedRef<FManualReportReceipt> Receipt;
 };
 TOptional<FPersistence> Persistence;
 TFuture<TOptional<bool>> PersistenceFuture;
 NeoStackNativeChat::FBackgroundJobScope PersistenceScope;
 FTSTicker::FDelegateHandle PersistenceTicker;
 struct FCachedReceipt
 {
  FString HistoryPath, CrashId, HistoryIdentity;
  TSharedRef<FManualReportReceipt> Receipt;
 };
 TArray<FCachedReceipt> Receipts;
	NeoStackNativeChat::FNativeChatBackgroundJobs Jobs;
	TSharedPtr<NeoStackAuthAsync::FRequestOwner> Requests;
	TWeakPtr<FManualReportOperation> Active;
	bool bRunning = false;
#if WITH_DEV_AUTOMATION_TESTS
	bool bFixture = false;
	NeoStackAuthAsync::FRequestOwner::FDispatch FixtureDispatch;
	FPreparationGate FixtureGate, FixtureValidationGate;
#endif
};
}
