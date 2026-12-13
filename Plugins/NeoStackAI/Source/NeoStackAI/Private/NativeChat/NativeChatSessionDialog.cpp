// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatSessionActions.h"
#include "NativeChat/NativeChatPreview.h"
#include "NativeChat/NativeChatSessionExport.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ACPAgentManager.h"
#include "ACPSessionManager.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "Chat/ChatSessionManager.h"
#include "Chat/ChatStore.h"
#include "NeoStackSessionMirror.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "InputCoreTypes.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStackNativeSessionActions"
namespace NeoStackNativeChat
{
namespace
{
class FSessionActionOperation;
TArray<TSharedPtr<FSessionActionOperation>> Operations;
TArray<TWeakPtr<SWindow>> ActionWindows;
DECLARE_DELEGATE_TwoParams(FOnActionViewChanged, const FNativeSessionActionResult&, bool /*Pending*/);

enum class EActionWork : uint8 { Metadata, Rename, DeleteLocal, ExportStart, ExportStoredPage, ExportRuntimePage, ExportFinish, Cleanup };
struct FActionWorkResult
{
	bool bSuccess = false;
	bool bHasMore = false;
	bool bHasStoredMetadata = false;
	bool bPublished = false;
	FString Error, NextCursor;
	FACPSessionMetadata Metadata;
	int32 NextIndex = INDEX_NONE;
	int32 Count = 0;
};

// A committed mutation outlives cancellation of its UI/job publication. The job
// queue may deliberately discard a canceled result after the database commits.
struct FActionMutationReceipt
{
	FCriticalSection Lock;
	TOptional<FActionWorkResult> Result;
	void Record(const FActionWorkResult& Value) { FScopeLock Guard(&Lock); Result = Value; }
	TOptional<FActionWorkResult> Read() { FScopeLock Guard(&Lock); return Result; }
};

bool IsBusy(const FString& Id)
{
	if (const auto* Active = FACPSessionManager::Get().GetActiveSession(Id))
		if (Active->bIsLoadingHistory || Active->CurrentStreamingMessageIndex != INDEX_NONE) return true;
	const auto Runtime = FRuntimeHostSessionBridge::Get().GetSessionState(Id);
	if (Runtime.IsSet() && (Runtime.GetValue() == EACPClientState::Prompting || Runtime.GetValue() == EACPClientState::Connecting || Runtime.GetValue() == EACPClientState::Initializing)) return true;
	if (const auto Gateway = FChatSessionManager::Get().FindSession(Id))
		return Gateway->GetState() == EChatSessionState::Streaming || Gateway->GetState() == EChatSessionState::ExecutingTools;
	return false;
}

class FSessionActionOperation : public TSharedFromThis<FSessionActionOperation>
{
public:
	FNativeSessionActionResult Result;
	FOnActionViewChanged ViewChanged;
	FOnNativeSessionActionComplete Completion;
	FACPSessionMetadata KnownMetadata;
	FString WorkingDirectory;
	bool bKnownSession = false;
	bool bPending = false;
	bool bDone = false;
	bool bClosed = false;

	~FSessionActionOperation() { Stop(); }
	void Start(const FString& NewTitle)
	{
		if (bPending || (bDone && Result.bSuccess)) return;
		++AttemptGeneration;
		MutationReceipt.Reset();
		if (bDone)
		{
			Scope.Reset(); bDone = false; bAborting = false; bUserCancelled = false;
			AbortError = FText(); Cursor.Reset(); NextIndex = INDEX_NONE;
			Export.Reset(); PendingPage.Reset(); Result.bCancelled = false;
			Operations.AddUnique(AsShared());
		}
		if (Result.Action == ENativeSessionAction::Rename && (NewTitle.TrimStartAndEnd().IsEmpty() || NewTitle.Len() > 200))
		{ Notice(LOCTEXT("Dialog5ff9e0cd74", "Enter a chat name between 1 and 200 characters.")); return; }
		for (const auto& Other : Operations)
			if (Other.Get() != this && Other->bPending && Other->Result.SessionId == Result.SessionId)
			{ Notice(LOCTEXT("Dialogc4a7b8ef98", "Another action is still finishing for this chat.")); return; }
		if (Result.Action == ENativeSessionAction::ExportMarkdown && IsBusy(Result.SessionId))
		{ Notice(LOCTEXT("Dialog913aa9b1a8", "Wait for this response or history load to finish, then export the complete chat.")); return; }
		if (Result.Action == ENativeSessionAction::Rename || Result.Action == ENativeSessionAction::Delete)
		{
			FString Error;
			if (!FACPSessionManager::Get().BeginSessionMutation(Result.SessionId, Error)) { Notice(Error); return; }
			bMutationReserved = true;
		}
		RenameTitle = NewTitle.TrimStartAndEnd();
		bPending = true;
		StartedAt = FPlatformTime::Seconds();
		if (Result.Action == ENativeSessionAction::ExportMarkdown)
		{
			FACPAgentManager::Get().OnAgentMessage.AddSP(this, &FSessionActionOperation::OnMessage);
			FACPAgentManager::Get().OnAgentPromptSent.AddSP(this, &FSessionActionOperation::OnPrompt);
			FACPSessionManager::Get().OnSessionClosed.AddSP(this, &FSessionActionOperation::OnSessionClosed);
		}
		Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FSessionActionOperation::Tick), 0.05f);
		Notice(LOCTEXT("Dialog7d0c2cb4b3", "Reading chat details…"));
		Work = EActionWork::Metadata;
		Future = GetBackgroundJobs().Submit<FActionWorkResult>(Scope,
			[Known = KnownMetadata, bKnown = bKnownSession](const FBackgroundJobCancellation& Cancel)
			{
				FActionWorkResult Out; Out.Metadata = Known;
				if (Cancel.IsCancelled()) return Out;
				Out.bHasStoredMetadata = FNeoStackChatStore::Get().LoadSession(Known.SessionId, Out.Metadata);
				Out.bSuccess = Out.bHasStoredMetadata || bKnown;
				if (!Out.bSuccess) Out.Error = LOCTEXT("ThisChatIsNoLongerAvailableRefreshTheChatListAndTryAgain866509", "This chat is no longer available. Refresh the chat list and try again.").ToString();
				return Out;
			});
	}

