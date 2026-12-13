// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "NativeChat/NativeChatStudioFiles.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "Containers/Ticker.h"

namespace NeoStackNativeChat
{
struct FNativeStudioField
{
	FString Name, Type, Description, DefaultValue;
	bool bRequired = false, bMultiline = false, bHasDefault = false;
	TOptional<double> Minimum, Maximum;
	TArray<TSharedPtr<FString>> Options;
};
struct FNativeStudioModel
{
	FString Id, Name, Kind, Description;
	bool bCanCancel = false;
	TArray<FNativeStudioField> Fields;
};
struct FNativeStudioJob
{
	FString Id, Model, Status, Stage, Error, LatestLog, Created, Updated, Fingerprint;
	TOptional<float> Progress;
	TOptional<int32> QueuePosition;
	TArray<FString> Results;
	FString ResultText;
	bool bResultTextTruncated = false;
	bool IsActive() const { return Status == TEXT("submitting") || Status == TEXT("queued") || Status == TEXT("running"); }
};
using FNativeStudioDraft = TMap<FString, FString>;
// Bounds protect the editor from oversized catalog/results. These parse only supplied bytes.
bool ParseNativeStudioModels(const FString& Json, TArray<TSharedPtr<FNativeStudioModel>>& Out, FText& Error);
bool ParseNativeStudioJobs(const FString& Json, TArray<TSharedPtr<FNativeStudioJob>>& Out, FText& Error);
bool ParseNativeStudioJob(const FString& Json, FNativeStudioJob& Out, FText& Error);
bool BuildNativeStudioInput(const FNativeStudioModel& Model, const FNativeStudioDraft& Draft, TSharedPtr<FJsonObject>& Out, FText& Error);
bool IsNativeStudioResultUrl(const FString& Url);

// Same asynchronous contract for production and fixtures. All calls/completions are on GT.
class INativeStudioService
{
public:
	using FDone = TFunction<void(bool, const FString&, const FString&)>;
	virtual ~INativeStudioService() = default;
	virtual void Models(FDone Done) = 0;
	virtual void Jobs(FDone Done) = 0;
	virtual void Submit(const FString& Model, const TSharedRef<FJsonObject>& Input, FDone Done) = 0;
	virtual void SubmitPrepared(TArray<uint8>&& Utf8, FDone Done) { Done(false, FString(), TEXT("This Studio service does not accept prepared uploads.")); }
	virtual void Read(const FString& Job, FDone Done) = 0;
	virtual void Cancel(const FString& Job, FDone Done) = 0;
};
TSharedRef<INativeStudioService> MakeNativeStudioService();

class FNativeStudioState : public TSharedFromThis<FNativeStudioState>
{
public:
	explicit FNativeStudioState(TSharedRef<INativeStudioService> InService) : Service(InService) {}
	~FNativeStudioState();
	void SetActive(bool bValue);
	void SetAccountScope(const FString& Scope);
	void Refresh();
	void Poll();
	void Shutdown();
	void SelectModel(const FString& Id);
	void SetValue(const FString& Field, const FString& Value);
	FString Value(const FNativeStudioField& Field) const;
	bool Submit();
	FNativeStudioFileTarget CaptureFileTarget(const FString& Field) const;
	bool IsFileTargetCurrent(const FNativeStudioFileTarget& Target) const;
	void SetFileReadPending(const FNativeStudioFileTarget& Target, bool bPending);
	bool IsReadingLocalFile() const { return PendingFileRead.IsSet(); }
	bool SetLocalFile(const FNativeStudioFileTarget& Target, TSharedPtr<const FNativeStudioLocalFile, ESPMode::ThreadSafe> File);
	void RemoveLocalFile(const FString& Field);
	TSharedPtr<const FNativeStudioLocalFile, ESPMode::ThreadSafe> LocalFile(const FString& Field) const;
	bool Cancel(const FString& JobId);
	bool CanCancel(const FNativeStudioJob& Job) const;
	bool HasResult(const FString& JobId, const FString& Url) const;
	bool HasTextResult(const FString& JobId, const FString& Text) const;
	bool NeedsPolling() const;
	bool IsActive() const { return bActive && !bStopped; }
	bool IsLoading() const { return bModelsLoading || bJobsLoading; }
	bool IsSubmitting() const { return bSubmitting; }
	TSharedPtr<FNativeStudioModel> SelectedModel() const;
	const TArray<TSharedPtr<FNativeStudioModel>>& GetModels() const { return Models; }
	const TArray<TSharedPtr<FNativeStudioJob>>& GetJobs() const { return Jobs; }
	const FText& GetError() const { return Error; }
	const FText& GetNotice() const { return Notice; }
	uint64 GetModelRevision() const { return ModelRevision; }
	uint64 GetJobRevision() const { return JobRevision; }
	uint64 GetDraftRevision() const { return DraftRevision; }
	// A rebuilt form must not reactivate controls retained by an old Slate event.
	uint64 GetFileFormRevision() const { return FileFormRevision; }
	void InvalidateFileControls() { ++FileFormRevision; }
	FSimpleMulticastDelegate OnChanged;
private:
	void Changed();
	void Upsert(FNativeStudioJob&& Job);
	void FinishSubmission(uint64 Scope, const FString& Model, uint64 Draft, bool bOk, const FString& Json, const FString& Why);
	void StartUpload(const FString& Model, const TSharedRef<FJsonObject>& Input, uint64 Scope, uint64 Draft);
	void StopUpload();
	void RevalidateLocalFiles();
	bool PollUpload(float);
	bool Accept(uint64 Scope) const { return !bStopped && Scope == ScopeGeneration; }
	TSharedRef<INativeStudioService> Service;
	TArray<TSharedPtr<FNativeStudioModel>> Models;
	TArray<TSharedPtr<FNativeStudioJob>> Jobs;
	TMap<FString, FNativeStudioDraft> Drafts;
	FNativeStudioFiles LocalFiles; // Current model only; total retained bytes <=12 MiB.
	uint64 FileGeneration = 0, FileFormRevision = 0;
	TOptional<FNativeStudioFileTarget> PendingFileRead;
	FBackgroundJobScope UploadScope;
	TFuture<TOptional<FNativeStudioPreparedUpload>> UploadFuture;
	FTSTicker::FDelegateHandle UploadTicker;
	FString UploadModel;
	uint64 UploadAccount = 0, UploadDraft = 0, UploadFiles = 0;
	double UploadDeadline = 0;
	bool bPreparingUpload = false;
	TMap<FString, int32> Failures;
	TMap<FString, uint64> Reads;
	TSet<FString> Cancelling;
	FString Selection, AccountScope;
	FText Error, Notice;
	uint64 ScopeGeneration = 0, ReadGeneration = 0, Operation = 0;
	uint64 ModelRevision = 0, JobRevision = 0, MutationRevision = 0, DraftRevision = 0;
	bool bActive = false, bStopped = false, bModelsLoading = false, bJobsLoading = false, bSubmitting = false;
};
}
