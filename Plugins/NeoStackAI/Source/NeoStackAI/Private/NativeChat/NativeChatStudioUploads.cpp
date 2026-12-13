// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatStudioModel.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatStudioUploads"

namespace NeoStackNativeChat
{
void FNativeStudioState::RevalidateLocalFiles()
{
	InvalidateFileControls();
	++FileGeneration; PendingFileRead.Reset();
	for (auto It = LocalFiles.CreateIterator(); It; ++It)
	{
		const auto Target = CaptureFileTarget(It.Key());
		if (Target.Kind == ENativeStudioFileKind::None || !It.Value() || It.Value()->Kind != Target.Kind) It.RemoveCurrent();
	}
}
FNativeStudioFileTarget FNativeStudioState::CaptureFileTarget(const FString& Field) const
{
	FNativeStudioFileTarget Target;
	const auto Model = SelectedModel(); if (!Model) return Target;
	const auto Found = Model->Fields.FindByPredicate([&](const auto& Item) { return Item.Name == Field; });
	if (!Found) return Target;
	Target.Kind = NativeStudioFileKind(Model->Id, Field, Found->Type);
	Target.Model = Model->Id; Target.Field = Field; Target.Scope = ScopeGeneration; Target.Generation = FileGeneration;
	return Target;
}
bool FNativeStudioState::IsFileTargetCurrent(const FNativeStudioFileTarget& Target) const
{
	if (!IsActive() || bSubmitting || Target.Kind == ENativeStudioFileKind::None || Target.Scope != ScopeGeneration || Target.Generation != FileGeneration) return false;
	const auto Current = CaptureFileTarget(Target.Field);
	return Current.Model == Target.Model && Current.Kind == Target.Kind;
}
void FNativeStudioState::SetFileReadPending(const FNativeStudioFileTarget& Target, bool bPending)
{
	check(IsInGameThread());
	if (bPending) { if (!IsFileTargetCurrent(Target)) return; PendingFileRead = Target; }
	else
	{
		if (!PendingFileRead.IsSet() || PendingFileRead->Scope != Target.Scope || PendingFileRead->Generation != Target.Generation || PendingFileRead->Model != Target.Model || PendingFileRead->Field != Target.Field) return;
		PendingFileRead.Reset();
	}
	Changed();
}
TSharedPtr<const FNativeStudioLocalFile, ESPMode::ThreadSafe> FNativeStudioState::LocalFile(const FString& Field) const
{
	return LocalFiles.FindRef(Field);
}
bool FNativeStudioState::SetLocalFile(const FNativeStudioFileTarget& Target, TSharedPtr<const FNativeStudioLocalFile, ESPMode::ThreadSafe> File)
{
	check(IsInGameThread());
	if (!IsFileTargetCurrent(Target) || !File || File->Kind != Target.Kind || File->Bytes.IsEmpty()) return false;
	const bool ValidMime = Target.Kind == ENativeStudioFileKind::Image ? File->Mime == TEXT("image/png") || File->Mime == TEXT("image/jpeg") : File->Mime == TEXT("audio/wav") || File->Mime == TEXT("audio/mpeg");
	if (!ValidMime) return false;
	int64 Total = File->Bytes.Num();
	for (const auto& Existing : LocalFiles) if (Existing.Key != Target.Field && Existing.Value) Total += Existing.Value->Bytes.Num();
	if (Total > NativeStudioMaxFileBytes) { Error = LOCTEXT("LocalFilesInOneStudioDraftMustTotalAtMost12Mib90bcd6", "Local files in one Studio draft must total at most 12 MiB."); Changed(); return false; }
	LocalFiles.Add(Target.Field, MoveTemp(File)); PendingFileRead.Reset();
	Drafts.FindOrAdd(Selection).Remove(Target.Field); ++FileGeneration; ++DraftRevision;
	Error = FText(); Changed(); return true;
}
void FNativeStudioState::RemoveLocalFile(const FString& Field)
{
	check(IsInGameThread()); if (!IsActive() || bSubmitting) return;
	if (LocalFiles.Remove(Field)) { PendingFileRead.Reset(); ++FileGeneration; ++DraftRevision; Changed(); }
}
void FNativeStudioState::StopUpload()
{
	UploadScope.Cancel(); UploadFuture = {};
	if (UploadTicker.IsValid()) { FTSTicker::RemoveTicker(UploadTicker); UploadTicker.Reset(); }
	if (bPreparingUpload)
	{
		bPreparingUpload = false; bSubmitting = false;
		Notice = LOCTEXT("StudioStatus0", "Upload preparation cancelled. Review the current input before choosing Generate again.");
	}
}
void FNativeStudioState::StartUpload(const FString& Model, const TSharedRef<FJsonObject>& Input, uint64 Scope, uint64 Draft)
{
	if (!IsActive()) { bSubmitting = false; Notice = LOCTEXT("StudioStatus1", "Upload preparation cancelled before dispatch."); Changed(); return; }
	UploadScope.Reset(); bPreparingUpload = true;
	UploadAccount = Scope; UploadDraft = Draft; UploadModel = Model; UploadFiles = FileGeneration;
	UploadDeadline = FPlatformTime::Seconds() + 15;
	UploadFuture = GetBackgroundJobs().Submit<FNativeStudioPreparedUpload>(UploadScope,
		[Model, Input, Files = LocalFiles](const FBackgroundJobCancellation& Cancellation)
		{ return PrepareNativeStudioUpload(Model, Input, Files, [&] { return Cancellation.IsCancelled(); }); });
	UploadTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FNativeStudioState::PollUpload), 0.05f);
}
bool FNativeStudioState::PollUpload(float)
{
	const auto KeepAlive = AsShared();
	if (!IsActive() || !Accept(UploadAccount) || Selection != UploadModel || DraftRevision != UploadDraft || FileGeneration != UploadFiles)
	{ StopUpload(); Changed(); return false; }
	if (!UploadFuture.IsReady() && FPlatformTime::Seconds() < UploadDeadline) return true;
	UploadTicker.Reset();
	if (!UploadFuture.IsReady())
	{ StopUpload(); Error = LOCTEXT("UploadPreparationTimedOutTheLocalFileRemainsSelectedTryAd08f12", "Upload preparation timed out. The local file remains selected; try again."); Changed(); return false; }
	auto Prepared = UploadFuture.Consume(); UploadFuture = {}; bPreparingUpload = false;
	if (!Prepared.IsSet() || Prepared->Utf8.IsEmpty() || !Prepared->Error.IsEmpty())
	{
		bSubmitting = false; Error = Prepared.IsSet() && !Prepared->Error.IsEmpty() ? Prepared->Error : LOCTEXT("StudioStatus2", "Upload preparation was cancelled or the worker queue is busy. Try again.");
		Changed(); return false;
	}
	const uint64 Scope = UploadAccount, Draft = UploadDraft; const FString Model = UploadModel;
	const TWeakPtr<FNativeStudioState> Weak = AsShared();
	Service->SubmitPrepared(MoveTemp(Prepared->Utf8), [Weak, Scope, Draft, Model](bool bOk, const FString& Json, const FString& Why)
	{ if (const auto State = Weak.Pin()) State->FinishSubmission(Scope, Model, Draft, bOk, Json, Why); });
	return false;
}
}

#undef LOCTEXT_NAMESPACE
