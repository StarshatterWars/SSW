// Copyright 2026 Betide Studio. All Rights Reserved.
#include "CrashReports/NativeCrashReportOperation.h"
#include "NSAICrashReporter.h"
#include "CrashReports/NativeCrashUploadReceipts.h"
#include "NativeChat/NativeChatMaintenanceSettings.h"
#include "HAL/PlatformFileManager.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/MemoryWriter.h"

namespace NeoStackCrashReports
{
namespace
{
bool IsTransportName(const FString& Name)
{
	if (Name.IsEmpty() || Name.Len() >= 260 || Name.EndsWith(TEXT(".")) || Name.EndsWith(TEXT(" "))) return false;
	for (TCHAR C : Name)
		if (C < 32 || C > 126 || FString(TEXT("/\\:<>\"|?*")).Contains(FString::Chr(C))) return false;
	return true;
}
bool IsUnchangedHistory(const FManualReportInputs& Inputs, TFunctionRef<bool()> Cancelled)
{
	const auto Read = FNSAICrashReporter::ReadCrashHistoryFile(Inputs.HistoryPath, Cancelled);
	return Read.State == ENSAICrashHistoryReadState::Readable
		&& CrashHistoryIdentity(Read.Json).Equals(Inputs.HistoryIdentity, ESearchCase::CaseSensitive);
}
void WriteHeader(FMemoryWriter& Writer, const FString& CrashId, int32 Size, int32 Count)
{
	// FCompressedHeader / existing FNSAICrashHeader wire layout. ANSI arrays
	// include their int32 length prefix, followed by exactly 260 bytes each.
	uint8 Magic[3] = {'C', 'R', '1'};
	Writer.Serialize(Magic, sizeof(Magic));
	CrashId.SerializeAsANSICharArray(Writer, 260);
	(CrashId + TEXT(".uecrash")).SerializeAsANSICharArray(Writer, 260);
	Writer << Size << Count;
}
}

FString CrashHistoryIdentity(const FString& Json)
{
	// Identity of the decoded local source, not an authentication/provenance hash.
	return FSHA1::HashBuffer(*Json, static_cast<uint64>(Json.Len()) * sizeof(TCHAR)).ToString();
}

FPreparedManualReport PrepareManualReport(FManualReportInputs Inputs, TFunctionRef<bool()> IsCancelled)
{
	FPreparedManualReport Result;
	Result.Inputs = MoveTemp(Inputs);
	const auto Fail = [&Result](const TCHAR* Error) { Result.Payload.Reset(); Result.Error = Error; };
	const auto Cancelled = [&] { if (!IsCancelled()) return false; Fail(TEXT("Report preparation cancelled.")); return true; };
	if (Cancelled()) return Result;
	const auto& Source = Result.Inputs;
	if (!IsTransportName(Source.CrashId) || !IsTransportName(Source.CrashId + TEXT(".uecrash"))
		|| Source.HistoryIdentity.IsEmpty() || Source.RequestUrl.IsEmpty() || FPaths::IsRelative(Source.HistoryPath)
		|| Source.CrashRoots.IsEmpty() || Source.CrashRoots.Num() > 2)
	{ Fail(TEXT("Report preparation is unavailable. Refresh the history and check the report service settings.")); return Result; }
	const auto Read = FNSAICrashReporter::ReadCrashHistoryFile(Source.HistoryPath, IsCancelled);
	if (Cancelled()) return Result;
	if (Read.State != ENSAICrashHistoryReadState::Readable
		|| !CrashHistoryIdentity(Read.Json).Equals(Source.HistoryIdentity, ESearchCase::CaseSensitive))
	{ Fail(TEXT("Crash history changed or could not be read. Refresh before sending this report.")); return Result; }
	TArray<NeoStackNativeChat::FMaintenanceCrash> Records;
	if (!NeoStackNativeChat::ParseMaintenanceCrashes(Read.Json, Records))
	{ Fail(TEXT("Crash history is invalid. Review the local history file before retrying.")); return Result; }
	const auto* Record = Records.FindByPredicate([&](const auto& Row) { return Row.Id.Equals(Source.CrashId, ESearchCase::CaseSensitive); });
	if (!Record || Record->bFullLogSent)
	{ Fail(TEXT("This crash is no longer available to send. Refresh the history.")); return Result; }
 // History remains read-only. Legacy fullLogSent denotes admission and has
 // several synchronous writers; an async upload must not overwrite that file.
 if (Cancelled()) return Result;

	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	FString Folder;
	for (const FString& Root : Source.CrashRoots)
	{
		if (FPaths::IsRelative(Root)) { Fail(TEXT("The crash folder path is invalid. Refresh to retry.")); return Result; }
		const FString Candidate = Root / Source.CrashId;
		if (!Files.DirectoryExists(*Candidate)) continue;
		if (Files.IsSymlink(*Candidate) != ESymlinkResult::NonSymlink)
		{ Fail(TEXT("The crash folder is linked or could not be checked. Use the original local crash folder.")); return Result; }
		Folder = Candidate; break;
	}
	if (Folder.IsEmpty()) { Fail(TEXT("The saved crash folder is missing or inaccessible. Check the local crash files before retrying.")); return Result; }
	struct FFile { FString Name, Path; int64 Size = 0; };
	TArray<FFile> Entries;
	int64 Total = 0;
	const bool bEnumerated = Files.IterateDirectory(*Folder, [&](const TCHAR* Path, bool bDirectory)
	{
		if (Cancelled()) return false;
		if (Entries.Num() >= MaxReportFiles)
		{ Fail(TEXT("The report exceeds the 64-file preparation limit. No files were omitted; contact support to share larger diagnostics.")); return false; }
		FFile File; File.Path = Path; File.Name = FPaths::GetCleanFilename(File.Path);
		if (bDirectory || !IsTransportName(File.Name) || Files.IsSymlink(Path) != ESymlinkResult::NonSymlink)
		{ Fail(TEXT("The crash folder contains a nested, linked or unsupported file. No files were omitted; review the original crash folder.")); return false; }
		File.Size = Files.FileSize(Path);
		if (File.Size < 0) { Fail(TEXT("A crash file could not be read. Check access to every file before retrying.")); return false; }
		if (File.Size > MaxReportFileBytes || Total > MaxReportFileBytes - File.Size)
		{ Fail(TEXT("The report exceeds the 64 MiB preparation limit. No files were truncated; contact support to share larger diagnostics.")); return false; }
		Total += File.Size; Entries.Add(MoveTemp(File)); return true;
	});
	if (!Result.Error.IsEmpty()) return Result;
	if (!bEnumerated || Entries.IsEmpty())
	{ Fail(TEXT("The crash folder is empty or could not be read. Check the local crash files before retrying.")); return Result; }
	Entries.Sort([](const FFile& A, const FFile& B) { return A.Name.Compare(B.Name, ESearchCase::CaseSensitive) < 0; });
	TArray<uint8> Bytes;
	// Header <= 540 bytes; each file's index, ANSI length/name and data length
	// add 272 bytes. Preallocation avoids growth copies during bounded collection.
	Bytes.Reserve(static_cast<int32>(Total) + 540 + Entries.Num() * 272);
	FMemoryWriter Writer(Bytes);
	WriteHeader(Writer, Source.CrashId, 0, Entries.Num());
	TArray<uint8> Chunk; Chunk.SetNumUninitialized(64 * 1024);
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		if (Cancelled()) return Result;
		const auto& Entry = Entries[Index];
		if (Files.IsSymlink(*Entry.Path) != ESymlinkResult::NonSymlink || Files.FileSize(*Entry.Path) != Entry.Size)
		{ Fail(TEXT("A crash file changed during preparation. Refresh before retrying.")); return Result; }
		TUniquePtr<IFileHandle> Handle(Files.OpenRead(*Entry.Path));
		if (!Handle || Handle->Size() != Entry.Size)
		{ Fail(TEXT("A crash file could not be opened. Check access before retrying.")); return Result; }
		int32 FileIndex = Index, FileBytes = static_cast<int32>(Entry.Size);
		Writer << FileIndex; Entry.Name.SerializeAsANSICharArray(Writer, 260); Writer << FileBytes;
		for (int64 Offset = 0; Offset < Entry.Size;)
		{
			if (Cancelled()) return Result;
			const int64 Count = FMath::Min<int64>(Chunk.Num(), Entry.Size - Offset);
			if (!Handle->Read(Chunk.GetData(), Count))
			{ Fail(TEXT("A crash file read failed. No partial report was prepared; check file access before retrying.")); return Result; }
			Writer.Serialize(Chunk.GetData(), Count); Offset += Count;
		}
		// Windows IFileHandle::Size can be cached; ask the physical source again.
		if (Files.FileSize(*Entry.Path) != Entry.Size)
		{ Fail(TEXT("A crash file changed during preparation. Refresh before retrying.")); return Result; }
	}
	int32 VerifiedEntries = 0;
	const bool bInventoryStillMatches = Files.IsSymlink(*Folder) == ESymlinkResult::NonSymlink
		&& Files.IterateDirectory(*Folder, [&](const TCHAR* Path, bool bDirectory)
		{
			if (Cancelled() || bDirectory || ++VerifiedEntries > Entries.Num() || Files.IsSymlink(Path) != ESymlinkResult::NonSymlink) return false;
			const FString Name = FPaths::GetCleanFilename(Path);
			const auto* Entry = Entries.FindByPredicate([&](const FFile& File) { return File.Name.Equals(Name, ESearchCase::CaseSensitive); });
			return Entry && Files.FileSize(Path) == Entry->Size;
		});
	if (!bInventoryStillMatches || VerifiedEntries != Entries.Num())
	{ Fail(TEXT("The crash folder changed during preparation. Refresh before retrying.")); return Result; }
	if (Cancelled()) return Result;
	Result.UncompressedBytes = Bytes.Num(); Result.FileCount = Entries.Num();
	Writer.Seek(0); WriteHeader(Writer, Source.CrashId, Result.UncompressedBytes, Result.FileCount);
	int32 CompressedBytes = FCompression::CompressMemoryBound(NAME_Zlib, Bytes.Num());
	if (Writer.IsError() || CompressedBytes <= 0)
	{ Fail(TEXT("The crash report could not be assembled. Refresh to retry.")); return Result; }
	Result.Payload.SetNumUninitialized(CompressedBytes);
	// One bounded compressor call cannot be preempted; check cancellation both
	// sides and let module shutdown join it before unloading this code.
	if (!FCompression::CompressMemory(NAME_Zlib, Result.Payload.GetData(), CompressedBytes, Bytes.GetData(), Bytes.Num()))
	{ Fail(TEXT("The crash report could not be compressed. Refresh to retry.")); return Result; }
	if (Cancelled()) return Result;
	Result.Payload.SetNum(CompressedBytes);
	Result.bPrepared = true;
	return Result;
}


