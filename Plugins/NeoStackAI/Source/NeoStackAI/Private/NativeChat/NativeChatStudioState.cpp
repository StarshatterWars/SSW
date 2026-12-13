// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatStudioModel.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatStudioState"

namespace NeoStackNativeChat
{
namespace
{
FText Failure(const FText& Error, const FText& Fallback)
{ return Error.IsEmpty() ? Fallback : Error; }
}
FNativeStudioState::~FNativeStudioState() { Shutdown(); }
void FNativeStudioState::Changed() { check(IsInGameThread()); OnChanged.Broadcast(); }
void FNativeStudioState::SetActive(bool bValue)
{
	check(IsInGameThread()); if (bStopped || bActive == bValue) return;
	bActive = bValue; PendingFileRead.Reset(); ++FileGeneration; if (!bActive) StopUpload(); ++ReadGeneration; bModelsLoading = bJobsLoading = false; Reads.Reset();
	if (bActive) Refresh(); else Changed();
}
void FNativeStudioState::SetAccountScope(const FString& Scope)
{
	check(IsInGameThread()); if (bStopped || Scope == AccountScope) return;
	InvalidateFileControls();
	StopUpload(); LocalFiles.Reset(); PendingFileRead.Reset(); ++FileGeneration;
	AccountScope = Scope; ++ScopeGeneration; ++ReadGeneration;
	Models.Reset(); Jobs.Reset(); Reads.Reset(); Cancelling.Reset(); Failures.Reset();
	// Prompts stay in this panel's memory; jobs/results must not cross an account or organization change.
	Error = FText(); Notice = FText(); bModelsLoading = bJobsLoading = bSubmitting = false;
	++ModelRevision; ++JobRevision; ++MutationRevision;
	if (bActive) Refresh(); else Changed();
}
void FNativeStudioState::Shutdown()
{
	check(IsInGameThread()); if (bStopped) return;
	StopUpload(); LocalFiles.Reset(); PendingFileRead.Reset(); ++FileGeneration;
	bStopped = true; bActive = false; ++ScopeGeneration; ++ReadGeneration;
	Reads.Reset(); Cancelling.Reset(); OnChanged.Clear();
}
void FNativeStudioState::Refresh()
{
	check(IsInGameThread()); if (!IsActive()) return;
	const auto KeepAlive = AsShared(); Error = FText(); Failures.Reset();
	const TWeakPtr<FNativeStudioState> Weak = AsShared(); const uint64 Scope = ScopeGeneration, Read = ReadGeneration;
	if (!bModelsLoading)
	{
		bModelsLoading = true;
		Service->Models([Weak, Scope, Read](bool bOk, const FString& Json, const FString& Why)
		{
			const auto Self = Weak.Pin(); if (!Self || !Self->Accept(Scope) || Self->ReadGeneration != Read || !Self->bActive) return;
			Self->bModelsLoading = false; FText ParseError; TArray<TSharedPtr<FNativeStudioModel>> Parsed;
			if (bOk && ParseNativeStudioModels(Json, Parsed, ParseError)) { Self->Models = MoveTemp(Parsed); ++Self->ModelRevision; Self->RevalidateLocalFiles(); }
			else Self->Error = Failure(bOk ? ParseError : FText::FromString(Why.Left(4096)), LOCTEXT("StudioStatus0", "Could not load Studio models."));
			Self->Changed();
		});
	}
	if (!Accept(Scope) || !bActive || ReadGeneration != Read) return;
	if (!bJobsLoading)
	{
		bJobsLoading = true; const uint64 Mutation = MutationRevision;
		Service->Jobs([Weak, Scope, Read, Mutation](bool bOk, const FString& Json, const FString& Why)
		{
			const auto Self = Weak.Pin(); if (!Self || !Self->Accept(Scope) || Self->ReadGeneration != Read || !Self->bActive) return;
			Self->bJobsLoading = false; FText ParseError; TArray<TSharedPtr<FNativeStudioJob>> Parsed;
			if (bOk && ParseNativeStudioJobs(Json, Parsed, ParseError))
			{
				// An older list request cannot erase a submission/cancellation acknowledged after it began.
				if (Self->MutationRevision == Mutation) { Self->Jobs = MoveTemp(Parsed); ++Self->JobRevision; }
			}
			else Self->Error = Failure(bOk ? ParseError : FText::FromString(Why.Left(4096)), LOCTEXT("StudioStatus1", "Could not load Studio jobs."));
			Self->Changed();
		});
	}
	Changed();
}
TSharedPtr<FNativeStudioModel> FNativeStudioState::SelectedModel() const
{
	for (const auto& Model : Models) if (Model->Id == Selection) return Model;
	return nullptr;
}
void FNativeStudioState::SelectModel(const FString& Id)
{
	check(IsInGameThread()); if (bStopped || bSubmitting || Selection == Id) return;
	InvalidateFileControls();
	LocalFiles.Reset(); PendingFileRead.Reset(); ++FileGeneration;
	Selection = Id; ++DraftRevision; Error = FText(); Notice = FText(); Changed();
}
void FNativeStudioState::SetValue(const FString& Field, const FString& Value)
{
	check(IsInGameThread()); if (bStopped || bSubmitting || Selection.IsEmpty()) return;
	const auto Model = SelectedModel();
	if (!Model || !Model->Fields.ContainsByPredicate([&](const auto& Input) { return Input.Name == Field; })) return;
	const bool bFileField = CaptureFileTarget(Field).Kind != ENativeStudioFileKind::None;
	if (bFileField) { ++FileGeneration; PendingFileRead.Reset(); LocalFiles.Remove(Field); }
	Drafts.FindOrAdd(Selection).Add(Field, Value); ++DraftRevision;
	if (bFileField) Changed();
}
FString FNativeStudioState::Value(const FNativeStudioField& Field) const
{
	if (const auto Draft = Drafts.Find(Selection)) if (const auto Value = Draft->Find(Field.Name)) return *Value;
	return Field.bHasDefault ? Field.DefaultValue : FString();
}
void FNativeStudioState::Upsert(FNativeStudioJob&& Job)
{
	for (auto& Existing : Jobs) if (Existing->Id == Job.Id)
	{
		if (Existing->Fingerprint != Job.Fingerprint) { Existing = MakeShared<FNativeStudioJob>(MoveTemp(Job)); ++JobRevision; }
		return;
	}
	Jobs.Insert(MakeShared<FNativeStudioJob>(MoveTemp(Job)), 0);
	if (Jobs.Num() > 50) Jobs.SetNum(50);
	++JobRevision;
}
bool FNativeStudioState::Submit()
{
	check(IsInGameThread()); if (!IsActive() || bSubmitting) return false;
	if (IsReadingLocalFile()) { Error = LOCTEXT("WaitForLocalFilePreparationToFinishOrCancelItBeforeGener98f8cd", "Wait for local file preparation to finish or cancel it before generating."); Changed(); return false; }
	const auto Model = SelectedModel(); if (!Model) { Error = LOCTEXT("ChooseAStudioModelBeforeGenerating17c288", "Choose a Studio model before generating."); Changed(); return false; }
	TSharedPtr<FJsonObject> Input; const auto* Draft = Drafts.Find(Selection); FNativeStudioDraft PreparedDraft = Draft ? *Draft : FNativeStudioDraft();
	for (const auto& File : LocalFiles) PreparedDraft.Add(File.Key, TEXT("local-file"));
	if (!BuildNativeStudioInput(*Model, PreparedDraft, Input, Error)) { Changed(); return false; }
	const auto KeepAlive = AsShared(); const FString SubmittedModel = Model->Id;
	const uint64 FilesAtSubmit = FileGeneration; const bool bHasLocalFiles = !LocalFiles.IsEmpty();
	const uint64 Scope = ScopeGeneration, DraftAtSubmit = DraftRevision; bSubmitting = true; Error = FText(); Notice = FText(); Changed();
	if (!Accept(Scope) || !bSubmitting) return false;
	if (bHasLocalFiles)
	{
		if (!IsActive() || FileGeneration != FilesAtSubmit)
		{ bSubmitting = false; Notice = LOCTEXT("StudioStatus2", "Studio changed before upload preparation. Review the selected file and choose Generate again."); Changed(); return false; }
		StartUpload(SubmittedModel, Input.ToSharedRef(), Scope, DraftAtSubmit); return true;
	}
	const TWeakPtr<FNativeStudioState> Weak = AsShared();
	Service->Submit(SubmittedModel, Input.ToSharedRef(), [Weak, Scope, SubmittedModel, DraftAtSubmit](bool bOk, const FString& Json, const FString& Why)
	{
		const auto Self = Weak.Pin(); if (!Self || !Self->Accept(Scope)) return;
		Self->FinishSubmission(Scope, SubmittedModel, DraftAtSubmit, bOk, Json, Why);
	});
	return true;
}
void FNativeStudioState::FinishSubmission(uint64 Scope, const FString& Model, uint64 Draft, bool bOk, const FString& Json, const FString& Why)
{
	if (!Accept(Scope)) return;
	bSubmitting = false; FText ParseError; FNativeStudioJob Job;
	const bool bHasJob = ParseNativeStudioJob(Json, Job, ParseError) && Job.Model == Model;
	if (bHasJob) { Upsert(MoveTemp(Job)); ++MutationRevision; }
	if (bOk && bHasJob)
	{
		Notice = LOCTEXT("StudioStatus3", "Generation submitted. It continues in NeoStack Cloud when you leave Studio.");
		if (Selection == Model && DraftRevision == Draft) { Drafts.Remove(Model); LocalFiles.Reset(); PendingFileRead.Reset(); ++FileGeneration; ++DraftRevision; }
	}
	else Error = Failure(bOk ? ParseError : FText::FromString(Why.Left(4096)), LOCTEXT("StudioStatus4", "Could not confirm submission. Refresh jobs before submitting again."));
	Changed();
}
bool FNativeStudioState::CanCancel(const FNativeStudioJob& Job) const
{
	if (!IsActive() || !Job.IsActive() || Cancelling.Contains(Job.Id)) return false;
	for (const auto& Model : Models) if (Model->Id == Job.Model) return Model->bCanCancel;
	// Catalog absence is not evidence that an older job can be cancelled.
	return false;
}
bool FNativeStudioState::HasResult(const FString& JobId, const FString& Url) const
{
	if (!IsActive() || !IsNativeStudioResultUrl(Url)) return false;
	for (const auto& Job : Jobs) if (Job->Id == JobId)
		return Job->Status == TEXT("succeeded") && Job->Results.Contains(Url);
	return false;
}
bool FNativeStudioState::HasTextResult(const FString& JobId, const FString& Text) const
{
	if (!IsActive() || Text.IsEmpty()) return false;
	for (const auto& Job : Jobs) if (Job->Id == JobId)
		return Job->Status == TEXT("succeeded") && Job->ResultText == Text;
	return false;
}
bool FNativeStudioState::Cancel(const FString& JobId)
{
	check(IsInGameThread()); const auto Found = Jobs.FindByPredicate([&](const auto& Job) { return Job->Id == JobId; });
	if (!Found || !CanCancel(**Found)) return false;
	const auto KeepAlive = AsShared(); const uint64 Scope = ScopeGeneration;
	const uint64 Op = ++Operation; Reads.Add(JobId, Op); Cancelling.Add(JobId); Error = FText(); ++MutationRevision; Changed();
	if (!Accept(Scope)) return false;
	const TWeakPtr<FNativeStudioState> Weak = AsShared();
	Service->Cancel(JobId, [Weak, Scope, JobId, Op](bool bOk, const FString& Json, const FString& Why)
	{
		const auto Self = Weak.Pin(); if (!Self || !Self->Accept(Scope)) return;
		Self->Cancelling.Remove(JobId); if (Self->Reads.FindRef(JobId) == Op) Self->Reads.Remove(JobId);
		FText ParseError; FNativeStudioJob Job;
		if (bOk && ParseNativeStudioJob(Json, Job, ParseError) && Job.Id == JobId)
		{ Self->Upsert(MoveTemp(Job)); ++Self->MutationRevision; Self->Notice = LOCTEXT("StudioStatus5", "Cancellation response received. The job's reported status is shown below."); }
		else Self->Error = Failure(bOk ? ParseError : FText::FromString(Why.Left(4096)), LOCTEXT("StudioStatus6", "Could not cancel this generation. Refresh to check its current status."));
		Self->Changed();
	});
	return true;
}
bool FNativeStudioState::NeedsPolling() const
{
	if (!IsActive()) return false;
	for (const auto& Job : Jobs) if (Job->IsActive() && Failures.FindRef(Job->Id) < 5) return true;
	return false;
}
void FNativeStudioState::Poll()
{
	check(IsInGameThread()); if (!IsActive()) return;
	const auto KeepAlive = AsShared(); const uint64 Scope = ScopeGeneration, Read = ReadGeneration;
	TArray<FString> Ids;
	for (const auto& Job : Jobs) if (Job->IsActive() && !Reads.Contains(Job->Id) && !Cancelling.Contains(Job->Id) && Failures.FindRef(Job->Id) < 5)
	{ Ids.Add(Job->Id); if (Ids.Num() >= 3) break; }
	const TWeakPtr<FNativeStudioState> Weak = AsShared();
	for (const auto& Id : Ids)
	{
		if (!Accept(Scope) || !bActive || ReadGeneration != Read) break;
		const uint64 Op = ++Operation; Reads.Add(Id, Op);
		Service->Read(Id, [Weak, Scope, Read, Id, Op](bool bOk, const FString& Json, const FString& Why)
		{
			const auto Self = Weak.Pin(); if (!Self || !Self->Accept(Scope) || Self->ReadGeneration != Read || Self->Reads.FindRef(Id) != Op || !Self->bActive) return;
			Self->Reads.Remove(Id); FText ParseError; FNativeStudioJob Job;
			if (bOk && ParseNativeStudioJob(Json, Job, ParseError) && Job.Id == Id) { Self->Failures.Remove(Id); Self->Upsert(MoveTemp(Job)); ++Self->MutationRevision; }
			else
			{
				const int32 Count = ++Self->Failures.FindOrAdd(Id);
				if (Count >= 5) Self->Error = FText::Format(LOCTEXT("UpdatesPaused", "{Error} Automatic updates paused. Use Refresh to try again."), FFormatNamedArguments{{TEXT("Error"), Failure(bOk ? ParseError : FText::FromString(Why.Left(4096)), LOCTEXT("RefreshFailed", "Could not refresh this generation."))}});
			}
			Self->Changed();
		});
	}
}
}

#undef LOCTEXT_NAMESPACE