	void WindowClosed()
	{
		bClosed = true; ViewChanged.Unbind();
		if (bDone) return;
		if (!bPending) { Complete(false, LOCTEXT("Dialoga597681fd9", "Action cancelled."), true); return; }
		// Submitted rename/delete requests still reconcile the selected session.
		// Only read-only exports can be cancelled without an ambiguous mutation.
		if (Result.Action == ENativeSessionAction::ExportMarkdown) CancelExport(LOCTEXT("Dialog8016ab2ed7", "Export cancelled."), true);
	}
	void Shutdown()
	{
		Completion.Unbind(); ViewChanged.Unbind(); bDone = true;
		++AttemptGeneration;
		Scope.Cancel(); Stop();
	}
	void FinalizeShutdown()
	{
		// Background jobs are already joined; this never waits on the game thread.
		if (bPersistencePaused && MutationReceipt)
		{
			const auto Reply = MutationReceipt->Read();
			if (Reply.IsSet() && Reply->bSuccess)
			{
				if (Work == EActionWork::Rename)
				{ FACPSessionManager::Get().ApplyPersistedCustomTitle(Result.SessionId, RenameTitle); bStoreChanged = true; }
				else if (Work == EActionWork::DeleteLocal)
				{ FString Error; FACPSessionManager::Get().CompletePersistenceDeletion(Result.SessionId, Error); bStoreChanged = true; }
			}
		}
		ReleasePersistence();
		ReleaseMutation();
	}
#if WITH_DEV_AUTOMATION_TESTS
	bool ExerciseCompletionIsolationForTest()
	{
		AttemptGeneration = 2; bDone = bAborting = false;
		auto Page = MakeShared<FJsonObject>();
		RuntimePageReady(1, Page, FString());
		if (PendingPage) return false;
		RuntimePageReady(2, Page, FString());
		if (PendingPage != Page) return false;
		PendingPage.Reset(); bAborting = true;
		RuntimePageReady(2, Page, FString());
		if (PendingPage) return false;
		bAborting = false; ++AttemptGeneration; // a retry owns a fresh attempt
		RuntimePageReady(2, Page, FString());
		if (PendingPage) return false;
		Shutdown();
		RuntimePageReady(AttemptGeneration, Page, FString());
		return !PendingPage;
	}
	bool ExercisePublishedCleanupRejectionForTest(const TSharedRef<FNativeTranscriptExport, ESPMode::ThreadSafe>& Published)
	{
		Export = Published; Result.Action = ENativeSessionAction::ExportMarkdown;
		bPending = bAborting = bUserCancelled = true; Work = EActionWork::Cleanup;
		AbortError = LOCTEXT("Dialog8016ab2ed7", "Export cancelled.");
		TPromise<TOptional<FActionWorkResult>> Rejected;
		Future = Rejected.GetFuture(); Rejected.SetValue(TOptional<FActionWorkResult>());
		Tick(0);
		return bDone && Result.bSuccess && !Result.bCancelled && Result.SavedPath == Published->MarkdownPath;
	}
#endif

private:
	TSharedPtr<FActionMutationReceipt, ESPMode::ThreadSafe> MutationReceipt;
	bool bPersistencePaused = false;
	bool bStoreChanged = false;
	bool bMutationReserved = false;
	void ReleaseMutation()
	{
		if (!bMutationReserved) return;
		bMutationReserved = false; FACPSessionManager::Get().EndSessionMutation(Result.SessionId);
	}
	void ReleasePersistence()
	{
		if (!bPersistencePaused) return;
		bPersistencePaused = false;
		FACPSessionManager::Get().ReleasePersistenceBarrier(Result.SessionId, bStoreChanged);
		bStoreChanged = false;
	}
	void Stop()
	{
		if (Ticker.IsValid()) { FTSTicker::RemoveTicker(Ticker); Ticker.Reset(); }
		FACPAgentManager::Get().OnAgentMessage.RemoveAll(this);
		FACPAgentManager::Get().OnAgentPromptSent.RemoveAll(this);
		FACPSessionManager::Get().OnSessionClosed.RemoveAll(this);
	}
	void Notice(const FString& Text) { Notice(FText::FromString(Text.Left(1200))); }
	void Notice(const FText& Text)
	{
		Result.Message = Text;
		ViewChanged.ExecuteIfBound(Result, bPending);
	}
	void Complete(bool bSuccess, const FString& Text, bool bCancelled = false) { Complete(bSuccess, FText::FromString(Text.Left(1200)), bCancelled); }
	void Complete(bool bSuccess, const FText& Text, bool bCancelled = false)
	{
		if (bDone) return;
		bDone = true; bPending = false;
		ReleasePersistence();
		ReleaseMutation();
		Result.bSuccess = bSuccess; Result.bCancelled = bCancelled;
		Notice(Text); Stop();
		Completion.ExecuteIfBound(Result);
		// The caller/ticker retains a local shared reference through this return.
		Operations.RemoveAll([this](const auto& Value) { return Value.Get() == this; });
	}
	void OnMessage(const FString& Id, const FString&, const FACPSessionUpdate&)
	{ if (Id == Result.SessionId) CancelExport(LOCTEXT("Dialogce9b589d02", "This chat changed during export. Wait for the response to finish and try again.")); }
	void OnPrompt(const FString& Id, const FString&, const FString&)
	{ if (Id == Result.SessionId) CancelExport(LOCTEXT("Dialog3f0185d222", "A new response started during export. Export again when it finishes.")); }
	void OnSessionClosed(const FString& Id)
	{ if (Id == Result.SessionId) CancelExport(LOCTEXT("Dialogb60db78063", "This chat closed before export finished.")); }
	void CancelExport(const FText& Error, bool bCancelled = false)
	{
		if (bDone || bAborting || Result.Action != ENativeSessionAction::ExportMarkdown) return;
		bAborting = true; AbortError = Error; bUserCancelled = bCancelled;
		Scope.Cancel(); PendingPage.Reset();
		Notice(LOCTEXT("Dialog23533fa5b2", "Cancelling export…"));
	}
	void BeginCleanup(const FString& Error) { BeginCleanup(FText::FromString(Error.Left(1200))); }
	void BeginCleanup(const FText& Error)
	{
		bAborting = true;
		if (AbortError.IsEmpty()) AbortError = Error;
		Scope.Reset(); Work = EActionWork::Cleanup;
		Future = GetBackgroundJobs().Submit<FActionWorkResult>(Scope,
			[Data = Export](const FBackgroundJobCancellation&)
			{
				if (Data) DiscardTranscriptExport(*Data);
				FActionWorkResult Out; Out.bSuccess = true; Out.bPublished = Data && Data->bPublished; return Out;
			});
	}
	bool Tick(float)
	{
		if (bDone) return false;
		if (Result.Action == ENativeSessionAction::ExportMarkdown && !bAborting && FPlatformTime::Seconds() - StartedAt > 120)
			CancelExport(LOCTEXT("Dialogf916a15909", "The complete history took too long to read. Nothing was exported; try again."));
		if (bAborting && Work != EActionWork::Cleanup && (!Future.IsValid() || Future.IsReady()))
		{
			if (Future.IsValid()) { Future.Get(); Future = {}; }
			BeginCleanup(AbortError); return true;
		}
		if (PendingPage && !Future.IsValid())
		{
			Work = EActionWork::ExportRuntimePage;
			// The bridge callback finished in an earlier tick. Move the sole page
			// owner to the worker; JSON's default shared pointers are not atomic.
			Future = GetBackgroundJobs().Submit<FActionWorkResult>(Scope,
				[Data = Export, Page = MoveTemp(PendingPage)](const FBackgroundJobCancellation& Cancel)
				{
					FActionWorkResult Out;
					if (!Cancel.IsCancelled()) Out.bSuccess = AppendRuntimeExportPage(*Data, Page, Out.NextCursor, Out.Error);
					if (Cancel.IsCancelled()) DiscardTranscriptExport(*Data);
					Out.Count = Data->RecordsWritten; return Out;
				});
		}
		if (!Future.IsValid() || !Future.IsReady()) return true;
		auto Value = Future.Get(); Future = {};
		if (!Value.IsSet() && MutationReceipt) Value = MutationReceipt->Read();
		if (Work == EActionWork::Cleanup)
		{
			// A completed publish wins a cancellation arriving immediately after
			// its atomic file rename. Report the real saved result, not a false cancel.
			// The previous writer has finished before cleanup is submitted. Queue
			// refusal must not turn an already published export into a false cancel.
			if (Export && Export->bPublished)
			{ Result.SavedPath = Export->MarkdownPath; Complete(true, LOCTEXT("Dialog8820e617e1", "The full chat export finished before cancellation. The saved files are available.")); }
			else Complete(false, AbortError, bUserCancelled);
			return false;
		}
		if (!Value.IsSet())
		{
			const FText Error = LOCTEXT("TheBackgroundActionCouldNotFinishPleaseTryAgain82fcf1", "The background action could not finish. Please try again.");
			if (Export) BeginCleanup(Error); else Complete(false, Error);
			return !bDone;
		}
		FActionWorkResult Reply = MoveTemp(Value.GetValue());
		if (!Reply.bSuccess)
		{
			if (Export) BeginCleanup(Reply.Error); else Complete(false, Reply.Error);
			return !bDone;
		}
		switch (Work)
		{
		case EActionWork::Metadata: MetadataReady(Reply); break;
		case EActionWork::Rename:
			FACPSessionManager::Get().ApplyPersistedCustomTitle(Result.SessionId, RenameTitle);
			bStoreChanged = true;
			Complete(true, LOCTEXT("Dialog0e21d5f991", "Chat renamed.")); break;
		case EActionWork::DeleteLocal:
			if (bPersistencePaused)
			{
				FString Error;
				bStoreChanged = true;
				if (!FACPSessionManager::Get().CompletePersistenceDeletion(Result.SessionId, Error))
				{ Complete(false, Error); break; }
			}
			Complete(true, bRuntimeDeletion ? LOCTEXT("Dialoga62c2d340b", "Chat removed from local history. The runtime accepted the deletion request.") : LOCTEXT("Dialog9566e9fcb5", "Chat removed from local history.")); break;
		case EActionWork::ExportStart:
			if (bRuntimeExport) RequestRuntimePage(); else ReadStoredPage(); break;
		case EActionWork::ExportStoredPage:
			NextIndex = Reply.NextIndex;
			Notice(FText::Format(LOCTEXT("ExportingMessages", "Exporting full chat… {Count} messages saved"), FFormatNamedArguments{{TEXT("Count"), Reply.Count}}));
			if (Reply.bHasMore) ReadStoredPage(); else FinishExport(); break;
		case EActionWork::ExportRuntimePage:
			Notice(FText::Format(LOCTEXT("ExportingHistoryRecords", "Exporting full chat… {Count} history records saved"), FFormatNamedArguments{{TEXT("Count"), Reply.Count}}));
			if (Reply.NextCursor.IsEmpty()) FinishExport();
			else
			{
				if (!IsAdvancingRuntimeExportCursor(Cursor, Reply.NextCursor)) BeginCleanup(LOCTEXT("Dialog11f3de4593", "The history cursor did not advance. No incomplete export was published."));
				else { Cursor = Reply.NextCursor; RequestRuntimePage(); }
			}
			break;
		case EActionWork::ExportFinish:
			Result.SavedPath = Export->MarkdownPath;
			Complete(true, LOCTEXT("Dialog4c3027dfb8", "Full chat exported. Open the folder to view or copy the files.")); break;
		default: break;
		}
		return !bDone;
	}
	void MetadataReady(const FActionWorkResult& Reply)
	{
		KnownMetadata = Reply.Metadata;
		const bool NeedsBarrier = Result.Action == ENativeSessionAction::Rename || Result.Action == ENativeSessionAction::Delete
			|| (Result.Action == ENativeSessionAction::ExportMarkdown && FACPAgentManager::Get().IsChatGatewayAgent(KnownMetadata.AgentName));
		if (NeedsBarrier && FACPSessionManager::Get().GetActiveSession(Result.SessionId))
		{
			Notice(LOCTEXT("Dialogbef43be430", "Saving chat…"));
			const TWeakPtr<FSessionActionOperation> Weak = AsShared();
			FString Error;
			if (!FACPSessionManager::Get().RequestPersistenceBarrier(Result.SessionId,
				[Weak, Reply, Id = Result.SessionId, Generation = AttemptGeneration](bool bOk, const FString& Failure)
				{
					const auto Self = Weak.Pin();
					if (!Self || Self->bDone || Self->bAborting || Self->AttemptGeneration != Generation)
					{ if (bOk) FACPSessionManager::Get().ReleasePersistenceBarrier(Id, false); return; }
					if (!bOk) { Self->Complete(false, Failure); return; }
					Self->bPersistencePaused = true;
					// A successful exact checkpoint also creates the initial metadata row.
					// The earlier read may legitimately predate that first durable save.
					auto DurableReply = Reply; DurableReply.bHasStoredMetadata = true;
					Self->ExecuteMetadataAction(DurableReply);
				}, Error)) Complete(false, Error);
			return;
		}
		ExecuteMetadataAction(Reply);
	}
	void ExecuteMetadataAction(const FActionWorkResult& Reply)
	{
		const bool bGateway = FACPAgentManager::Get().IsChatGatewayAgent(KnownMetadata.AgentName);
		if (Result.Action == ENativeSessionAction::Rename)
		{
			Work = EActionWork::Rename; Notice(LOCTEXT("Dialogfabeaa2b5a", "Saving chat name…"));
			MutationReceipt = MakeShared<FActionMutationReceipt, ESPMode::ThreadSafe>();
			Future = GetBackgroundJobs().Submit<FActionWorkResult>(Scope,
				[Metadata = KnownMetadata, Title = RenameTitle, Receipt = MutationReceipt](const FBackgroundJobCancellation& Cancel)
				{
					FActionWorkResult Out;
					Out.bSuccess = !Cancel.IsCancelled() && FNeoStackChatStore::Get().RenameStoredSession(Metadata, Title);
					if (!Out.bSuccess) Out.Error = LOCTEXT("TheChatNameCouldNotBeSavedTheChatMayHaveBeenDeletedOrLoc1c78f8", "The chat name could not be saved. The chat may have been deleted, or local history may be unavailable.").ToString();
					Receipt->Record(Out);
					return Out;
				});
		}
		else if (Result.Action == ENativeSessionAction::Delete)
		{
			bRuntimeDeletion = !bGateway;
			Notice(LOCTEXT("Dialog9c80151a65", "Deleting chat…"));
			if (bGateway) DeleteConfirmed();
			else
			{
				TWeakPtr<FSessionActionOperation> Weak = AsShared();
				FRuntimeHostSessionBridge::Get().DeleteSessionAsync(Result.SessionId,
					[Weak, Generation = AttemptGeneration](bool bOk, const FString& Error)
					{
						if (auto Self = Weak.Pin())
						{
							if (Self->bDone || Self->AttemptGeneration != Generation) return;
							if (bOk) Self->DeleteConfirmed(); else Self->Complete(false, Error);
						}
					});
			}
		}
		else if (Result.Action == ENativeSessionAction::StopRemoteControl)
		{
			const bool bReleased = FNeoStackSessionMirror::Get().StopRemoteControl(Result.SessionId);
			Complete(bReleased, bReleased ? LOCTEXT("Dialogf70e2af9e4", "Remote control stopped in this editor.")
				: LOCTEXT("Dialoge91d78421a", "This chat is not currently controlled remotely."));
		}
		else if (Result.Action == ENativeSessionAction::TerminalCommand)
		{
			// Resolve at execution, not when the modeless dialog opened. A
			// reconnect may have replaced its provider ID while the store read ran.
			WorkingDirectory.Empty(); // Catalog CWD is not a current runtime guarantee.
			FString LiveAgent, LiveProviderId;
			if (FRuntimeHostSessionBridge::Get().GetLiveSessionIdentity(Result.SessionId, LiveAgent, LiveProviderId))
			{
				ApplyNativeTerminalIdentity(KnownMetadata, WorkingDirectory,
					{Result.SessionId, LiveAgent, LiveProviderId, FString()});
			}
			const bool bTerminalGateway = FACPAgentManager::Get().IsChatGatewayAgent(KnownMetadata.AgentName);
			FACPAgentConfig Config; FACPAgentManager::Get().GetAgentConfig(KnownMetadata.AgentName, Config);
			FString Error;
			const bool bOk = !bTerminalGateway && BuildNativeTerminalCommand(Config.RegistryId, KnownMetadata.AgentName, KnownMetadata.AgentSessionId, Result.Command, Error);
#if PLATFORM_WINDOWS
			const FText CommandHint = LOCTEXT("Dialog36c1ae994b", "Run this command in PowerShell in the chat's working folder. It uses the CLI's configured permissions. This is a snapshot; reopen this dialog after reconnecting the chat.");
#else
			const FText CommandHint = LOCTEXT("Dialog6ad07fb3e1", "Run this command in a shell in the chat's working folder. It uses the CLI's configured permissions. This is a snapshot; reopen this dialog after reconnecting the chat.");
#endif
			Complete(bOk, bOk ? CommandHint
				: bTerminalGateway ? LOCTEXT("Dialog08a73c5af8", "This chat provider does not have a terminal resume command.") : FText::FromString(Error));
		}
		else
		{
			if (IsBusy(Result.SessionId)) { Complete(false, LOCTEXT("Dialogce13a4abc3", "A response started. Wait for it to finish, then export.")); return; }
			bRuntimeExport = !bGateway;
			if (bGateway && !Reply.bHasStoredMetadata) { Complete(false, LOCTEXT("Dialog4ac4a444a8", "Saved history is unavailable for this chat.")); return; }
			Export = MakeShared<FNativeTranscriptExport, ESPMode::ThreadSafe>();
			Work = EActionWork::ExportStart; Notice(LOCTEXT("Dialog3849499c8d", "Preparing complete history export…"));
			Future = GetBackgroundJobs().Submit<FActionWorkResult>(Scope,
				[Data = Export, Metadata = KnownMetadata](const FBackgroundJobCancellation& Cancel)
				{
					FActionWorkResult Out;
					if (!Cancel.IsCancelled()) Out.bSuccess = StartTranscriptExport(*Data, Metadata, Out.Error);
					if (Cancel.IsCancelled()) DiscardTranscriptExport(*Data);
					return Out;
				});
		}
	}
	void DeleteConfirmed()
	{
		// Stop local publishers before the tombstone is written; otherwise a
		// final streaming callback could upsert and resurrect the saved row.
		FChatSessionManager::Get().CloseSession(Result.SessionId);
		// Active producer state remains until the durable tombstone succeeds.
		if (!bPersistencePaused) FACPSessionManager::Get().CloseSession(Result.SessionId);
		FACPAgentManager::Get().UnregisterSession(Result.SessionId);
		Work = EActionWork::DeleteLocal;
		MutationReceipt = MakeShared<FActionMutationReceipt, ESPMode::ThreadSafe>();
		Future = GetBackgroundJobs().Submit<FActionWorkResult>(Scope,
			[Id = Result.SessionId, Receipt = MutationReceipt](const FBackgroundJobCancellation& Cancel)
			{
				FActionWorkResult Out;
				Out.bSuccess = !Cancel.IsCancelled() && FNeoStackChatStore::Get().MarkSessionDeleted(Id);
				if (!Out.bSuccess) Out.Error = LOCTEXT("TheChatIsClosedButItsLocalSavedCopyCouldNotBeRemovedRetr8b4ac8", "The chat is closed, but its local saved copy could not be removed. Retry deletion when local history is available.").ToString();
				Receipt->Record(Out);
				return Out;
			});
	}
	void ReadStoredPage()
	{
		Work = EActionWork::ExportStoredPage;
		Future = GetBackgroundJobs().Submit<FActionWorkResult>(Scope,
			[Data = Export, Id = Result.SessionId, After = NextIndex](const FBackgroundJobCancellation& Cancel)
			{
				FActionWorkResult Out;
				FNeoStackStoredMessagePage Page;
				if (Cancel.IsCancelled()) { DiscardTranscriptExport(*Data); return Out; }
				if (!FNeoStackChatStore::Get().LoadMessagesAfter(Id, After, 100, Page)) Out.Error = LOCTEXT("ASavedHistoryPageCouldNotBeReadNothingWasExported035cfa", "A saved history page could not be read. Nothing was exported.").ToString();
				else if (ValidateStoredExportPage(Page, After, Out.Error))
				{
					TArray<FACPChatMessage> Messages;
					for (auto& Stored : Page.Messages) Messages.Add(MoveTemp(Stored.Message));
					if (Out.Error.IsEmpty()) Out.bSuccess = AppendStoredExportPage(*Data, Id, Messages, Out.Error);
					Out.bHasMore = Page.bHasNewer; Out.NextIndex = Page.NextAfterIndex; Out.Count = Data->MessagesWritten;
				}
				if (Cancel.IsCancelled()) DiscardTranscriptExport(*Data);
				return Out;
			});
	}
	void RequestRuntimePage()
	{
		TWeakPtr<FSessionActionOperation> Weak = AsShared();
		FRuntimeHostSessionBridge::Get().LoadSessionPage(Result.SessionId, Cursor, 128,
			[Weak, Generation = AttemptGeneration](TSharedPtr<FJsonObject> Page, const FString& Error)
			{
				if (auto Self = Weak.Pin())
				{
					Self->RuntimePageReady(Generation, MoveTemp(Page), Error);
				}
			});
	}
	void RuntimePageReady(uint64 Generation, TSharedPtr<FJsonObject> Page, const FString& Error)
	{
		if (bDone || bAborting || AttemptGeneration != Generation) return;
		if (!Page) BeginCleanup(Error);
		else PendingPage = MoveTemp(Page);
	}
	void FinishExport()
	{
		Work = EActionWork::ExportFinish;
		Future = GetBackgroundJobs().Submit<FActionWorkResult>(Scope,
			[Data = Export, Metadata = KnownMetadata, bRuntime = bRuntimeExport](const FBackgroundJobCancellation& Cancel)
			{
				FActionWorkResult Out;
				if (!bRuntime)
				{
					if (!ValidateStoredExportCompletion(FNeoStackChatStore::Get(), Metadata, Data->MessagesWritten, Out.Error)) return Out;
				}
				if (!Cancel.IsCancelled()) Out.bSuccess = FinishTranscriptExport(*Data, bRuntime, Out.Error);
				if (Cancel.IsCancelled()) DiscardTranscriptExport(*Data);
				return Out;
			});
	}

