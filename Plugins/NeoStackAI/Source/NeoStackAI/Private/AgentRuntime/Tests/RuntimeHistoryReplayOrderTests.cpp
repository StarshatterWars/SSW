// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Async/TaskGraphInterfaces.h"
#include "AgentRuntime/ReplayProjectionWorker.h"
#include "ACPSessionManager.h"
#include "AgentService.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentRuntime/ACPSessionUpdateProcessor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeHistoryReplayOrderTest, "NeoStack.Runtime.HistoryReplayOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeHistoryReplayOrderTest::RunTest(const FString&)
{
	// Use the production replay dispatcher and service reducer with private,
	// in-memory sessions. No provider, singleton delegates, or SQLite fixture rows.
	FACPSessionManager Sessions(false);
	FAgentService Service;
	ON_SCOPE_EXIT
	{
		// AddUserMessage/FinishMessage enqueue legacy notifications capturing the
		// manager. Drain those while this isolated fixture is still alive.
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	};
	const FString Id = TEXT("runtime-replay-order-fixture");
	FACPActiveSession Cached;
	Cached.Metadata.SessionId = Id;
	Cached.bIsLoadingHistory = true;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		FACPChatMessage Message;
		Message.Role = Index % 2 == 0 ? EACPMessageRole::User : EACPMessageRole::Assistant;
		FACPContentBlock Text; Text.Text = FString::Printf(TEXT("cached-%d"), Index);
		Message.ContentBlocks.Add(MoveTemp(Text));
		Cached.Messages.Add(MoveTemp(Message));
	}
	const FGuid CachedFirstId = Cached.Messages[0].MessageId;
	Sessions.ActiveSessions.Add(Id, MoveTemp(Cached));
	Service.StreamingMessageIndices.Add(Id, 1); // Stale index from the cached collection.
	FRuntimeHostSessionBridge::FBridgeSession Replay;
	Replay.bReplaying = true;
	int32 Starts = 0, Finishes = 0;
	const auto Emit = [&](const FACPSessionUpdate& Update)
	{
		if (Update.UpdateType == EACPUpdateType::HistoryReplayStarted) ++Starts;
		if (Update.UpdateType == EACPUpdateType::HistoryReplayFinished)
		{
			++Finishes;
			TestTrue(TEXT("Final replay message finishes before loading is cleared"), Sessions.GetActiveSession(Id)->bIsLoadingHistory);
		}
		Service.ApplySessionUpdate(Sessions, Id, Update);
	};
	const auto Dispatch = [&](const FACPSessionUpdate& Update)
	{
		FRuntimeHostSessionBridge::DispatchReplayUpdate(Replay, Update, Emit);
	};
	FACPSessionUpdate Usage; Usage.UpdateType = EACPUpdateType::UsageUpdate;
	Dispatch(Usage);
	FACPSessionUpdate EmptyText; EmptyText.UpdateType = EACPUpdateType::AgentMessageChunk;
	Dispatch(EmptyText);
	FRuntimeHostSessionBridge::FinishReplayUpdates(Replay, Emit);
	TestEqual(TEXT("Empty or failed first fetch does not begin replacement"), Starts, 0);
	TestEqual(TEXT("Empty replay preserves cached rows"), Sessions.GetSessionMessageCount(Id), 4);
	TestEqual(TEXT("Empty replay preserves cached identity"), Sessions.GetActiveSession(Id)->Messages[0].MessageId, CachedFirstId);
	TestEqual(TEXT("Empty replay sends no spurious terminal event"), Finishes, 0);

	Replay.bReplaying = true;
	const auto Prompt = [&](const FString& Text)
	{
		const auto Block = MakeShared<FJsonObject>();
		Block->SetStringField(TEXT("type"), TEXT("text"));
		Block->SetStringField(TEXT("text"), Text);
		const auto Payload = MakeShared<FJsonObject>();
		Payload->SetArrayField(TEXT("content"), {MakeShared<FJsonValueObject>(Block)});
		FACPSessionUpdate User;
		User.UpdateType = EACPUpdateType::UserMessageChunk;
		User.TextChunk = FRuntimeHostSessionBridge::ReadReplayPrompt(Payload);
		Dispatch(User);
	};
	const auto ToolAndAnswer = [&](const FString& ToolId, const FString& Text)
	{
		FACPSessionUpdate Tool;
		Tool.UpdateType = EACPUpdateType::ToolCall; Tool.ToolCallId = ToolId; Tool.ToolName = TEXT("AskUserQuestion");
		Tool.ToolCallKind = TEXT("other"); Tool.ToolCallStatus = TEXT("in_progress");
		Dispatch(Tool);
		Tool.UpdateType = EACPUpdateType::ToolCallUpdate; Tool.ToolResult = TEXT("answered"); Tool.bToolSuccess = true;
		Tool.ToolCallStatus = TEXT("completed");
		Dispatch(Tool);
		FACPSessionUpdate Answer;
		Answer.UpdateType = EACPUpdateType::AgentMessageChunk; Answer.TextChunk = Text;
		Dispatch(Answer);
	};
	Prompt(TEXT("First question"));
	TestEqual(TEXT("First content replaces cached rows before appending"), Sessions.GetSessionMessageCount(Id), 1);
	ToolAndAnswer(TEXT("tool-1"), TEXT("No answer"));
	Prompt(TEXT("Second question"));
	TestFalse(TEXT("Next prompt finalizes the previous assistant"), Sessions.GetActiveSession(Id)->Messages[1].bIsStreaming);
	ToolAndAnswer(TEXT("tool-2"), TEXT("Blue"));
	FRuntimeHostSessionBridge::FinishReplayUpdates(Replay, Emit);
	FRuntimeHostSessionBridge::FinishReplayUpdates(Replay, Emit);
	TestEqual(TEXT("Pages replace cached history exactly once"), Starts, 1);
	TestEqual(TEXT("Replay completion is emitted once"), Finishes, 1);
	TestFalse(TEXT("Completion ends replay mode"), Replay.bReplaying);
	TestEqual(TEXT("Two complete turns have no duplicated cached rows"), Sessions.GetSessionMessageCount(Id), 4);
	const FACPActiveSession* Rebuilt = Sessions.GetActiveSession(Id);
	if (Rebuilt->Messages.Num() != 4) return false;
	for (int32 Index = 0; Index < 4; ++Index)
		TestEqual(TEXT("User and assistant turns stay interleaved"), Rebuilt->Messages[Index].Role,
			Index % 2 == 0 ? EACPMessageRole::User : EACPMessageRole::Assistant);
	TestEqual(TEXT("First user precedes its answer"), Rebuilt->Messages[0].ContentBlocks[0].Text, FString(TEXT("First question")));
	TestEqual(TEXT("Second user precedes its answer"), Rebuilt->Messages[2].ContentBlocks[0].Text, FString(TEXT("Second question")));
	TestEqual(TEXT("First tool stays in first assistant"), Rebuilt->Messages[1].ContentBlocks[0].ToolCallId, FString(TEXT("tool-1")));
	TestEqual(TEXT("Live/replayed call retains ACP kind"), Rebuilt->Messages[1].ContentBlocks[0].ToolCallKind, FString(TEXT("other")));
	TestEqual(TEXT("Result retains completed ACP state"), Rebuilt->Messages[1].ContentBlocks[1].ToolCallStatus, FString(TEXT("completed")));
	TestEqual(TEXT("Second tool stays in second assistant"), Rebuilt->Messages[3].ContentBlocks[0].ToolCallId, FString(TEXT("tool-2")));
	TestEqual(TEXT("First answer stays in first assistant"), Rebuilt->Messages[1].ContentBlocks.Last().Text, FString(TEXT("No answer")));
	TestEqual(TEXT("Second answer stays in second assistant"), Rebuilt->Messages[3].ContentBlocks.Last().Text, FString(TEXT("Blue")));
	TestFalse(TEXT("Last replay assistant is finalized"), Rebuilt->Messages[3].bIsStreaming);
	TestEqual(TEXT("Service has no stale stream after completion"), Service.StreamingMessageIndices.FindChecked(Id), INDEX_NONE);
	TestEqual(TEXT("Session has no stale stream after completion"), Rebuilt->CurrentStreamingMessageIndex, INDEX_NONE);
	Sessions.SetSessionLoadingHistory(Id, false);
	TestFalse(TEXT("Owner can complete the loading transition"), Sessions.GetActiveSession(Id)->bIsLoadingHistory);

	// Model the already-stored user row from SendPrompt without writing a fixture
	// to SQLite. Starting/appending text is the real pre-finalization live path.
	FACPChatMessage FreshUser; FreshUser.Role = EACPMessageRole::User;
	Sessions.GetActiveSession(Id)->Messages.Add(MoveTemp(FreshUser));
	FACPSessionUpdate Fresh; Fresh.UpdateType = EACPUpdateType::AgentMessageChunk; Fresh.TextChunk = TEXT("Fresh answer");
	Dispatch(Fresh);
	TestEqual(TEXT("Fresh prompt starts a separate assistant"), Sessions.GetSessionMessageCount(Id), 6);
	TestEqual(TEXT("Fresh content never appends to the last historical answer"), Sessions.GetActiveSession(Id)->Messages[3].ContentBlocks.Last().Text, FString(TEXT("Blue")));
	TestEqual(TEXT("Fresh content reaches the new assistant"), Sessions.GetActiveSession(Id)->Messages.Last().ContentBlocks.Last().Text, FString(TEXT("Fresh answer")));

	// Imported journals use user_message_chunk updates instead of prompt records.
	// Exercise their shared parser and the identical turn-boundary reducer too.
	const FString ImportedId = TEXT("runtime-imported-replay-order-fixture");
	FACPActiveSession Imported; Imported.Metadata.SessionId = ImportedId; Imported.bIsLoadingHistory = true;
	Sessions.ActiveSessions.Add(ImportedId, MoveTemp(Imported));
	FRuntimeHostSessionBridge::FBridgeSession ImportedReplay; ImportedReplay.bReplaying = true;
	FACPSessionUpdateParseContext Context; Context.FallbackUnrealSessionId = ImportedId;
	Context.ResolveUnrealSession = [&](const FString&) { return ImportedId; };
	FACPSessionUpdateParseState State{
		ImportedReplay.ModelState, ImportedReplay.ModeState, ImportedReplay.ConfigOptions, ImportedReplay.AvailableCommands,
		ImportedReplay.Usage, ImportedReplay.BooleanOptions, ImportedReplay.bUsesConfigOptions, ImportedReplay.ReasoningOptionId,
		ImportedReplay.ReasoningEfforts, ImportedReplay.ReasoningEffort};
	const auto ImportedEmit = [&](const FACPSessionUpdate& Update) { Service.ApplySessionUpdate(Sessions, ImportedId, Update); };
	FACPSessionUpdateSink Sink;
	Sink.OnUpdate = [&](const FACPSessionUpdate& Update) { FRuntimeHostSessionBridge::DispatchReplayUpdate(ImportedReplay, Update, ImportedEmit); };
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const auto Update = MakeShared<FJsonObject>();
		Update->SetStringField(TEXT("sessionUpdate"), Index % 2 == 0 ? TEXT("user_message_chunk") : TEXT("agent_message_chunk"));
		// Non-text imported user turns still arrive as an explicit empty user update.
		Update->SetStringField(TEXT("text"), Index == 2 ? FString() : FString::FromInt(Index));
		FACPSessionUpdateProcessor::Process(Update, Context, State, Sink);
	}
	FRuntimeHostSessionBridge::FinishReplayUpdates(ImportedReplay, ImportedEmit);
	TestEqual(TEXT("Imported update-only turns remain separated"), Sessions.GetSessionMessageCount(ImportedId), 4);
	for (int32 Index = 0; Index < Sessions.GetSessionMessageCount(ImportedId); ++Index)
		TestEqual(TEXT("Imported turn content stays in order including empty user boundary"), Sessions.GetActiveSession(ImportedId)->Messages[Index].ContentBlocks[0].Text,
			Index == 2 ? FString() : FString::FromInt(Index));
	// Match Claude's real sequence: empty call, late input, running update, completion.
	FACPSessionUpdate ParsedTool;
	Sink.OnUpdate = [&](const FACPSessionUpdate& Update) { ParsedTool = Update; Service.ApplySessionUpdate(Sessions, ImportedId, Update); };
	auto ToolEvent = MakeShared<FJsonObject>();
	ToolEvent->SetStringField(TEXT("sessionUpdate"), TEXT("tool_call"));
	ToolEvent->SetStringField(TEXT("toolCallId"), TEXT("late-input"));
	ToolEvent->SetStringField(TEXT("title"), TEXT("Read"));
	FACPSessionUpdateProcessor::Process(ToolEvent, Context, State, Sink);
	ToolEvent->SetStringField(TEXT("sessionUpdate"), TEXT("tool_call_update"));
	ToolEvent->SetStringField(TEXT("status"), TEXT("in_progress"));
	auto Input = MakeShared<FJsonObject>(); Input->SetStringField(TEXT("file_path"), TEXT("Source/Late.cpp"));
	ToolEvent->SetObjectField(TEXT("rawInput"), Input);
	FACPSessionUpdateProcessor::Process(ToolEvent, Context, State, Sink);
	TestTrue(TEXT("In-progress tool is not a failed result"), ParsedTool.bToolSuccess);
	TestTrue(TEXT("Parser retains late rawInput"), ParsedTool.ToolArguments.Contains(TEXT("Source/Late.cpp")));
	ToolEvent->RemoveField(TEXT("rawInput"));
	ToolEvent->SetStringField(TEXT("status"), TEXT("completed"));
	FACPSessionUpdateProcessor::Process(ToolEvent, Context, State, Sink);
	const auto& FinalBlocks = Sessions.GetActiveSession(ImportedId)->Messages.Last().ContentBlocks;
	const auto* Call = FinalBlocks.FindByPredicate([](const FACPContentBlock& Block) { return Block.Type == EACPContentBlockType::ToolCall && Block.ToolCallId == TEXT("late-input"); });
	TestTrue(TEXT("Late input remains on canonical call after an input-free completion"), Call && Call->ToolArguments.Contains(TEXT("Source/Late.cpp")));

	// Actual image content has no text. It must start replay replacement, preserve
	// text/image ordering, and share the same live production reducer afterward.
	const FString ImageId = TEXT("runtime-image-ingress-fixture");
	FACPActiveSession ImageSession; ImageSession.Metadata.SessionId = ImageId; ImageSession.bIsLoadingHistory = true;
	ImageSession.Messages.Add(FACPChatMessage()); Sessions.ActiveSessions.Add(ImageId, MoveTemp(ImageSession));
	FRuntimeHostSessionBridge::FBridgeSession ImageReplay; ImageReplay.bReplaying = true;
	Context.FallbackUnrealSessionId = ImageId; Context.ResolveUnrealSession = [&](const FString&) { return ImageId; };
	TArray<FACPAssistantImageIdentity> Captured; TArray<TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>> Eligibility;
	Sessions.AssistantCaptureForTest = [&](const FACPAssistantImageIdentity& Identity, const FACPAssistantImageSource& Source,
		const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Eligible)
	{ Captured.Add(Identity); Eligibility.Add(Eligible); return Source.EncodedValue.IsValid(); };
	int32 Writes = 0;
	Sessions.AssistantPersistenceForTest = [&](const FString&, int32, const FGuid&, const FACPToolResultImage&, EACPUserImageSaveState* SaveState, int32)
	{ ++Writes; *SaveState = EACPUserImageSaveState::Busy; return TSharedPtr<FACPImageSidecarPublication, ESPMode::ThreadSafe>(); };
	int32 ImageReplayStarts = 0;
	const auto ImageEmit = [&](const FACPSessionUpdate& Update)
	{
		if (Update.UpdateType == EACPUpdateType::HistoryReplayStarted) ++ImageReplayStarts;
		Service.ApplySessionUpdate(Sessions, ImageId, Update);
	};
	Sink.OnUpdate = [&](const FACPSessionUpdate& Update) { FRuntimeHostSessionBridge::DispatchReplayUpdate(ImageReplay, Update, ImageEmit); };
	const auto ContentEvent = [&](const TCHAR* Kind, const TCHAR* TextOrData, bool bRemote = false)
	{
		auto Content = MakeShared<FJsonObject>(); Content->SetStringField(TEXT("type"), Kind);
		if (FString(Kind) == TEXT("image"))
		{ Content->SetStringField(TEXT("mimeType"), TEXT("image/png")); Content->SetStringField(bRemote ? TEXT("url") : TEXT("data"), TextOrData); }
		else Content->SetStringField(TEXT("text"), TextOrData);
		auto Update = MakeShared<FJsonObject>(); Update->SetStringField(TEXT("sessionUpdate"), TEXT("agent_message_chunk")); Update->SetObjectField(TEXT("content"), Content);
		FACPSessionUpdateProcessor::Process(Update, Context, State, Sink);
	};
	ContentEvent(TEXT("image"), TEXT("owned-fixture-source"));
	TestEqual(TEXT("Image-only first record starts replacement exactly once"), ImageReplayStarts, 1);
	TestTrue(TEXT("First image is an assistant block rather than empty text"), Sessions.GetSessionMessageCount(ImageId) == 1
		&& Sessions.GetActiveSession(ImageId)->Messages[0].Role == EACPMessageRole::Assistant
		&& Sessions.GetActiveSession(ImageId)->Messages[0].ContentBlocks.Num() == 1
		&& Sessions.GetActiveSession(ImageId)->Messages[0].ContentBlocks[0].Type == EACPContentBlockType::Image);
	ContentEvent(TEXT("text"), TEXT("Between images"));
	ContentEvent(TEXT("image"), TEXT("https://invalid.example/not-read"), true);
	FRuntimeHostSessionBridge::FinishReplayUpdates(ImageReplay, ImageEmit);
	if (!TestEqual(TEXT("Replay capture only accepts inline source"), Captured.Num(), 1)) return false;
	FACPToolResultImage Ready; Ready.CapturedBase64 = MakeShared<const FString, ESPMode::ThreadSafe>(TEXT("owned-captured-fixture")); Ready.Width = 8; Ready.Height = 4;
	Sessions.FinishAssistantImageCapture(Captured[0], Eligibility[0], MoveTemp(Ready));
	TestEqual(TEXT("Capture finishing after turn end still waits for durable replay"), Writes, 0);
	const auto& ImageBlocks = Sessions.GetActiveSession(ImageId)->Messages[0].ContentBlocks;
	TestTrue(TEXT("Replay keeps exact source order and honest remote fallback"), ImageBlocks.Num() == 3 && ImageBlocks[1].Text == TEXT("Between images")
		&& ImageBlocks[2].Type == EACPContentBlockType::Image && !ImageBlocks[2].ToolResultImages[0].CaptureError.IsEmpty());
	TestTrue(TEXT("Images have separate distinct media identities"), ImageBlocks[0].ToolResultImages[0].MediaId.IsValid()
		&& !ImageBlocks[0].ToolResultImages[0].AttachmentId.IsValid() && ImageBlocks[0].ToolResultImages[0].MediaId != ImageBlocks[2].ToolResultImages[0].MediaId);
	Sessions.SetSessionLoadingHistory(ImageId, false);
	TestEqual(TEXT("Durable replay gate admits only the ready accepted image"), Writes, 1);
	ContentEvent(TEXT("image"), TEXT("live-source"));
	TestTrue(TEXT("Next live image gets a new assistant message and owner"), Sessions.GetSessionMessageCount(ImageId) == 2 && Captured.Num() == 2
		&& Captured[0].MessageId != Captured[1].MessageId && Captured[1].MessageIndex == 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeHistoryReplayFailureTest, "NeoStack.Runtime.HistoryReplayFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeHistoryReplayFailureTest::RunTest(const FString&)
{
	FACPSessionManager Sessions;
	FAgentService Service;
	FRuntimeHostSessionBridge Bridge;
	ON_SCOPE_EXIT
	{
		Bridge.Shutdown();
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	};
	const FString Id = TEXT("runtime-partial-replay-fixture");
	FACPActiveSession Active; Active.Metadata.SessionId = Id; Active.bIsLoadingHistory = true; Active.bIsConnected = true;
	Sessions.ActiveSessions.Add(Id, MoveTemp(Active));
	FRuntimeHostSessionBridge::FBridgeSession Replay; Replay.bReplaying = true; Replay.ReplayGeneration = 2;
	Replay.ReplayWriteAllowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	const auto FailedEligibility = Replay.ReplayWriteAllowed;
	Bridge.Sessions.Add(Id, MoveTemp(Replay));
	int32 Errors = 0, Finished = 0;
	const auto Emit = [&](const FACPSessionUpdate& Update)
	{
		if (Update.UpdateType == EACPUpdateType::Error)
		{
			++Errors;
			TestTrue(TEXT("Failure is projected while persistence is still suppressed"), Sessions.GetActiveSession(Id)->bIsLoadingHistory);
		}
		if (Update.UpdateType == EACPUpdateType::HistoryReplayFinished) ++Finished;
		Service.ApplySessionUpdate(Sessions, Id, Update);
	};
	FACPSessionUpdate User; User.UpdateType = EACPUpdateType::UserMessageChunk; User.TextChunk = TEXT("Visible prefix question");
	FRuntimeHostSessionBridge::DispatchReplayUpdate(Bridge.Sessions.FindChecked(Id), User, Emit);
	FACPSessionUpdate Answer; Answer.UpdateType = EACPUpdateType::AgentMessageChunk; Answer.TextChunk = TEXT("Visible prefix answer");
	FRuntimeHostSessionBridge::DispatchReplayUpdate(Bridge.Sessions.FindChecked(Id), Answer, Emit);
	Bridge.Sessions.FindChecked(Id).QueuedPrompts.Add(MakeShared<FJsonObject>());
	FRuntimeHostSessionBridge::FailReplayUpdates(Bridge.Sessions.FindChecked(Id), Sessions, Id, TEXT("History is incomplete. Retry continuation."), Emit);
	TestEqual(TEXT("Partial history keeps its two visible messages"), Sessions.GetSessionMessageCount(Id), 2);
	TestEqual(TEXT("Failure is visible in the prefix"), Errors, 1);
	TestEqual(TEXT("Partial assistant is finalized before leaving replay"), Finished, 1);
	TestFalse(TEXT("Failure clears loading for retry"), Sessions.GetActiveSession(Id)->bIsLoadingHistory);
	TestFalse(TEXT("Failure leaves the session disconnected"), Sessions.GetActiveSession(Id)->bIsConnected);
	TestFalse(TEXT("Incomplete replay cannot count as a live runtime"), Bridge.HasLiveSession(Id));
	TestFalse(TEXT("Failed replay invalidates queued write eligibility"), FailedEligibility->Load());
	TestFalse(TEXT("Failed active row takes the real resume path"), FAgentService::ShouldSelectActiveSession(*Sessions.GetActiveSession(Id), Bridge.HasLiveSession(Id)));
	TestTrue(TEXT("No queued prompt survives partial replay failure"), Bridge.Sessions.FindChecked(Id).QueuedPrompts.IsEmpty());
	FACPAgentPrompt Prompt; Prompt.Text = TEXT("Must not overwrite the unseen suffix");
	FString Error;
	TestFalse(TEXT("Send is rejected at the replay failure gate"), Bridge.SendPrompt(Id, Prompt, &Error));
	TestTrue(TEXT("Send explains the required history retry"), Error.Contains(TEXT("retry")));
	TestFalse(TEXT("Failure cannot start or reconnect a provider"), Bridge.Client.IsValid());
	const auto Ready = MakeShared<FJsonObject>(); Ready->SetStringField(TEXT("state"), TEXT("ready"));
	Bridge.HandleSessionState(Id, Ready);
	TestFalse(TEXT("Late ready events cannot re-enable failed replay"), Bridge.Sessions.FindChecked(Id).bRuntimeReady);
	const auto LateRecord = MakeShared<FJsonObject>(); LateRecord->SetStringField(TEXT("kind"), TEXT("update"));
	LateRecord->SetObjectField(TEXT("payload"), MakeShared<FJsonObject>());
	Bridge.HandleSessionEvent(Id, LateRecord);
	TestFalse(TEXT("Late runtime events cannot restore a failed live session"), Bridge.HasLiveSession(Id));

	// A first-page failure preserves the cache and emits no replacement/error row.
	Sessions.SetSessionLoadingHistory(Id, true);
	const FGuid CachedFirst = Sessions.GetActiveSession(Id)->Messages[0].MessageId;
	FRuntimeHostSessionBridge::FBridgeSession Retry; Retry.bReplaying = true; Retry.ReplayGeneration = 3;
	Bridge.Sessions.Add(Id, MoveTemp(Retry));
	FRuntimeHostSessionBridge::FailReplayUpdates(Bridge.Sessions.FindChecked(Id), Sessions, Id, TEXT("First page unavailable"), Emit);
	TestEqual(TEXT("First-page failure keeps cache identities"), Sessions.GetActiveSession(Id)->Messages[0].MessageId, CachedFirst);
	TestEqual(TEXT("First-page failure adds no transcript error rows"), Errors, 1);
	TestFalse(TEXT("First-page failure also requires a retry before sending"), Bridge.HasLiveSession(Id));

	// Projection durability is a continuation gate, even after parsing completes.
	FRuntimeHostSessionBridge::FBridgeSession Projecting; Projecting.bReplayProjectionPending = true; Projecting.ReplayGeneration = 4;
	Projecting.ReplayWriteAllowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	Bridge.Sessions.Add(Id, MoveTemp(Projecting));
	Error.Reset();
	TestFalse(TEXT("Send waits for completed projection reconciliation"), Bridge.SendPrompt(Id, Prompt, &Error));
	TestTrue(TEXT("Projection gate explains loading"), Error.Contains(TEXT("finish loading")));
	// A result from an older attempt must not dispatch session.start for this row.
	TPromise<FRuntimeHostSessionBridge::FReplayProjectionResult> OldPromise;
	auto OldJob = MakeUnique<FRuntimeHostSessionBridge::FReplayProjectionJob>();
	OldJob->SessionId = Id; OldJob->Generation = 3; OldJob->Future = OldPromise.GetFuture();
	FRuntimeHostSessionBridge::FReplayProjectionResult Success; Success.bSucceeded = true;
	OldPromise.SetValue(Success);
	Bridge.ReplayProjectionJobs.Add(MoveTemp(OldJob));
	TestFalse(TEXT("Stale completed jobs leave no polling work"), Bridge.TickReplayProjection(0));
	TestTrue(TEXT("Stale completion cannot release the new generation's projection gate"), Bridge.Sessions.FindChecked(Id).bReplayProjectionPending);
	TestFalse(TEXT("Stale completion never starts a provider"), Bridge.Client.IsValid());
	const auto SupersededEligibility = Bridge.Sessions.FindChecked(Id).ReplayWriteAllowed;
	Bridge.InvalidateReplayProjection(Id); // Same invalidation used by close/delete/replacement.
	TestFalse(TEXT("Superseded worker retains a cancelled token, not a session pointer"), SupersededEligibility->Load());
	Bridge.Sessions.FindChecked(Id).ReplayWriteAllowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	const auto ShutdownEligibility = Bridge.Sessions.FindChecked(Id).ReplayWriteAllowed;
	const auto WorkerRetired = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	struct FRetirement
	{
		TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Flag;
		explicit FRetirement(TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> InFlag) : Flag(MoveTemp(InFlag)) {}
		~FRetirement() { Flag->Store(true); }
	};
	Bridge.ReplayProjectionWorker = MakeUnique<FReplayProjectionWorker>();
	auto RunningJob = MakeUnique<FRuntimeHostSessionBridge::FReplayProjectionJob>();
	RunningJob->Future = Bridge.ReplayProjectionWorker->TrySubmit<FRuntimeHostSessionBridge::FReplayProjectionResult>(ShutdownEligibility, [&]
	{
		return [Marker = MakeUnique<FRetirement>(WorkerRetired)](const FReplayProjectionCancellation&)
		{ return FRuntimeHostSessionBridge::FReplayProjectionResult(); };
	});
	Bridge.ReplayProjectionJobs.Add(MoveTemp(RunningJob));
	Bridge.Shutdown();
	TestTrue(TEXT("Shutdown destroys even cancelled worker captures before store teardown"), WorkerRetired->Load());
	TestFalse(TEXT("Shutdown invalidates any queued projection write"), ShutdownEligibility->Load());
	TestTrue(TEXT("Shutdown releases all worker futures"), Bridge.ReplayProjectionJobs.IsEmpty());
	return true;
}
#endif
