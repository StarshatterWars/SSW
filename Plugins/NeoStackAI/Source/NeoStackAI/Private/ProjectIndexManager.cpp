// Copyright 2026 Betide Studio. All Rights Reserved.
#include "ProjectIndexManager.h"
#include "ProjectIndex/ProjectIndexJobs.h"
#include "ProjectIndex/ProjectIndexStorage.h"
#include "ProjectIndex/ProjectIndexHttp.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "ACPSettings.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Ticker.h"
#include "DirectoryWatcherModule.h"
#include "IDirectoryWatcher.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "HAL/PlatformTime.h"
#include "HAL/FileManager.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"

namespace Idx = NeoStackProjectIndex;
namespace
{
FString JsonText(const TSharedRef<FJsonObject>& Object)
{ FString Text; FJsonSerializer::Serialize(Object, TJsonWriterFactory<>::Create(&Text)); return Text; }
struct FInitialState { Idx::FSettingsResult Settings; Idx::FStatus Status; FString IndexRevision; };
Idx::FStatus Summarize(const Idx::FIndexReadResult& Read)
{
	Idx::FStatus Status; Status.bHasIndex = Read.bFound;
	Status.SourceCount = Read.Data.Files.Num();
	Status.State = Read.bSuccess ? Read.bFound ? TEXT("ready") : TEXT("idle") : TEXT("error");
	Status.ErrorMessage = Read.Error; Status.IndexSizeBytes = Read.SizeBytes;
	Status.TotalChunks = Status.IndexedChunks = Read.Data.Chunks.Num();
	Status.EmbeddingDimensions = Read.Data.Dimensions; Status.EmbeddingModel = Read.Data.Model; Status.LastIndexedAt = Read.Data.BuiltAt;
	for (const auto& Chunk : Read.Data.Chunks)
	{
		if (Chunk.SourceType == TEXT("blueprint")) ++Status.Breakdown.Blueprints;
		else if (Chunk.SourceType == TEXT("cpp")) ++Status.Breakdown.CppFiles;
		else if (Chunk.SourceType == TEXT("level")) ++Status.Breakdown.Levels;
		else if (Chunk.SourceType == TEXT("asset")) ++Status.Breakdown.Assets;
		else if (Chunk.SourceType == TEXT("config")) ++Status.Breakdown.Config;
		else if (Chunk.SourceType == TEXT("document")) ++Status.Breakdown.Documents;
	}
	return Status;
}
}
struct UProjectIndexManager::FImpl
{
	enum class ETask : uint8 { None, Loading, Settings, Scanning, Classifying, Preparing, Embedding, Validating, Publishing, Clearing };
	NeoStackNativeChat::FNativeChatBackgroundJobs Jobs;
	NeoStackNativeChat::FBackgroundJobScope Scope, RetireScope;
	Idx::FWorkControlRef Control = MakeShared<Idx::FWorkControl, ESPMode::ThreadSafe>();
	FString Root, ProjectDir, IndexRevision, RuntimeKey;
	FGuid Lifetime = FGuid::NewGuid();
	Idx::FSettings Settings, Admitted;
	Idx::FSettingsView View;
	Idx::FStatus Status, PriorStatus;
	ETask Task = ETask::None;
	uint64 Generation = 0, RequestGeneration = 0;
	uint64 OperationSerial = 0, CompletionSerial = 0, ActionSerial = 0, ActionOperationSerial = 0;
	bool bLastOperationSucceeded = false, bLastActionAccepted = false;
	FString ActionError;
	bool bClosed = true, bFixture = false, bDirty = false;
	double ReindexAt = 0, RequestDeadline = 0, RegistryDeadline = 0, NextProgressUpdate = 0;
	int32 LastProgress = -1;
	int32 ClassifyIndex = 0, BatchStart = 0, BatchCount = 0;
	FTSTicker::FDelegateHandle Ticker;
	TMap<FString, FDelegateHandle> Watchers;
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> Request;
	TFuture<TOptional<FInitialState>> InitialFuture;
	TFuture<TOptional<Idx::FSettingsResult>> SettingsFuture;
	TFuture<TOptional<Idx::FScanResult>> ScanFuture;
	TFuture<TOptional<Idx::FPrepareResult>> PrepareFuture;
	TFuture<TOptional<Idx::FEmbeddingResult>> EmbeddingFuture;
	TFuture<TOptional<Idx::FIndexWriteResult>> WriteFuture;
	TSharedPtr<Idx::FScanResult, ESPMode::ThreadSafe> Scan;
	TSharedPtr<Idx::FPrepareResult, ESPMode::ThreadSafe> Prepared;
#if WITH_DEV_AUTOMATION_TESTS
	FTestEmbeddingTransport TestTransport;
	bool bFixtureWatchers = false;
#endif
	void UpdateSettingsView()
	{
		View.Provider = Settings.Provider; View.EndpointUrl = Settings.EndpointUrl; View.Model = Settings.Model;
		View.Dimensions = Settings.Dimensions; View.Scope = Settings.Scope; View.bAutoIndex = Settings.bAutoIndex; View.bHasApiKey = !Settings.ApiKey.IsEmpty();
	}
	void NewOperation(ETask Next, const FString& Phase)
	{
		Scope.Reset(); Control = MakeShared<Idx::FWorkControl, ESPMode::ThreadSafe>(); ++Generation; ++RequestGeneration;
		++OperationSerial;
		LastProgress = -1; NextProgressUpdate = 0;
		PriorStatus = Status; Task = Next; Status.bBusy = true; Status.bCanCancel = true; Status.Phase = Phase; Status.ErrorMessage.Reset();
		Status.State = TEXT("indexing");
	}
	// One producer per operation. Admission below six in an eight-entry pool
	// reserves two slots for handoff and retirement, including rapid cancels.
	// Only this GT owner can enqueue; workers can only lower the count.
	bool CanAdmit() const { return Jobs.GetOutstandingJobs() < 6; }
	void RetireData()
	{
		if (Scan || Prepared || ScanFuture.IsValid() || PrepareFuture.IsValid() || EmbeddingFuture.IsValid())
		{
			// Large string/array destruction belongs to the worker as well.
			// Dropping a future never waits. If its producer is still running,
			// that producer becomes the last owner of its result instead.
			ensureMsgf(Jobs.GetOutstandingJobs() < 8, TEXT("Indexing retirement reserve was exhausted."));
			auto Future = Jobs.Submit<bool>(RetireScope, [OldScan = MoveTemp(Scan), OldPrepared = MoveTemp(Prepared),
				OldScanFuture = MoveTemp(ScanFuture), OldPrepareFuture = MoveTemp(PrepareFuture), OldEmbeddingFuture = MoveTemp(EmbeddingFuture)](const NeoStackNativeChat::FBackgroundJobCancellation&) { return true; });
		}
	}
};
UProjectIndexManager::UProjectIndexManager() : Impl(MakePimpl<FImpl>()) {}
UProjectIndexManager::~UProjectIndexManager() { StopService(); }
UProjectIndexManager& UProjectIndexManager::Get() { return *GEditor->GetEditorSubsystem<UProjectIndexManager>(); }
void UProjectIndexManager::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	StartService(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("NeoStackAI/ProjectIndex")), FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), false);
}
void UProjectIndexManager::Deinitialize() { StopService(); Super::Deinitialize(); }
void UProjectIndexManager::StartService(const FString& Root, const FString& ProjectDir, bool bFixture)
{
	check(IsInGameThread()); StopService();
	Impl = MakePimpl<FImpl>(); Impl->Root = Root; Impl->ProjectDir = ProjectDir; Impl->bFixture = bFixture; Impl->bClosed = false;
	if (!Impl->Jobs.Start(2, 8)) { Impl->Status.State = TEXT("error"); Impl->Status.ErrorMessage = TEXT("Indexing workers are unavailable."); return; }
	FString Error; ReloadSettings(Error);
}
void UProjectIndexManager::StopService()
{
	if (!Impl || Impl->bClosed) return;
	check(IsInGameThread()); Impl->bClosed = true; StopWatcher();
	if (Impl->Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Impl->Ticker); Impl->Ticker.Reset();
	Impl->Control->Cancel(); Impl->Scope.Cancel(); ++Impl->Generation; ++Impl->RequestGeneration;
	if (Impl->Task != FImpl::ETask::None) { Impl->CompletionSerial = Impl->OperationSerial; Impl->bLastOperationSucceeded = false; }
	Impl->Task = FImpl::ETask::None; Impl->Status.bBusy = Impl->Status.bCanCancel = Impl->Status.bSettingsPending = false;
	Impl->Status.Phase = TEXT("Indexing service stopped.");
	if (Impl->Request) { Impl->Request->OnProcessRequestComplete().Unbind(); Impl->Request->CancelRequest(); Impl->Request.Reset(); }
	Impl->RetireData();
	// All work is plain filesystem/JSON/vector processing. Nothing in this
	// pool awaits the game thread, so draining cannot cause a GT handoff deadlock.
	// Shutdown may abandon queued captures on this thread; the no-wait and
	// worker-retirement guarantees apply to ordinary page close/cancellation.
	Impl->Jobs.Shutdown(); OnChanged.Clear();
}
void UProjectIndexManager::Wake()
{
	if (!Impl->bClosed && !Impl->Ticker.IsValid())
		Impl->Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float Delta) { return Tick(Delta); }), 0.02f);
}
void UProjectIndexManager::Changed() { if (!Impl->bClosed) OnChanged.Broadcast(); }
Idx::FSettingsView UProjectIndexManager::GetSettingsView() const
{
	Idx::FSettingsView Result = Impl->View;
	if (!Impl->bFixture) if (const auto Settings = UACPSettings::Get())
		if (const auto Saved = Settings->FindChatProviderSettings(TEXT("openrouter"))) Result.bHasOpenRouterKey = !Saved->ApiKey.IsEmpty();
	return Result;
}
UProjectIndexManager::FIndexingStatus UProjectIndexManager::GetStatus() const
{
	Idx::FStatus Result = Impl->Status;
	Result.OperationSerial = Impl->OperationSerial; Result.CompletionSerial = Impl->CompletionSerial; Result.bLastOperationSucceeded = Impl->bLastOperationSucceeded;
	if (Result.bBusy) Result.bCanCancel = Impl->Control->CanCancel();
	return Result;
}
bool UProjectIndexManager::ReloadSettings(FString& Error)
{
	check(IsInGameThread()); Error.Reset();
	if (Impl->bClosed || Impl->Task != FImpl::ETask::None || !Impl->CanAdmit()) { Error = TEXT("Wait for the current indexing operation and cancelled workers before reloading."); return false; }
	Impl->NewOperation(FImpl::ETask::Loading, TEXT("Loading indexing settings and stored status"));
	Impl->Status.bSettingsPending = true;
	Impl->InitialFuture = Impl->Jobs.Submit<FInitialState>(Impl->Scope, [Root = Impl->Root, Control = Impl->Control](const NeoStackNativeChat::FBackgroundJobCancellation& Cancel)
	{
		FInitialState Result; Result.Settings = Idx::ReadSettings(Root);
		if (!Cancel.IsCancelled() && !Control->IsCancelled())
		{
			auto Read = Idx::ReadIndex(Root, [&] { return Cancel.IsCancelled() || Control->IsCancelled(); });
			Result.Status = Summarize(Read); Result.IndexRevision = Read.Revision;
		}
		return Result;
	}); Wake(); Changed(); return true;
}
bool UProjectIndexManager::ApplySettings(Idx::FSettingsEdit Edit, FString& Error)
{
	check(IsInGameThread()); Error.Reset();
	if (Impl->bClosed || Impl->Task != FImpl::ETask::None || !Impl->View.bLoaded || !Impl->CanAdmit()) { Error = TEXT("Wait for indexing to finish or reload valid settings before applying changes."); return false; }
	if (Edit.Values.Revision != Impl->View.Revision) { Error = TEXT("Settings changed after this draft was opened. Reload before applying."); return false; }
	Impl->NewOperation(FImpl::ETask::Settings, TEXT("Saving indexing settings")); Impl->Status.bSettingsPending = true;
	Impl->SettingsFuture = Impl->Jobs.Submit<Idx::FSettingsResult>(Impl->Scope, [Root = Impl->Root, Edit = MoveTemp(Edit), Control = Impl->Control](const NeoStackNativeChat::FBackgroundJobCancellation&) { return Idx::WriteSettings(Root, Edit, Control); });
	Wake(); Changed(); return true;
}
bool UProjectIndexManager::RequestBuild(FString& Error)
{
	check(IsInGameThread()); Error.Reset();
	if (Impl->bClosed || Impl->Task != FImpl::ETask::None || !Impl->View.bLoaded || !Impl->CanAdmit()) { Error = TEXT("Wait for the current operation or load valid indexing settings first."); return false; }
	if (!Idx::ValidateSettings(Impl->Settings, Error)) return false;
	if (Idx::ResolveEmbeddingEndpoint(Impl->Settings).IsEmpty()) { Error = TEXT("Configure the embedding endpoint before building."); return false; }
	const auto& Scope = Impl->Settings.Scope;
	if (!Scope.bBlueprints && !Scope.bCppFiles && !Scope.bAssets && !Scope.bLevels && !Scope.bConfig && !Scope.bDocuments) { Error = TEXT("Select at least one indexing scope."); return false; }
	Impl->Admitted = Impl->Settings; Impl->RuntimeKey = Impl->Settings.ApiKey;
	if (!Impl->bFixture && Impl->Settings.Provider == TEXT("openrouter")) if (const auto Settings = UACPSettings::Get())
		if (const auto Saved = Settings->FindChatProviderSettings(TEXT("openrouter"))) if (!Saved->ApiKey.IsEmpty()) Impl->RuntimeKey = Saved->ApiKey;
#if WITH_DEV_AUTOMATION_TESTS
	const bool bFake = !!Impl->TestTransport;
#else
	const bool bFake = false;
#endif
	if (Impl->Settings.Provider == TEXT("openrouter") && Impl->RuntimeKey.IsEmpty() && !bFake) { Error = TEXT("Configure an OpenRouter credential before building."); return false; }
	Impl->NewOperation(FImpl::ETask::Scanning, TEXT("Scanning selected source files")); Impl->bDirty = false; Impl->ReindexAt = 0;
	Impl->Status.SourceCount = Impl->Status.SkippedSources = Impl->Status.TotalChunks = Impl->Status.IndexedChunks = 0;
	Impl->ScanFuture = Impl->Jobs.Submit<Idx::FScanResult>(Impl->Scope, [Project = Impl->ProjectDir, Settings = Impl->Admitted, Control = Impl->Control](const NeoStackNativeChat::FBackgroundJobCancellation&) { return Idx::ScanSources(Project, Settings, Control); });
	Wake(); Changed(); return true;
}
bool UProjectIndexManager::RequestCancel(FString& Error)
{
	check(IsInGameThread()); Error.Reset();
	if (Impl->bClosed || Impl->Task == FImpl::ETask::None) { Error = TEXT("There is no indexing operation to cancel."); return false; }
	if (!Impl->Control->Cancel()) { Error = TEXT("The result is being committed. Wait for its checked completion."); return false; }
	if (Impl->Task == FImpl::ETask::Settings) { ++Impl->View.SaveCompletionSerial; Impl->View.bLastSaveSucceeded = false; }
	Impl->CompletionSerial = Impl->OperationSerial; Impl->bLastOperationSucceeded = false;
	Impl->Scope.Cancel(); ++Impl->Generation; ++Impl->RequestGeneration;
	if (Impl->Request) { Impl->Request->OnProcessRequestComplete().Unbind(); Impl->Request->CancelRequest(); Impl->Request.Reset(); }
	Impl->RetireData(); Impl->Status = Impl->PriorStatus;
	Impl->Task = FImpl::ETask::None; Impl->Status.bBusy = Impl->Status.bSettingsPending = Impl->Status.bCanCancel = false;
	Impl->Status.Phase = TEXT("Cancelled. Previously published index and settings were retained."); Impl->RuntimeKey.Reset(); Impl->ReindexAt = 0; Impl->bDirty = false; StartWatcher(); Changed(); return true;
}
bool UProjectIndexManager::RequestClear(FString& Error)
{
	check(IsInGameThread()); Error.Reset();
	if (Impl->bClosed || Impl->Task != FImpl::ETask::None || !Impl->CanAdmit()) { Error = TEXT("Cancel or finish the active operation before clearing its index."); return false; }
	StopWatcher(); Impl->NewOperation(FImpl::ETask::Clearing, TEXT("Clearing stored index data"));
	Impl->WriteFuture = Impl->Jobs.Submit<Idx::FIndexWriteResult>(Impl->Scope, [Root = Impl->Root, Revision = Impl->IndexRevision, Control = Impl->Control](const NeoStackNativeChat::FBackgroundJobCancellation&)
	{ return NeoStackProjectIndex::ClearIndex(Root, Revision, [&] { return Control->TryBeginCommit(); }); });
	Wake(); Changed(); return true;
}
void UProjectIndexManager::Finish(const FString& Error, bool bCommitted, bool bSucceeded)
{
	const bool bLoadedWithoutIndex = Impl->Task == FImpl::ETask::Loading && !Impl->Status.bHasIndex;
	Impl->CompletionSerial = Impl->OperationSerial; Impl->bLastOperationSucceeded = bCommitted ? bSucceeded : Error.IsEmpty();
	if (!bCommitted && !Error.IsEmpty() && Impl->Task != FImpl::ETask::Loading && Impl->Task != FImpl::ETask::Settings) Impl->Status = Impl->PriorStatus;
	Impl->Task = FImpl::ETask::None; Impl->Status.bBusy = Impl->Status.bCanCancel = Impl->Status.bSettingsPending = false;
	Impl->Status.ErrorMessage = Error; Impl->Status.State = !bCommitted && !Error.IsEmpty() ? TEXT("error") : Impl->Status.bHasIndex ? TEXT("ready") : TEXT("idle");
	Impl->Status.Phase = Error.IsEmpty() ? Impl->Status.SkippedSources > 0 ? TEXT("Finished with skipped files. PDFs and unreadable/oversized files are not included.") : TEXT("Finished") : TEXT("Operation failed; review the error before retrying.");
	if (Error.IsEmpty() && bLoadedWithoutIndex) Impl->Status.Phase = TEXT("No index built");
	if (bCommitted && !Error.IsEmpty()) Impl->Status.Phase = Impl->Status.bHasIndex ? TEXT("Index published with a cleanup warning.") : TEXT("Index is inactive; some owned files could not be removed. Retry Clear.");
	Impl->RuntimeKey.Reset(); Impl->RetireData();
	if (Impl->bDirty && Impl->Settings.bAutoIndex && Error.IsEmpty()) { Impl->ReindexAt = FPlatformTime::Seconds() + 1.0; Wake(); }
	Changed();
}
void UProjectIndexManager::StartPreparation()
{
	Impl->Task = FImpl::ETask::Preparing; Impl->Status.Phase = TEXT("Reading, chunking and comparing source content");
	Impl->PrepareFuture = Impl->Jobs.Submit<Idx::FPrepareResult>(Impl->Scope,
		[Sources = MoveTemp(Impl->Scan->Sources), Root = Impl->Root, Settings = Impl->Admitted, Control = Impl->Control](const NeoStackNativeChat::FBackgroundJobCancellation& Cancel) mutable
		{
			auto Previous = Idx::ReadIndex(Root, [&] { return Cancel.IsCancelled() || Control->IsCancelled(); });
			if (Previous.bRequiresRebuild) { Previous.bSuccess = true; Previous.bFound = false; Previous.Data = {}; Previous.Error.Reset(); }
			return Idx::PrepareIndex(MoveTemp(Sources), MoveTemp(Previous), Settings, Control);
		}); Impl->Scan.Reset(); Changed();
}
void UProjectIndexManager::StartEmbeddingBatch()
{
	if (!Impl->Prepared || Impl->Control->IsCancelled()) return;
	if (Impl->BatchStart >= Impl->Prepared->NeedsEmbedding.Num()) { StartPublication(); return; }
	Impl->Task = FImpl::ETask::Embedding; Impl->Status.Phase = TEXT("Embedding changed chunks");
	Impl->BatchCount = FMath::Min(Idx::EmbeddingBatchSize, Impl->Prepared->NeedsEmbedding.Num() - Impl->BatchStart);
	TArray<FString> Texts; TArray<TSharedPtr<FJsonValue>> Inputs;
	for (int32 I = 0; I < Impl->BatchCount; ++I)
	{
		const FString& Text = Impl->Prepared->Data.Chunks[Impl->Prepared->NeedsEmbedding[Impl->BatchStart + I]].Text;
		Texts.Add(Text); Inputs.Add(MakeShared<FJsonValueString>(Text));
	}
	const uint64 RequestId = ++Impl->RequestGeneration; const FGuid Lifetime = Impl->Lifetime; Impl->RequestDeadline = FPlatformTime::Seconds() + 65.0;
#if WITH_DEV_AUTOMATION_TESTS
	if (Impl->TestTransport)
	{
		TWeakObjectPtr<UProjectIndexManager> Weak(this);
		Impl->TestTransport(Texts, Impl->Admitted.Dimensions, [Weak, RequestId, Lifetime](FString Json, bool Good) { if (auto Self = Weak.Get()) Self->AcceptEmbeddingResponse(Lifetime, RequestId, Json, Good); });
		Changed(); return;
	}
#endif
	if (Impl->bFixture) { Finish(TEXT("No fixture embedding transport was supplied; no real endpoint was called.")); return; }
	auto Body = MakeShared<FJsonObject>(); Body->SetStringField(TEXT("model"), Impl->Admitted.Model);
	Body->SetNumberField(TEXT("dimensions"), Impl->Admitted.Dimensions); Body->SetArrayField(TEXT("input"), Inputs);
	Impl->Request = FHttpModule::Get().CreateRequest(); auto Request = Impl->Request;
	Request->SetURL(Idx::ResolveEmbeddingEndpoint(Impl->Admitted)); Request->SetVerb(TEXT("POST")); Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	if (!Impl->RuntimeKey.IsEmpty()) Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + Impl->RuntimeKey);
	Request->SetContentAsString(JsonText(Body)); Request->SetTimeout(60.0f); Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
	const auto Receive = MakeShared<Idx::FEmbeddingReceiveBuffer, ESPMode::ThreadSafe>();
	if (!Request->SetResponseBodyReceiveStream(Idx::MakeEmbeddingReceiveArchive(Receive))) { Impl->Request.Reset(); Finish(TEXT("This HTTP transport cannot receive embedding responses with a bounded stream.")); return; }
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this, RequestId, Lifetime, Receive](FHttpRequestPtr, FHttpResponsePtr Response, bool Good)
	{
		if (Impl->bClosed || Lifetime != Impl->Lifetime || RequestId != Impl->RequestGeneration || Impl->Task != FImpl::ETask::Embedding) return;
		Impl->Request.Reset();
		if (!Good || !Response || Response->GetResponseCode() != 200) { Finish(Receive->DidOverflow() ? TEXT("Embedding response exceeded its 32 MiB receive limit.") : TEXT("Embedding request failed. Check endpoint, credentials and provider availability.")); return; }
		const int32 Expected = Impl->BatchCount, Dimensions = Impl->Admitted.Dimensions;
		Impl->Task = FImpl::ETask::Validating; Impl->Status.Phase = TEXT("Validating embedding response");
		Impl->EmbeddingFuture = Impl->Jobs.Submit<Idx::FEmbeddingResult>(Impl->Scope, [Receive, Expected, Dimensions](const NeoStackNativeChat::FBackgroundJobCancellation&)
		{
			auto Bytes = Receive->Extract(); FString Json;
			if (!Bytes.IsEmpty()) FFileHelper::BufferToString(Json, Bytes.GetData(), Bytes.Num());
			return Idx::ValidateEmbeddingResponse(Json, Expected, Dimensions);
		}); Changed();
	});
	if (!Request->ProcessRequest()) { Request->OnProcessRequestComplete().Unbind(); Impl->Request.Reset(); Finish(TEXT("Embedding request could not start.")); return; }
	Changed();
}
void UProjectIndexManager::AcceptEmbeddingResponse(const FGuid& Lifetime, uint64 Generation, const FString& Response, bool bSuccess)
{
	check(IsInGameThread());
	if (Impl->bClosed || Lifetime != Impl->Lifetime || Generation != Impl->RequestGeneration || Impl->Task != FImpl::ETask::Embedding) return;
	if (!bSuccess) { Finish(TEXT("Embedding request failed.")); return; }
	Impl->Task = FImpl::ETask::Validating; Impl->Status.Phase = TEXT("Validating embedding response");
	Impl->EmbeddingFuture = Impl->Jobs.Submit<Idx::FEmbeddingResult>(Impl->Scope, [Json = Response, Expected = Impl->BatchCount, Dimensions = Impl->Admitted.Dimensions](const NeoStackNativeChat::FBackgroundJobCancellation&)
	{ return Idx::ValidateEmbeddingResponse(Json, Expected, Dimensions); }); Changed();
}
void UProjectIndexManager::StartPublication()
{
	Impl->Task = FImpl::ETask::Publishing; Impl->Status.Phase = TEXT("Saving and verifying the new index generation");
	Impl->Prepared->Data.BuiltAt = FDateTime::UtcNow().ToIso8601();
	Impl->Status.TotalChunks = Impl->Status.IndexedChunks = Impl->Prepared->Data.Chunks.Num();
	Impl->Status.EmbeddingModel = Impl->Admitted.Model; Impl->Status.EmbeddingDimensions = Impl->Admitted.Dimensions;
	Impl->Status.LastIndexedAt = Impl->Prepared->Data.BuiltAt;
	Impl->WriteFuture = Impl->Jobs.Submit<Idx::FIndexWriteResult>(Impl->Scope, [Root = Impl->Root, Prepared = MoveTemp(Impl->Prepared), Control = Impl->Control](const NeoStackNativeChat::FBackgroundJobCancellation& Cancel)
	{ return Idx::PublishIndex(Root, Prepared->Data, Prepared->PreviousRevision, [&] { return Cancel.IsCancelled() || Control->IsCancelled(); }, [&] { return Control->TryBeginCommit(); }); }); Changed();
}
bool UProjectIndexManager::Tick(float)
{
	check(IsInGameThread());
	if (Impl->bClosed) return false;
	const double Now = FPlatformTime::Seconds();
	using ETask = FImpl::ETask;
	const auto Fail = [this](const FString& Error) { Impl->Status = Impl->PriorStatus; Finish(Error); };
	if (Impl->Task == ETask::None && Impl->ReindexAt > 0 && Now >= Impl->ReindexAt)
	{
		Impl->ReindexAt = 0; FString Error;
		if (!RequestBuild(Error)) { Impl->Status.ErrorMessage = Error; Impl->Status.State = TEXT("error"); Changed(); }
	}
	else if (Impl->Task == ETask::Loading && Impl->InitialFuture.IsReady())
	{
		auto Result = Impl->InitialFuture.Consume();
		if (!Result) Fail(TEXT("Index loading was cancelled or the worker queue was unavailable."));
		else
		{
			Impl->Status = MoveTemp(Result->Status); Impl->IndexRevision = MoveTemp(Result->IndexRevision);
			Impl->View.bLoaded = Result->Settings.bSuccess; Impl->View.Error = Result->Settings.Error;
			if (Result->Settings.bSuccess) { Impl->Settings = MoveTemp(Result->Settings.Settings); Impl->View.Revision = MoveTemp(Result->Settings.Revision); Impl->UpdateSettingsView(); }
			const FString Error = Result->Settings.bSuccess ? Impl->Status.ErrorMessage : Result->Settings.Error;
			StartWatcher(); Finish(Error);
		}
	}
	else if (Impl->Task == ETask::Settings && Impl->SettingsFuture.IsReady())
	{
		auto Result = Impl->SettingsFuture.Consume();
		++Impl->View.SaveCompletionSerial; Impl->View.bLastSaveSucceeded = Result && Result->bSuccess;
		if (!Result || !Result->bSuccess) { Impl->View.Error = Result ? Result->Error : TEXT("Settings save was cancelled or unavailable."); Fail(Impl->View.Error); }
		else
		{
			Impl->Settings = MoveTemp(Result->Settings); Impl->View.Revision = MoveTemp(Result->Revision); Impl->View.Error.Reset(); Impl->UpdateSettingsView();
			Impl->Status = Impl->PriorStatus; StopWatcher(); StartWatcher(); Finish();
		}
	}
	else if (Impl->Task == ETask::Scanning && Impl->ScanFuture.IsReady())
	{
		auto Result = Impl->ScanFuture.Consume();
		if (!Result) Fail(TEXT("Source scan was cancelled or unavailable."));
		else
		{
			Impl->Scan = MakeShared<Idx::FScanResult, ESPMode::ThreadSafe>(MoveTemp(Result.GetValue()));
			if (!Impl->Scan->Error.IsEmpty()) { const FString Error = Impl->Scan->Error; Fail(Error); const bool Active = !Impl->bClosed && (Impl->Task != ETask::None || Impl->ReindexAt > 0); if (!Active) Impl->Ticker.Reset(); return Active; }
			Impl->Task = ETask::Classifying; Impl->ClassifyIndex = 0; Impl->RegistryDeadline = Now + 60.0;
			Impl->Status.SourceCount = Impl->Scan->Sources.Num(); Impl->Status.Phase = TEXT("Classifying Unreal asset metadata"); Changed();
		}
	}
	else if (Impl->Task == ETask::Classifying)
	{
		// Query individual on-disk packages on the game thread. GetAssets or
		// EnumerateAssets over a whole project first copies all matching assets.
		const double Deadline = Now + 0.002; int32 Count = 0, Queries = 0; bool Waiting = false;
		while (Impl->ClassifyIndex < Impl->Scan->Sources.Num() && Count++ < 4096 && Queries < 64 && FPlatformTime::Seconds() < Deadline)
		{
			auto& Source = Impl->Scan->Sources[Impl->ClassifyIndex];
			if (Source.Type == TEXT("unreal"))
			{
				++Queries;
				if (Impl->bFixture) { Source.Type.Reset(); ++Impl->ClassifyIndex; continue; }
				auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
				if (Registry.IsLoadingAssets()) { Waiting = true; break; }
				FString Relative = Source.DiskPath;
				FPaths::MakePathRelativeTo(Relative, *(Impl->ProjectDir / TEXT("Content/")));
				const FString Package = TEXT("/Game/") + FPaths::ChangeExtension(Relative, TEXT(""));
				TArray<FAssetData> Assets; Registry.GetAssetsByPackageName(FName(*Package), Assets, true);
				if (Assets.IsEmpty()) Source.Type = TEXT("unavailable");
				else
				{
					const FString Class = Assets[0].AssetClassPath.GetAssetName().ToString();
					Source.Type = Class == TEXT("World") ? TEXT("level") : Class.Contains(TEXT("Blueprint")) ? TEXT("blueprint") : TEXT("asset");
					const auto& Scope = Impl->Admitted.Scope;
					const bool Enabled = Source.Type == TEXT("level") ? Scope.bLevels : Source.Type == TEXT("blueprint") ? Scope.bBlueprints : Scope.bAssets;
					if (!Enabled) Source.Type.Reset(); else Source.Path = Package;
				}
			}
			++Impl->ClassifyIndex;
		}
		if (Waiting && Now >= Impl->RegistryDeadline) Fail(TEXT("Asset discovery is still running. Retry indexing when discovery finishes."));
		else if (Impl->ClassifyIndex == Impl->Scan->Sources.Num()) StartPreparation();
	}
	else if (Impl->Task == ETask::Preparing && Impl->PrepareFuture.IsReady())
	{
		auto Result = Impl->PrepareFuture.Consume();
		if (!Result) Fail(TEXT("Index preparation was cancelled or unavailable."));
		else
		{
			Impl->Prepared = MakeShared<Idx::FPrepareResult, ESPMode::ThreadSafe>(MoveTemp(Result.GetValue())); Impl->BatchStart = 0;
			if (!Impl->Prepared->Error.IsEmpty()) { const FString Error = Impl->Prepared->Error; Fail(Error); const bool Active = !Impl->bClosed && (Impl->Task != ETask::None || Impl->ReindexAt > 0); if (!Active) Impl->Ticker.Reset(); return Active; }
			Impl->Status.SourceCount = Impl->Prepared->SourceCount; Impl->Status.SkippedSources = Impl->Prepared->Skipped;
			Impl->Status.Breakdown = Impl->Prepared->Breakdown;
			Impl->Status.TotalChunks = Impl->Prepared->NeedsEmbedding.Num(); Impl->Status.IndexedChunks = 0; StartEmbeddingBatch();
		}
	}
	else if (Impl->Task == ETask::Embedding && Now >= Impl->RequestDeadline)
	{
		++Impl->RequestGeneration;
		if (Impl->Request) { Impl->Request->OnProcessRequestComplete().Unbind(); Impl->Request->CancelRequest(); Impl->Request.Reset(); }
		Fail(TEXT("Embedding request timed out. The previously published index was retained."));
	}
	else if (Impl->Task == ETask::Validating && Impl->EmbeddingFuture.IsReady())
	{
		auto Result = Impl->EmbeddingFuture.Consume();
		if (!Result || !Result->bSuccess) Fail(Result ? Result->Error : TEXT("Embedding validation was cancelled or unavailable."));
		else
		{
			const int32 Dimensions = Impl->Admitted.Dimensions;
			if (Result->Values.Num() != Impl->BatchCount * Dimensions) Fail(TEXT("Embedding response returned an inconsistent vector count."));
			else
			{
				// At most 32 x 16384 floats per tick (2 MiB), never a whole index.
				for (int32 I = 0; I < Impl->BatchCount; ++I)
				{
					const int32 Chunk = Impl->Prepared->NeedsEmbedding[Impl->BatchStart + I];
					FMemory::Memcpy(Impl->Prepared->Data.Embeddings.GetData() + static_cast<int64>(Chunk) * Dimensions, Result->Values.GetData() + I * Dimensions, Dimensions * sizeof(float));
				}
				Impl->BatchStart += Impl->BatchCount; Impl->Status.IndexedChunks = Impl->BatchStart; StartEmbeddingBatch();
			}
		}
	}
	else if ((Impl->Task == ETask::Publishing || Impl->Task == ETask::Clearing) && Impl->WriteFuture.IsReady())
	{
		const bool Clearing = Impl->Task == ETask::Clearing; auto Result = Impl->WriteFuture.Consume();
		if (!Result || (!Result->bSuccess && !Result->bCommitted)) { StartWatcher(); Fail(Result ? Result->Error : TEXT("Index storage operation was cancelled or unavailable.")); }
		else
		{
			Impl->IndexRevision = Result->Revision;
			if (Clearing) { Impl->Status = {}; Impl->bDirty = false; Impl->ReindexAt = 0; }
			else { Impl->Status.bHasIndex = true; Impl->Status.IndexSizeBytes = Result->SizeBytes; StartWatcher(); }
			// Final outcome is installed before the single observer notification.
			// A listener can start another operation; no old result writes follow it.
			Finish(Result->Error, true, Result->bSuccess);
		}
	}
	if (Impl->bClosed) return false;
	if ((Impl->Task == ETask::Scanning || Impl->Task == ETask::Preparing) && Now >= Impl->NextProgressUpdate)
	{
		const int32 Progress = Impl->Control->Processed.load(); Impl->NextProgressUpdate = Now + 0.1;
		if (Progress != Impl->LastProgress)
		{
			Impl->LastProgress = Progress;
			Impl->Status.Phase = Impl->Task == ETask::Scanning ? FString::Printf(TEXT("Scanning selected sources · %d files found"), Progress)
				: FString::Printf(TEXT("Reading and preparing source content · %d / %d files"), Progress, Impl->Control->Total.load()); Changed();
		}
	}
	const bool Active = Impl->Task != ETask::None || Impl->ReindexAt > 0;
	if (!Active) Impl->Ticker.Reset();
	return Active;
}
void UProjectIndexManager::StartWatcher()
{
	bool bAllowWatchers = !Impl->bFixture;
#if WITH_DEV_AUTOMATION_TESTS
	bAllowWatchers |= Impl->bFixtureWatchers;
#endif
	if (Impl->bClosed || !bAllowWatchers || !Impl->Settings.bAutoIndex || !Impl->Status.bHasIndex || !Impl->Watchers.IsEmpty()) return;
	auto* Watcher = FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher")).Get(); if (!Watcher) return;
	TArray<TPair<FString, uint32>> Directories;
	const auto& Scope = Impl->Settings.Scope;
	if (Scope.bAssets || Scope.bBlueprints || Scope.bLevels) Directories.Emplace(Impl->ProjectDir / TEXT("Content"), 0);
	if (Scope.bCppFiles) Directories.Emplace(Impl->ProjectDir / TEXT("Source"), 0);
	if (Scope.bConfig) Directories.Emplace(Impl->ProjectDir / TEXT("Config"), 0);
	if (Scope.bDocuments)
	{
		Directories.Emplace(Impl->ProjectDir, IDirectoryWatcher::WatchOptions::IgnoreChangesInSubtree);
		for (const TCHAR* Name : {TEXT("Docs"), TEXT("Documentation"), TEXT("Design"), TEXT("GDD"), TEXT("Notes"), TEXT("Wiki"), TEXT("Reference"), TEXT("Guides"), TEXT("Plugins")}) Directories.Emplace(Impl->ProjectDir / Name, 0);
	}
	for (const auto& Directory : Directories)
	{
		if (!IFileManager::Get().DirectoryExists(*Directory.Key)) continue;
		FDelegateHandle Handle;
		if (Watcher->RegisterDirectoryChangedCallback_Handle(Directory.Key, IDirectoryWatcher::FDirectoryChanged::CreateWeakLambda(this,
			[this](const TArray<FFileChangeData>& Changes)
			{
				for (const auto& Change : Changes)
				{
					FString Path = Change.Filename.Replace(TEXT("\\"), TEXT("/")).ToLower();
					bool Skip = false; for (const TCHAR* Dir : {TEXT("/saved/"), TEXT("/intermediate/"), TEXT("/binaries/"), TEXT("/node_modules/"), TEXT("/.git/"), TEXT("/build/"), TEXT("/dist/")}) Skip |= Path.Contains(Dir);
					if (!Skip) { OnWatchedChanges(); return; }
				}
			}), Handle, Directory.Value)) Impl->Watchers.Add(Directory.Key, Handle);
	}
}
void UProjectIndexManager::StopWatcher()
{
	if (auto* Module = FModuleManager::GetModulePtr<FDirectoryWatcherModule>(TEXT("DirectoryWatcher")))
		if (auto* Watcher = Module->Get()) for (const auto& Entry : Impl->Watchers) Watcher->UnregisterDirectoryChangedCallback_Handle(Entry.Key, Entry.Value);
	Impl->Watchers.Reset();
}
void UProjectIndexManager::OnWatchedChanges()
{
	if (Impl->bClosed || !Impl->Settings.bAutoIndex) return;
	Impl->bDirty = true;
	if (Impl->Task == FImpl::ETask::None) Impl->ReindexAt = FPlatformTime::Seconds() + 1.0;
	Wake();
}
FString UProjectIndexManager::GetSettingsJson() const
{
	const auto View = GetSettingsView(); auto Object = MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("provider"), View.Provider); Object->SetStringField(TEXT("endpointUrl"), View.EndpointUrl);
	Object->SetStringField(TEXT("model"), View.Model); Object->SetNumberField(TEXT("dimensions"), View.Dimensions);
	Object->SetBoolField(TEXT("autoIndex"), View.bAutoIndex); Object->SetBoolField(TEXT("hasApiKey"), View.bHasApiKey);
	Object->SetStringField(TEXT("apiKey"), View.bHasApiKey ? TEXT("••••••••") : TEXT(""));
	Object->SetStringField(TEXT("revision"), View.Revision); Object->SetNumberField(TEXT("saveCompletionSerial"), static_cast<double>(View.SaveCompletionSerial));
	Object->SetBoolField(TEXT("lastSaveSucceeded"), View.bLastSaveSucceeded);
	Object->SetBoolField(TEXT("bLastSaveSucceeded"), View.bLastSaveSucceeded);
	Object->SetBoolField(TEXT("hasOpenRouterKey"), View.bHasOpenRouterKey); Object->SetBoolField(TEXT("loaded"), View.bLoaded);
	Object->SetStringField(TEXT("error"), View.Error); auto Scope = MakeShared<FJsonObject>();
	Scope->SetBoolField(TEXT("blueprints"), View.Scope.bBlueprints); Scope->SetBoolField(TEXT("cppFiles"), View.Scope.bCppFiles);
	Scope->SetBoolField(TEXT("assets"), View.Scope.bAssets); Scope->SetBoolField(TEXT("levels"), View.Scope.bLevels);
	Scope->SetBoolField(TEXT("config"), View.Scope.bConfig); Scope->SetBoolField(TEXT("documents"), View.Scope.bDocuments); Object->SetObjectField(TEXT("scope"), Scope);
	return JsonText(Object);
}
FString UProjectIndexManager::GetStatusJson() const
{
	const auto Status = GetStatus(); auto Object = MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("state"), Status.State); Object->SetStringField(TEXT("phase"), Status.Phase); Object->SetStringField(TEXT("error"), Status.ErrorMessage);
	Object->SetStringField(TEXT("errorMessage"), Status.ErrorMessage);
	Object->SetNumberField(TEXT("totalChunks"), Status.TotalChunks); Object->SetNumberField(TEXT("indexedChunks"), Status.IndexedChunks);
	Object->SetNumberField(TEXT("indexSizeBytes"), Status.IndexSizeBytes); Object->SetStringField(TEXT("lastIndexedAt"), Status.LastIndexedAt);
	Object->SetStringField(TEXT("embeddingModel"), Status.EmbeddingModel); Object->SetNumberField(TEXT("embeddingDimensions"), Status.EmbeddingDimensions);
	Object->SetBoolField(TEXT("busy"), Status.bBusy); Object->SetBoolField(TEXT("canCancel"), Status.bCanCancel);
	Object->SetBoolField(TEXT("settingsPending"), Status.bSettingsPending); Object->SetBoolField(TEXT("hasIndex"), Status.bHasIndex);
	Object->SetNumberField(TEXT("operationSerial"), static_cast<double>(Status.OperationSerial)); Object->SetNumberField(TEXT("completionSerial"), static_cast<double>(Status.CompletionSerial));
	Object->SetBoolField(TEXT("lastOperationSucceeded"), Status.bLastOperationSucceeded);
	Object->SetNumberField(TEXT("actionSerial"), static_cast<double>(Impl->ActionSerial)); Object->SetBoolField(TEXT("lastActionAccepted"), Impl->bLastActionAccepted);
	Object->SetStringField(TEXT("actionError"), Impl->ActionError); Object->SetNumberField(TEXT("actionOperationSerial"), static_cast<double>(Impl->ActionOperationSerial));
	Object->SetNumberField(TEXT("sourceCount"), Status.SourceCount); Object->SetNumberField(TEXT("skippedSources"), Status.SkippedSources);
	auto Breakdown = MakeShared<FJsonObject>();
	Breakdown->SetNumberField(TEXT("blueprints"), Status.Breakdown.Blueprints); Breakdown->SetNumberField(TEXT("cppFiles"), Status.Breakdown.CppFiles);
	Breakdown->SetNumberField(TEXT("assets"), Status.Breakdown.Assets); Breakdown->SetNumberField(TEXT("levels"), Status.Breakdown.Levels);
	Breakdown->SetNumberField(TEXT("config"), Status.Breakdown.Config); Breakdown->SetNumberField(TEXT("documents"), Status.Breakdown.Documents);
	Object->SetObjectField(TEXT("breakdown"), Breakdown);
	return JsonText(Object);
}
void UProjectIndexManager::ApplyLegacy(Idx::FSettingsEdit Edit)
{
	FString Error; if (!ApplySettings(MoveTemp(Edit), Error))
	{
		++Impl->View.SaveCompletionSerial; Impl->View.bLastSaveSucceeded = false; Impl->View.Error = Error;
		Impl->Status.ErrorMessage = Error; if (!Impl->Status.bBusy) Impl->Status.State = TEXT("error"); Changed();
	}
}
void UProjectIndexManager::SetProvider(const FString& Value) { Idx::FSettingsEdit Edit; Edit.Values = GetSettingsView(); Edit.Values.Provider = Value; ApplyLegacy(MoveTemp(Edit)); }
void UProjectIndexManager::SetEndpointUrl(const FString& Value) { Idx::FSettingsEdit Edit; Edit.Values = GetSettingsView(); Edit.Values.EndpointUrl = Value; ApplyLegacy(MoveTemp(Edit)); }
void UProjectIndexManager::SetApiKey(const FString& Value) { Idx::FSettingsEdit Edit; Edit.Values = GetSettingsView(); Edit.KeyChange = Value.IsEmpty() ? Idx::EKeyChange::Clear : Idx::EKeyChange::Replace; Edit.NewKey = Value; ApplyLegacy(MoveTemp(Edit)); }
void UProjectIndexManager::SetModel(const FString& Value) { Idx::FSettingsEdit Edit; Edit.Values = GetSettingsView(); Edit.Values.Model = Value; ApplyLegacy(MoveTemp(Edit)); }
void UProjectIndexManager::SetDimensions(int32 Value) { Idx::FSettingsEdit Edit; Edit.Values = GetSettingsView(); Edit.Values.Dimensions = Value; ApplyLegacy(MoveTemp(Edit)); }
void UProjectIndexManager::SetAutoIndex(bool Value) { Idx::FSettingsEdit Edit; Edit.Values = GetSettingsView(); Edit.Values.bAutoIndex = Value; ApplyLegacy(MoveTemp(Edit)); }
void UProjectIndexManager::SetScopeEnabled(const FString& Key, bool Value)
{
	Idx::FSettingsEdit Edit; Edit.Values = GetSettingsView();
	if (Key == TEXT("blueprints")) Edit.Values.Scope.bBlueprints = Value;
	else if (Key == TEXT("cppFiles")) Edit.Values.Scope.bCppFiles = Value;
	else if (Key == TEXT("assets")) Edit.Values.Scope.bAssets = Value;
	else if (Key == TEXT("levels")) Edit.Values.Scope.bLevels = Value;
	else if (Key == TEXT("config")) Edit.Values.Scope.bConfig = Value;
	else if (Key == TEXT("documents")) Edit.Values.Scope.bDocuments = Value;
	else { ++Impl->View.SaveCompletionSerial; Impl->View.bLastSaveSucceeded = false; Impl->View.Error = TEXT("Unknown indexing scope."); Impl->Status.ErrorMessage = Impl->View.Error; if (!Impl->Status.bBusy) Impl->Status.State = TEXT("error"); Changed(); return; }
	ApplyLegacy(MoveTemp(Edit));
}
void UProjectIndexManager::StartIndexing()
{
	FString Error; const bool Accepted = RequestBuild(Error); ++Impl->ActionSerial; Impl->bLastActionAccepted = Accepted;
	Impl->ActionError = Error; Impl->ActionOperationSerial = Accepted ? Impl->OperationSerial : 0;
	if (!Accepted) { Impl->Status.ErrorMessage = Error; if (!Impl->Status.bBusy) Impl->Status.State = TEXT("error"); } Changed();
}
void UProjectIndexManager::ClearIndex()
{
	FString Error; const bool Accepted = RequestClear(Error); ++Impl->ActionSerial; Impl->bLastActionAccepted = Accepted;
	Impl->ActionError = Error; Impl->ActionOperationSerial = Accepted ? Impl->OperationSerial : 0;
	if (!Accepted) { Impl->Status.ErrorMessage = Error; if (!Impl->Status.bBusy) Impl->Status.State = TEXT("error"); } Changed();
}
FString UProjectIndexManager::Search(const FString&, int32)
{
	auto Object = MakeShared<FJsonObject>(); Object->SetStringField(TEXT("error"), TEXT("Project-index retrieval is not connected yet. This API does not perform a blocking embedding request.")); return JsonText(Object);
}
#if WITH_DEV_AUTOMATION_TESTS
void UProjectIndexManager::InitializeForTest(const FString& Root, const FString& Project) { StartService(Root, Project, true); }
void UProjectIndexManager::SetEmbeddingTransportForTest(FTestEmbeddingTransport Transport) { Impl->TestTransport = MoveTemp(Transport); }
void UProjectIndexManager::TickForTest()
{
	if (Impl->Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Impl->Ticker); Impl->Ticker.Reset();
	Tick(0);
	if (Impl->Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Impl->Ticker); Impl->Ticker.Reset();
}
int32 UProjectIndexManager::WatcherCountForTest() const { return Impl->Watchers.Num(); }
void UProjectIndexManager::EnableFixtureWatchersForTest() { check(Impl->bFixture); Impl->bFixtureWatchers = true; StartWatcher(); }
#endif