	FBackgroundJobScope Scope;
	TFuture<TOptional<FActionWorkResult>> Future;
	FTSTicker::FDelegateHandle Ticker;
	EActionWork Work = EActionWork::Metadata;
	TSharedPtr<FNativeTranscriptExport, ESPMode::ThreadSafe> Export;
	TSharedPtr<FJsonObject> PendingPage;
	FString RenameTitle, Cursor; FText AbortError;
	int32 NextIndex = INDEX_NONE;
	double StartedAt = 0;
	uint64 AttemptGeneration = 0;
	bool bRuntimeExport = false, bRuntimeDeletion = false, bAborting = false, bUserCancelled = false;
};

FText ActionTitle(ENativeSessionAction Action)
{
	switch (Action)
	{
	case ENativeSessionAction::Rename: return LOCTEXT("Rename", "Rename chat");
	case ENativeSessionAction::Delete: return LOCTEXT("Delete", "Delete chat");
	case ENativeSessionAction::ExportMarkdown: return LOCTEXT("Export", "Export full chat");
	case ENativeSessionAction::TerminalCommand: return LOCTEXT("Terminal", "Continue in terminal");
	default: return LOCTEXT("Remote", "Stop remote control");
	}
}

class SNativeSessionActionDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeSessionActionDialog) {} SLATE_END_ARGS()
	void Construct(const FArguments&, TSharedRef<FSessionActionOperation> InOperation)
	{
		Operation = InOperation;
		const auto& Style = FNativeChatStyle::Get();
		const auto Action = Operation->Result.Action;
		const FText Description = Action == ENativeSessionAction::Delete
			? LOCTEXT("DeleteDescription", "Delete this chat from this device? Its saved history will be removed and any running response will stop.")
			: Action == ENativeSessionAction::ExportMarkdown ? LOCTEXT("ExportDescription", "Save the entire conversation as Markdown in Saved/NeoStackAI/Exports. Images and complete runtime records are included alongside it.")
			: Action == ENativeSessionAction::TerminalCommand ? LOCTEXT("TerminalDescription", "Resume with the agent’s own CLI. Copy the command, or open it in a new terminal and press Enter when ready.")
			: Action == ENativeSessionAction::StopRemoteControl ? LOCTEXT("RemoteDescription", "Release remote control of this chat in this editor.")
			: LOCTEXT("RenameDescription", "Choose a short name so this chat is easy to find.");
		ChildSlot[SNew(SBorder).BorderImage(&Style.Panel).Padding(16)
		[SNew(SBox).WidthOverride(440)
		[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(Operation->KnownMetadata.Title.Left(200))).Font(Style.StrongFont).WrapTextAt(440)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8)[SNew(STextBlock).Text(Description).Font(Style.BodyFont).WrapTextAt(440)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,4)
		[SAssignNew(Name, SEditableTextBox).Text(FText::FromString(Operation->KnownMetadata.Title)).Font(Style.BodyFont)
			.Visibility(Action == ENativeSessionAction::Rename ? EVisibility::Visible : EVisibility::Collapsed)
			.SelectAllTextWhenFocused(true).ClearKeyboardFocusOnCommit(false)
			.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type Type) { if (Type == ETextCommit::OnEnter) Submit(); })]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,4)
		[SNew(SBox).MaxDesiredHeight(120)
		[SAssignNew(CommandBox, SMultiLineEditableTextBox).IsReadOnly(true).Font(Style.CodeFont).WrapTextAt(420)
			.Visibility(EVisibility::Collapsed)]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8)[SAssignNew(Status, STextBlock).Font(Style.BodyFont).WrapTextAt(440)]
		+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Path, STextBlock).Font(Style.LabelFont).WrapTextAt(440)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)
		[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1)
		[SAssignNew(Primary, SButton).ContentPadding(FMargin(10,5)).HAlign(HAlign_Center)
			.OnClicked(this, &SNativeSessionActionDialog::Submit)
			[SAssignNew(PrimaryLabel, STextBlock).Text(ActionTitle(Action)).Font(Style.BodyFont)]]
		+ SHorizontalBox::Slot().AutoWidth().Padding(8,0,0,0)
		[SNew(SButton).ContentPadding(FMargin(10,5))
			.Visibility_Lambda([this] { return Operation->bDone && Operation->Result.bSuccess && !Operation->Result.Command.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
			.OnClicked_Lambda([this]
			{
				if (OpenNativeTerminalCommand(Operation->Result.Command, Operation->WorkingDirectory))
				{ if (const auto Current = Window.Pin()) Current->RequestDestroyWindow(); }
				else { Status->SetText(LOCTEXT("TerminalUnavailable", "The terminal could not be opened. You can still copy this command.")); Wake.Request(); }
				return FReply::Handled();
			})[SNew(STextBlock).Text(LOCTEXT("OpenTerminal", "Open in terminal")).Font(Style.BodyFont)]]
		+ SHorizontalBox::Slot().AutoWidth().Padding(8,0,0,0)
		[SAssignNew(Close, SButton).ContentPadding(FMargin(10,5))
			.OnClicked_Lambda([this] { if (auto Current = Window.Pin()) Current->RequestDestroyWindow(); return FReply::Handled(); })
			[SAssignNew(CloseLabel, STextBlock).Text(LOCTEXT("Cancel", "Cancel")).Font(Style.BodyFont)]]
		]]]];
		Operation->ViewChanged = FOnActionViewChanged::CreateSP(this, &SNativeSessionActionDialog::Update);
	}
	void SetWindow(const TSharedRef<SWindow>& InWindow)
	{
		Window = InWindow;
		if (Operation->Result.Action == ENativeSessionAction::Rename) FSlateApplication::Get().SetKeyboardFocus(Name, EFocusCause::SetDirectly);
		if (Operation->Result.Action == ENativeSessionAction::TerminalCommand) Operation->Start(FString());
	}
	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override
	{
		if (Event.GetKey() == EKeys::Escape)
		{ if (auto Current = Window.Pin()) Current->RequestDestroyWindow(); return FReply::Handled(); }
		return SCompoundWidget::OnKeyDown(Geometry, Event);
	}
	void OnClosed(const TSharedRef<SWindow>&)
	{
		Wake.Stop();
		if (auto Timer = PendingWake.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
		PendingWake.Reset(); Operation->WindowClosed();
	}
private:
	FReply Submit()
	{
		if (Operation->bDone && Operation->Result.bSuccess)
		{
			if (!Operation->Result.SavedPath.IsEmpty()) FPlatformProcess::ExploreFolder(*FPaths::GetPath(Operation->Result.SavedPath));
			else if (!Operation->Result.Command.IsEmpty())
			{ FPlatformApplicationMisc::ClipboardCopy(*Operation->Result.Command); Status->SetText(LOCTEXT("Copied", "Command copied.")); Wake.Request(); }
		}
		else Operation->Start(Name->GetText().ToString());
		return FReply::Handled();
	}
	void Update(const FNativeSessionActionResult& Result, bool bPending)
	{
		Wake.Request(); Status->SetText(Result.Message);
		if (bPending && !PendingWake.IsValid()) PendingWake = RegisterActiveTimer(0.1f, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeSessionActionDialog::KeepPendingAwake));
		Name->SetIsReadOnly(bPending || (Operation->bDone && Result.bSuccess));
		Primary->SetEnabled(!bPending && (!Operation->bDone || !Result.bSuccess || !Result.Command.IsEmpty() || !Result.SavedPath.IsEmpty()));
		PrimaryLabel->SetText(Operation->bDone && !Result.bSuccess ? LOCTEXT("Retry", "Retry") : ActionTitle(Operation->Result.Action));
		if (!Result.Command.IsEmpty())
		{
			CommandBox->SetText(FText::FromString(Result.Command)); CommandBox->SetVisibility(EVisibility::Visible);
			PrimaryLabel->SetText(LOCTEXT("Copy", "Copy command"));
			Path->SetText((Operation->WorkingDirectory.IsEmpty() ? LOCTEXT("WorkingFolderWasNotProvidedByTheRuntime8ad43b", "Working folder was not provided by the runtime.") : FText::Format(LOCTEXT("WorkingFolder", "Working folder: {Path}"), FFormatNamedArguments{{TEXT("Path"), FText::FromString(Operation->WorkingDirectory)}})));
		}
		if (!Result.SavedPath.IsEmpty())
		{
			PrimaryLabel->SetText(LOCTEXT("OpenFolder", "Open export folder"));
			Path->SetText(FText::FromString(Result.SavedPath));
		}
		CloseLabel->SetText(bPending && Operation->Result.Action != ENativeSessionAction::ExportMarkdown
			? LOCTEXT("Hide", "Hide") : Operation->bDone ? LOCTEXT("Close", "Close") : LOCTEXT("Cancel", "Cancel"));
	}
	EActiveTimerReturnType KeepPendingAwake(double, float)
	{
		if (Operation->bPending) return EActiveTimerReturnType::Continue;
		PendingWake.Reset(); return EActiveTimerReturnType::Stop;
	}
	TSharedPtr<FSessionActionOperation> Operation;
	TWeakPtr<SWindow> Window;
	TSharedPtr<SEditableTextBox> Name;
	TSharedPtr<SMultiLineEditableTextBox> CommandBox;
	TSharedPtr<STextBlock> Status, Path, PrimaryLabel, CloseLabel;
	TSharedPtr<SButton> Primary, Close;
	TWeakPtr<FActiveTimerHandle> PendingWake;
	FNativeSettingsWake Wake{*this};
};
}