FManualReportOperation::~FManualReportOperation() { Cancel(); }
TSharedRef<FManualReportOperation> FManualReportOperation::Failed(const FString& Message)
{
 auto Result = MakeShared<FManualReportOperation>();
 Result->Receipt->State = EManualReportState::Failed; Result->Receipt->Message = Message; return Result;
}
void FManualReportOperation::Cancel()
{
 check(IsInGameThread());
 if (!Receipt->IsPending()) return;
 Scope.Cancel(); Future = {}; Validation = {}; Prepared.Reset(); Receipt->State = EManualReportState::Cancelled;
 Receipt->Message = TEXT("Report preparation cancelled. No upload was requested.");
}
void FManualReportOperation::Poll()
{
 check(IsInGameThread());
 if (!Receipt->IsPending()) return;
 const auto Owner = Service.Pin();
 if (!Owner || !Owner->bRunning) { Cancel(); return; }
 if (Receipt->State == EManualReportState::Preparing)
 {
  if (!Future.IsValid() || !Future.IsReady()) return;
  Prepared = Future.Consume();
  if (!Prepared.IsSet() || !Prepared->bPrepared)
  {
   Receipt->State = EManualReportState::Failed;
   Receipt->Message = Prepared.IsSet() ? MoveTemp(Prepared->Error) : TEXT("Report preparation could not finish. Refresh to retry.");
   Prepared.Reset(); return;
  }
  Receipt->State = EManualReportState::Pending;
  Receipt->Message = TEXT("Pending: checking the current crash record before sending...");
 }
 if (!Validation.IsValid())
 {
  // Promise readiness precedes callable destruction. Keep the one-job budget
  // charged until the worker has actually released the previous report body.
  if (Owner->Jobs.GetOutstandingJobs() != 0) return;
  auto Inputs = Prepared->Inputs; Inputs.RequestUrl.Reset(); Inputs.CrashRoots.Reset();
#if WITH_DEV_AUTOMATION_TESTS
  auto Gate = Owner->FixtureValidationGate;
#else
  TFunction<void(const NeoStackNativeChat::FBackgroundJobCancellation&)> Gate;
#endif
  Validation = Owner->Jobs.Submit<FValidation>(Scope, [Inputs = MoveTemp(Inputs), Gate = MoveTemp(Gate)](const auto& Cancel) mutable
  {
   if (Gate) Gate(Cancel);
   FValidation Result; Result.Generation = FNSAICrashReporter::GetCrashHistoryWriteGeneration();
   Result.bUnchanged = (Result.Generation & 1) == 0 && !Cancel.IsCancelled() && IsUnchangedHistory(Inputs, [&] { return Cancel.IsCancelled(); })
    && Result.Generation == FNSAICrashReporter::GetCrashHistoryWriteGeneration();
   if (Result.bUnchanged)
   {
    const auto Stored = ReadUploadReceipts(Inputs.HistoryPath, [&] { return Cancel.IsCancelled(); });
    if (!Stored.bWritable) { Result.bUnchanged = false; Result.Error = TEXT("Upload history could not be read. Check the local .uploads.json file before retrying; no report was sent."); }
    else
    {
     int32 CurrentCount = 0;
     for (const auto& Entry : Stored.Records) if (Entry.HistoryIdentity.Equals(Inputs.HistoryIdentity, ESearchCase::CaseSensitive))
     {
      ++CurrentCount;
      if (Entry.CrashId.Equals(Inputs.CrashId, ESearchCase::CaseSensitive)) Result.Accepted = Entry.Receipt;
     }
     if (!Result.Accepted.IsSet() && CurrentCount >= FManualReportService::MaxReceipts)
     { Result.bUnchanged = false; Result.Error = TEXT("The current history already has 32 accepted upload receipts. No additional report was sent."); }
    }
   }
   return Result;
  });
  return;
 }
 if (!Validation.IsReady()) return;
 const auto Checked = Validation.Consume();
 if (!Checked.IsSet() || !Checked->bUnchanged || Checked->Generation != FNSAICrashReporter::GetCrashHistoryWriteGeneration())
 {
  Receipt->State = EManualReportState::Failed;
  Receipt->Message = Checked.IsSet() && !Checked->Error.IsEmpty() ? Checked->Error : TEXT("Crash history changed or could not be read. Refresh before sending this report.");
  Prepared.Reset(); return;
 }
 if (Checked->Accepted.IsSet())
 { *Receipt = Checked->Accepted.GetValue(); Prepared.Reset(); return; }
 auto Report = MoveTemp(Prepared.GetValue()); Prepared.Reset();
 Owner->Admit(MoveTemp(Report), Receipt, Checked->Generation);
}