#if WITH_DEV_AUTOMATION_TESTS
bool ExerciseNativeSessionActionCompletionIsolationForTest()
{
	return MakeShared<FSessionActionOperation>()->ExerciseCompletionIsolationForTest();
}
bool ExerciseNativeMutationReceiptCancellationForTest(TFunction<bool()> Mutation)
{
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 2)) return false;
	FBackgroundJobScope Scope;
	FEvent* Committed = FPlatformProcess::GetSynchEventFromPool(true);
	FEvent* Publish = FPlatformProcess::GetSynchEventFromPool(true);
	const auto Receipt = MakeShared<FActionMutationReceipt, ESPMode::ThreadSafe>();
	auto Future = Jobs.Submit<FActionWorkResult>(Scope, [Receipt, Committed, Publish, Mutation = MoveTemp(Mutation)](const FBackgroundJobCancellation&)
	{
		FActionWorkResult Result; Result.bSuccess = Mutation(); Receipt->Record(Result);
		Committed->Trigger(); Publish->Wait(5000); return Result;
	});
	const bool ReachedCommit = Committed->Wait(5000);
	Scope.Cancel(); Publish->Trigger(); Jobs.Shutdown();
	const auto Outcome = Receipt->Read();
	const bool Preserved = ReachedCommit && Future.IsReady() && !Future.Get().IsSet() && Outcome.IsSet() && Outcome->bSuccess;
	FPlatformProcess::ReturnSynchEventToPool(Committed); FPlatformProcess::ReturnSynchEventToPool(Publish);
	return Preserved;
}
bool ExerciseNativePublishedCleanupRejectionForTest(const TSharedRef<FNativeTranscriptExport, ESPMode::ThreadSafe>& Published)
{
	return MakeShared<FSessionActionOperation>()->ExercisePublishedCleanupRejectionForTest(Published);
}
#endif

void OpenNativeSessionAction(ENativeSessionAction Action, const FString& SessionId, const FString& Title,
	const TSharedRef<SWidget>& Parent, FOnNativeSessionActionComplete Completion)
{
	check(IsInGameThread());
	auto Operation = MakeShared<FSessionActionOperation>();
	Operation->Result.Action = Action; Operation->Result.SessionId = SessionId; Operation->Completion = MoveTemp(Completion);
	Operation->KnownMetadata.SessionId = SessionId; Operation->KnownMetadata.Title = Title;
	Operation->KnownMetadata.CreatedAt = Operation->KnownMetadata.LastModifiedAt = FDateTime::Now();
	Operation->WorkingDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	if (const auto* Active = FACPSessionManager::Get().GetActiveSession(SessionId))
	{ Operation->KnownMetadata = Active->Metadata; Operation->bKnownSession = true; }
	for (const auto& Chat : FRuntimeHostSessionBridge::Get().GetCachedChats())
	{
		if (Chat.SessionId != SessionId) continue;
		Operation->bKnownSession = true;
		Operation->KnownMetadata.AgentName = Chat.AgentName;
		if (!Chat.ProviderSessionId.IsEmpty()) Operation->KnownMetadata.AgentSessionId = Chat.ProviderSessionId;
		if (!Chat.Cwd.IsEmpty()) Operation->WorkingDirectory = Chat.Cwd;
		break;
	}
	// The visible catalog title can be newer than the active session's metadata.
	if (!Title.IsEmpty()) Operation->KnownMetadata.Title = Title;
	Operations.Add(Operation);
	auto Dialog = SNew(SNativeSessionActionDialog, Operation);
	auto& App = FSlateApplication::Get();
	const auto ParentWindow = App.FindWidgetWindow(Parent);
	auto Window = SNew(SWindow).Title(ActionTitle(Action)).SizingRule(ESizingRule::Autosized)
		.AutoCenter(ParentWindow ? EAutoCenter::None : EAutoCenter::PreferredWorkArea)
		.ScreenPosition(ParentWindow ? FVector2D(ParentWindow->GetPositionInScreen()) : FVector2D::ZeroVector)
		.SupportsMaximize(false).SupportsMinimize(false)[Dialog];
	Window->SetOnWindowClosed(FOnWindowClosed::CreateSP(Dialog, &SNativeSessionActionDialog::OnClosed));
	ActionWindows.RemoveAll([](const auto& Value) { return !Value.IsValid(); });
	ActionWindows.Add(Window);
	if (ParentWindow)
	{
		// Size and position before showing: avoid a visible jump from the monitor center.
		App.AddWindowAsNativeChild(Window, ParentWindow.ToSharedRef(), false);
		Window->SlatePrepass(App.GetApplicationScale() * Window->GetDPIScaleFactor());
		const FVector2D Size = Window->GetDesiredSizeDesktopPixels();
		const FVector2D Center = FVector2D(ParentWindow->GetPositionInScreen()) + FVector2D(ParentWindow->GetSizeInScreen()) * 0.5;
		const FSlateRect WorkArea = App.GetWorkArea(FSlateRect(Center, Center + FVector2D(1, 1)));
		FVector2D Position = Center - Size * 0.5;
		Position.X = FMath::Clamp(Position.X, double(WorkArea.Left), FMath::Max(double(WorkArea.Left), double(WorkArea.Right) - Size.X));
		Position.Y = FMath::Clamp(Position.Y, double(WorkArea.Top), FMath::Max(double(WorkArea.Top), double(WorkArea.Bottom) - Size.Y));
		Window->ReshapeWindow(Position, Size);
		Window->ShowWindow();
		Window->BringToFront();
	}
	else App.AddWindow(Window);
	Dialog->SetWindow(Window);
}

void ShutdownNativeSessionActions()
{
	check(IsInGameThread());
	for (const auto& Operation : Operations) Operation->Shutdown();
	for (const auto& Weak : ActionWindows)
		if (auto Window = Weak.Pin())
		{
			Window->SetOnWindowClosed(FOnWindowClosed());
			Window->SetContent(SNullWidget::NullWidget);
			Window->RequestDestroyWindow();
		}
	ActionWindows.Reset();
}
void FinalizeNativeSessionActionsShutdown()
{
	check(IsInGameThread());
	for (const auto& Operation : Operations) Operation->FinalizeShutdown();
	Operations.Reset();
}
}
#undef LOCTEXT_NAMESPACE