FManualReportService::~FManualReportService() { Shutdown(); }
bool FManualReportService::Start()
{
 check(IsInGameThread());
 if (bRunning) return true;
 bRunning = Jobs.Start(1, 1);
 if (bRunning) PersistenceScope.Reset();
 if (bRunning && !Requests) Requests = MakeShared<NeoStackAuthAsync::FRequestOwner>();
 return bRunning;
}
#if WITH_DEV_AUTOMATION_TESTS
bool FManualReportService::StartForTest(NeoStackAuthAsync::FRequestOwner::FDispatch Dispatch, FPreparationGate Gate,
 FPreparationGate ValidationGate, TFunction<double()> Now)
{
 check(IsInGameThread());
 if (bRunning || !Dispatch) return false;
 bFixture = true; FixtureDispatch = MoveTemp(Dispatch); FixtureGate = MoveTemp(Gate); FixtureValidationGate = MoveTemp(ValidationGate);
 Requests = MakeShared<NeoStackAuthAsync::FRequestOwner>(MoveTemp(Now)); return Start();
}
#endif
void FManualReportService::Shutdown()
{
 check(IsInGameThread());
 bRunning = false;
 if (PersistenceTicker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(PersistenceTicker);
 PersistenceTicker.Reset(); PersistenceScope.Cancel();
 if (auto Pending = Active.Pin()) Pending->Cancel();
 Active.Reset();
 if (Requests) { Requests->Shutdown(); Requests.Reset(); }
 for (const auto& Entry : Receipts) if (Entry.Receipt->State == EManualReportState::Sending)
 {
  Entry.Receipt->State = EManualReportState::Failed;
  Entry.Receipt->Message = TEXT("The editor stopped before upload acceptance was confirmed. Check the report service before retrying.");
 }
 Jobs.Shutdown(); PersistenceFuture = {}; Persistence.Reset(); Receipts.Reset();
#if WITH_DEV_AUTOMATION_TESTS
 FixtureDispatch = {}; FixtureGate = {}; FixtureValidationGate = {};
#endif
}
TSharedPtr<const FManualReportReceipt> FManualReportService::FindReceipt(const FString& HistoryPath, const FString& CrashId, const FString& HistoryIdentity) const
{
 check(IsInGameThread());
 for (const auto& Entry : Receipts)
  if (Entry.HistoryPath.Equals(HistoryPath, ESearchCase::CaseSensitive) && Entry.CrashId.Equals(CrashId, ESearchCase::CaseSensitive)
   && Entry.HistoryIdentity.Equals(HistoryIdentity, ESearchCase::CaseSensitive)) return Entry.Receipt;
 return {};
}
TSharedRef<FManualReportOperation> FManualReportService::Begin(FManualReportInputs Inputs)
{
 check(IsInGameThread());
 if (!IsTransportName(Inputs.CrashId) || Inputs.HistoryIdentity.Len() != 40 || Inputs.HistoryPath.Len() > 4096 || FPaths::IsRelative(Inputs.HistoryPath))
  return FManualReportOperation::Failed(TEXT("The crash source identity is invalid. Refresh the history before sending."));
 const auto Current = Active.Pin();
 if (!bRunning || !Requests)
  return FManualReportOperation::Failed(TEXT("Crash report preparation is unavailable. Reopen the panel to retry."));
 if ((Current && Current->GetReceipt().IsPending()) || Persistence.IsSet() || Jobs.GetOutstandingJobs() != 0 || Requests->Num() != 0)
  return FManualReportOperation::Failed(TEXT("Another crash report is being prepared or sent. Wait for it to finish, then retry."));
 if (const auto Prior = FindReceipt(Inputs.HistoryPath, Inputs.CrashId, Inputs.HistoryIdentity); Prior && Prior->State == EManualReportState::Sent)
  return FManualReportOperation::Failed(TEXT("This report has already been sent to the report service."));
 Receipts.RemoveAll([&](const FCachedReceipt& Entry) { return Entry.HistoryPath.Equals(Inputs.HistoryPath, ESearchCase::CaseSensitive)
  && Entry.CrashId.Equals(Inputs.CrashId, ESearchCase::CaseSensitive); });
 if (Receipts.Num() == MaxReceipts)
 {
  // Never evict known acceptance for this exact current source: an unrecorded
  // local receipt must still prevent duplicate uploads in the running editor.
  const int32 Retire = Receipts.IndexOfByPredicate([&](const auto& Entry) { return Entry.Receipt->State != EManualReportState::Sent
   || !Entry.HistoryPath.Equals(Inputs.HistoryPath, ESearchCase::CaseSensitive) || !Entry.HistoryIdentity.Equals(Inputs.HistoryIdentity, ESearchCase::CaseSensitive); });
  if (Retire == INDEX_NONE) return FManualReportOperation::Failed(TEXT("The current history already has 32 accepted upload receipts. No additional report was sent."));
  Receipts.RemoveAt(Retire, 1, EAllowShrinking::No);
 }
 auto Operation = MakeShared<FManualReportOperation>();
 Operation->Service = AsShared(); Active = Operation;
 Receipts.Add({Inputs.HistoryPath, Inputs.CrashId, Inputs.HistoryIdentity, Operation->Receipt});
#if WITH_DEV_AUTOMATION_TESTS
 auto Gate = FixtureGate;
#else
 TFunction<void(const NeoStackNativeChat::FBackgroundJobCancellation&)> Gate;
#endif
 Operation->Future = Jobs.Submit<FPreparedManualReport>(Operation->Scope,
  [Inputs = MoveTemp(Inputs), Gate = MoveTemp(Gate)](const NeoStackNativeChat::FBackgroundJobCancellation& Cancellation) mutable
  {
   if (Gate) Gate(Cancellation);
   return PrepareManualReport(MoveTemp(Inputs), [&] { return Cancellation.IsCancelled(); });
  });
 return Operation;
}
void FManualReportService::Admit(FPreparedManualReport Prepared, const TSharedRef<FManualReportReceipt>& Receipt, uint64 ValidatedGeneration)
{
 check(IsInGameThread());
 if (!bRunning || !Requests || Requests->Num() != 0 || !Receipt->IsPending()
  || (ValidatedGeneration & 1) != 0 || ValidatedGeneration != FNSAICrashReporter::GetCrashHistoryWriteGeneration())
 { Receipt->State = EManualReportState::Failed; Receipt->Message = TEXT("Crash history changed or the service is unavailable. Refresh before sending this report."); return; }
 const auto Request = FHttpModule::Get().CreateRequest();
 Request->SetURL(Prepared.Inputs.RequestUrl); Request->SetVerb(TEXT("POST"));
 Request->SetHeader(TEXT("Content-Type"), TEXT("application/octet-stream")); Request->SetContent(MoveTemp(Prepared.Payload));
 NeoStackAuthAsync::FRequestOwner::FDispatch Dispatch;
#if WITH_DEV_AUTOMATION_TESTS
 if (bFixture) Dispatch = FixtureDispatch ? FixtureDispatch : NeoStackAuthAsync::FRequestOwner::FDispatch([](const FHttpRequestRef&) { return false; });
#endif
 Receipt->State = EManualReportState::Sending; Receipt->Message = TEXT("Sending the crash report...");
 const auto RequestOwner = Requests; const auto KeepAlive = AsShared(); const FGuid Id = Receipt->Id;
 const TWeakPtr<FManualReportService> Weak = KeepAlive;
 const bool Started = RequestOwner->Send(Request, [Weak, Id](FHttpRequestPtr, FHttpResponsePtr Response, bool Connected)
 { if (const auto Self = Weak.Pin()) Self->Complete(Id, MoveTemp(Response), Connected); }, MoveTemp(Dispatch));
 // Real UE HTTP may complete inline and then return false. Completion owns the
 // terminal result; never overwrite it with the dispatch return value.
 if (!Started && Receipt->State == EManualReportState::Sending)
 { Receipt->State = EManualReportState::Failed; Receipt->Message = TEXT("The report request could not start. Retry when the report service is available."); }
}
void FManualReportService::Complete(const FGuid& Id, FHttpResponsePtr Response, bool bConnected)
{
 check(IsInGameThread());
 if (!bRunning) return;
 const auto* Entry = Receipts.FindByPredicate([&](const FCachedReceipt& Item) { return Item.Receipt->Id == Id; });
 if (!Entry || Entry->Receipt->State != EManualReportState::Sending) return;
 const auto Receipt = Entry->Receipt;
 const int32 Code = bConnected && Response ? Response->GetResponseCode() : 0;
 Receipt->HttpStatus = Code; Receipt->State = EManualReportState::Failed;
 // Do not retain/log body, headers, endpoint, install ID or diagnostic paths.
 if (Code >= 200 && Code <= 299)
 {
  Receipt->State = EManualReportState::Sent; Receipt->Message = TEXT("Sent to the report service.");
  Persistence.Emplace(FPersistence{Entry->HistoryPath, Entry->CrashId, Entry->HistoryIdentity, Receipt});
  const TWeakPtr<FManualReportService> Weak = AsShared();
  if (!PersistenceTicker.IsValid()) PersistenceTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak](float Delta)
  { const auto Self = Weak.Pin(); return Self && Self->PollPersistence(Delta); }), .03f);
 }
 else if (Code == 0)
  Receipt->Message = TEXT("Upload acceptance could not be confirmed. Check the connection or report service before retrying; it may already have received the report.");
 else if (Code == 401 || Code == 403)
  Receipt->Message = TEXT("The report service refused access. Check its configuration before retrying.");
 else if (Code == 413)
  Receipt->Message = TEXT("The report service rejected this report as too large. Contact support for another way to share it.");
 else if (Code == 429)
  Receipt->Message = TEXT("The report service is limiting requests. Wait before retrying.");
 else if (Code >= 500 && Code <= 599)
  Receipt->Message = TEXT("The report service could not accept the upload. Retry when the service is available.");
 else Receipt->Message = TEXT("The report service did not accept the upload. Check its configuration before retrying.");
}
bool FManualReportService::PollPersistence(float)
{
 check(IsInGameThread());
 const auto KeepAlive = AsShared();
 if (!bRunning || !Persistence.IsSet()) return false;
 if (!PersistenceFuture.IsValid())
 {
  if (Jobs.GetOutstandingJobs() != 0) return true;
  const auto Item = Persistence.GetValue(); const FManualReportReceipt Receipt = *Item.Receipt;
  PersistenceFuture = Jobs.Submit<bool>(PersistenceScope, [Path = Item.HistoryPath, CrashId = Item.CrashId, Identity = Item.HistoryIdentity, Receipt](const auto& Cancel)
  { return SaveUploadReceipt(Path, CrashId, Identity, Receipt, [&] { return Cancel.IsCancelled(); }); });
  return true;
 }
 if (!PersistenceFuture.IsReady()) return true;
 const auto Saved = PersistenceFuture.Consume();
 const auto Receipt = Persistence->Receipt;
 Receipt->bReceiptRecorded = Saved.IsSet() && Saved.GetValue();
 if (!Receipt->bReceiptRecorded)
  Receipt->Message += TEXT(" Its local receipt could not be saved; this acceptance is retained for the current editor session.");
 Persistence.Reset();
 if (PersistenceTicker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(PersistenceTicker);
 PersistenceTicker.Reset(); return false;
}

}
