// Copyright 2026 Betide Studio. All Rights Reserved.

#include "AgentService.h"
#include "AgentRuntime/PromptPresentation.h"
#include "AgentRuntime/PromptImageCapture.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "ACPAgentManager.h"
#include "ACPAttachmentManager.h"
#include "ACPSessionManager.h"
#include "ACPSettings.h"
#include "AgentRuntime/AgentRuntimeService.h"
#include "Chat/ChatSessionManager.h"
#include "Chat/ChatModelRegistry.h"
#include "Chat/ChatStore.h"
#include "NeoTelemetry.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/App.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogAgentService, Log, All);

namespace
{
FString ResolvePromptRequestId(const FString& RequestId)
{
	return RequestId.IsEmpty()
		? FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower)
		: RequestId;
}

FString BuildPromptActionResult(
	bool bAccepted,
	const FString& RequestId,
	const FString& ErrorCode = FString(),
	const FString& Message = FString())
{
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetBoolField(TEXT("accepted"), bAccepted);
	Result->SetStringField(TEXT("requestId"), RequestId);
	if (!ErrorCode.IsEmpty())
	{
		Result->SetStringField(TEXT("errorCode"), ErrorCode);
	}
	if (!Message.IsEmpty())
	{
		Result->SetStringField(TEXT("message"), Message);
	}

	FString Out;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Result, Writer);
	return Out;
}
}

// ── Singleton ──────────────────────────────────────────────────────────

FAgentService& FAgentService::Get()
{
	static FAgentService Instance;
	return Instance;
}

FAgentService::~FAgentService()
{
	Shutdown();
}

// ── Lifecycle ──────────────────────────────────────────────────────────

void FAgentService::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;

	UE_LOG(LogAgentService, Log, TEXT("Initializing agent service..."));

	BindDelegates();

	UE_LOG(LogAgentService, Log, TEXT("Agent service initialized"));
}

void FAgentService::Shutdown()
{
	if (!bInitialized) return;

	FChatSessionManager::Get().Shutdown();

	UnbindDelegates();
	StreamingMessageIndices.Empty();
	PreviousSessionStates.Empty();
	bInitialized = false;
}

// ── JSON Helpers ───────────────────────────────────────────────────────

FString FAgentService::JsonToCompactString(const TSharedRef<FJsonObject>& Obj)
{
	FString Out;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Obj, Writer);
	return Out;
}

FString FAgentService::JsonArrayToCompactString(const TArray<TSharedPtr<FJsonValue>>& Arr)
{
	FString Out;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Arr, Writer);
	return Out;
}

// ── Streaming State ────────────────────────────────────────────────────

void FAgentService::FinalizeStreamingMessage(const FString& SessionId)
{
	FinalizeStreamingMessage(FACPSessionManager::Get(), SessionId);
}

void FAgentService::FinalizeStreamingMessage(FACPSessionManager& SessionMgr, const FString& SessionId)
{
	int32* MsgIdxPtr = StreamingMessageIndices.Find(SessionId);
	if (MsgIdxPtr && *MsgIdxPtr != INDEX_NONE)
	{
		const FACPActiveSession* Session = SessionMgr.GetActiveSession(SessionId);
		if (Session && Session->Messages.IsValidIndex(*MsgIdxPtr))
		{
			// FinishMessage persists the existing final state and notifies once;
			// rewriting it first doubles serialization and database work.
			SessionMgr.FinishMessage(SessionId, *MsgIdxPtr);
		}
		*MsgIdxPtr = INDEX_NONE;
	}
}

// ── Delegate Binding (message persistence + event forwarding) ──────────

void FAgentService::ApplySessionUpdate(FACPSessionManager& SessionMgr, const FString& SessionId, const FACPSessionUpdate& Update)
{
	if (Update.UpdateType == EACPUpdateType::HistoryReplayStarted)
	{
		if (Update.bReplayPreserveCached)
		{
			PreserveCachedReplaySessions.Add(SessionId);
		}
		else
		{
			PreserveCachedReplaySessions.Remove(SessionId);
			// Drop the cached collection's streaming index before reusing indices.
			StreamingMessageIndices.Remove(SessionId);
			SessionMgr.ResetSessionMessagesForReplay(SessionId);
		}
	}
	else if (Update.UpdateType == EACPUpdateType::HistoryReplayFinished)
	{
		if (!PreserveCachedReplaySessions.Contains(SessionId))
			FinalizeStreamingMessage(SessionMgr, SessionId);
		PreserveCachedReplaySessions.Remove(SessionId);
	}

	// ── 1. Persist to FACPSessionManager ──
	if (Update.UpdateType != EACPUpdateType::UsageUpdate
		&& Update.UpdateType != EACPUpdateType::Plan
		&& Update.UpdateType != EACPUpdateType::HistoryReplayStarted
		&& Update.UpdateType != EACPUpdateType::HistoryReplayFinished
		&& !PreserveCachedReplaySessions.Contains(SessionId))
	{

		if (Update.UpdateType == EACPUpdateType::UserMessageChunk)
		{
			// History replay: user message arrived. Finalize any in-progress assistant message.
			FinalizeStreamingMessage(SessionMgr, SessionId);
			if (!Update.bAlreadyPersisted)
			{
				SessionMgr.AddUserMessage(SessionId, Update.TextChunk);
			}
		}
		else
		{
			// Ensure an assistant message is active for this session
			int32* MsgIdxPtr = StreamingMessageIndices.Find(SessionId);
			if (!MsgIdxPtr || *MsgIdxPtr == INDEX_NONE)
			{
				int32 NewIdx = SessionMgr.StartAssistantMessage(SessionId);
				StreamingMessageIndices.Add(SessionId, NewIdx);
				MsgIdxPtr = StreamingMessageIndices.Find(SessionId);
			}

			int32 MsgIdx = *MsgIdxPtr;
			bool bFinish = false;

			switch (Update.UpdateType)
			{
			case EACPUpdateType::AgentMessageChunk:
				if (Update.AssistantImage.IsSet())
				{
					SessionMgr.AppendAssistantImage(SessionId, MsgIdx, Update.AssistantImage.GetValue());
					break;
				}
				SessionMgr.AppendStreamingText(SessionId, MsgIdx,
					Update.bIsSystemStatus ? EACPContentBlockType::System : EACPContentBlockType::Text,
					Update.TextChunk);
				break;

			case EACPUpdateType::AgentThoughtChunk:
				SessionMgr.AppendStreamingText(SessionId, MsgIdx, EACPContentBlockType::Thought, Update.TextChunk);
				break;

			case EACPUpdateType::ToolCall:
				{
					FACPContentBlock Block;
					Block.Type = EACPContentBlockType::ToolCall;
					Block.ToolCallId = Update.ToolCallId;
					Block.ToolName = Update.ToolName;
					Block.ToolArguments = Update.ToolArguments;
					Block.ToolCallKind = Update.ToolCallKind;
					Block.ToolCallStatus = Update.ToolCallStatus;
					Block.ParentToolCallId = Update.ParentToolCallId;
					SessionMgr.AppendContentBlock(SessionId, MsgIdx, Block);
				}
				break;

			case EACPUpdateType::ToolCallUpdate:
				{
					FACPContentBlock Block;
					Block.Type = EACPContentBlockType::ToolResult;
					Block.ToolCallId = Update.ToolCallId;
					Block.ToolName = Update.ToolName;
					Block.ToolArguments = Update.ToolArguments;
					Block.ToolCallKind = Update.ToolCallKind;
					Block.ToolCallStatus = Update.ToolCallStatus;
					Block.ToolResultContent = Update.ToolResult;
					Block.bToolSuccess = Update.bToolSuccess;
					Block.ToolResultImages = Update.ToolResultImages;
					Block.ParentToolCallId = Update.ParentToolCallId;
					SessionMgr.AppendContentBlock(SessionId, MsgIdx, Block);
				}
				break;

			case EACPUpdateType::Error:
				{
					FACPContentBlock Block;
					Block.Type = EACPContentBlockType::Error;
					Block.Text = Update.ErrorMessage.IsEmpty() ? Update.TextChunk : Update.ErrorMessage;
					SessionMgr.AppendContentBlock(SessionId, MsgIdx, Block);
					bFinish = true;
				}
				break;

			default:
				break;
			}

			if (bFinish)
			{
				SessionMgr.FinishMessage(SessionId, MsgIdx);
				*MsgIdxPtr = INDEX_NONE;
			}
		}
	}

	if (Update.UpdateType == EACPUpdateType::Error)
	{
		ActivePromptRequestIds.Remove(SessionId);
	}
}

void FAgentService::BindDelegates()
{
	UnbindDelegates();

	FACPAgentManager& AgentMgr = FACPAgentManager::Get();

	// ── OnAgentMessage: persist streaming chunks + forward to clients ──
	AgentMessageHandle = AgentMgr.OnAgentMessage.AddLambda(
		[this](const FString& SessionId, const FString& AgentName, const FACPSessionUpdate& Update)
		{
			ApplySessionUpdate(FACPSessionManager::Get(), SessionId, Update);
		});

	// ── OnAgentStateChanged: finalize streaming + broadcast ──
	AgentStateHandle = AgentMgr.OnAgentStateChanged.AddLambda(
		[this](const FString& SessionId, const FString& AgentName, EACPClientState State, const FString& Message)
		{
			// Finalize streaming message when agent returns to ready
			if (State == EACPClientState::Ready || State == EACPClientState::InSession)
			{
				FinalizeStreamingMessage(SessionId);
			}

			const EACPClientState* PreviousState = PreviousSessionStates.Find(SessionId);
			if (PreviousState && *PreviousState == EACPClientState::Prompting
				&& (State == EACPClientState::Ready || State == EACPClientState::InSession))
			{
				ActivePromptRequestIds.Remove(SessionId);
			}
			PreviousSessionStates.FindOrAdd(SessionId) = State;
		});

	// ── OnAgentError: finalize streaming ──
	AgentErrorHandle = AgentMgr.OnAgentError.AddLambda(
		[this](const FString& SessionId, const FString& AgentName, int32 ErrorCode, const FString& ErrorMessage)
		{
			FinalizeStreamingMessage(SessionId);
			ActivePromptRequestIds.Remove(SessionId);
		});

	ConfigOptionsAvailableHandle = AgentMgr.OnAgentConfigOptionsAvailable.AddLambda(
		[this](const FString& SessionId, const FString& AgentName, const TArray<TSharedPtr<FJsonValue>>& ConfigOptions)
		{
			FString Json;
			TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
			FJsonSerializer::Serialize(ConfigOptions, Writer);
			OnConfigOptionsAvailable.Broadcast(SessionId, AgentName, Json);
		});

	// ── OnCommandsAvailable ──
	CommandsAvailableHandle = AgentMgr.OnAgentCommandsAvailable.AddLambda(
		[this](const FString& SessionId, const FString& AgentName, const TArray<FACPSlashCommand>& Commands)
		{
			TArray<TSharedPtr<FJsonValue>> CmdsArr;
			for (const FACPSlashCommand& Cmd : Commands)
			{
				TSharedRef<FJsonObject> CmdJson = MakeShared<FJsonObject>();
				CmdJson->SetStringField(TEXT("name"), Cmd.Name);
				CmdJson->SetStringField(TEXT("description"), Cmd.Description);
				CmdsArr.Add(MakeShared<FJsonValueObject>(CmdJson));
			}
			OnCommandsAvailable.Broadcast(SessionId, JsonArrayToCompactString(CmdsArr));
		});

	// ── OnSessionListReceived ──
	SessionListHandle = AgentMgr.OnAgentSessionListReceived.AddLambda(
		[this](const FString& AgentName, const TArray<FACPRemoteSessionEntry>& Sessions)
		{
			TArray<TSharedPtr<FJsonValue>> SessionsArr;
			for (const FACPRemoteSessionEntry& S : Sessions)
			{
				TSharedRef<FJsonObject> SJson = MakeShared<FJsonObject>();
				SJson->SetStringField(TEXT("sessionId"), S.SessionId);
				SJson->SetStringField(TEXT("title"), S.Title);
				if (S.UpdatedAt.GetTicks() > 0)
				{
					SJson->SetStringField(TEXT("lastModifiedAt"), S.UpdatedAt.ToIso8601());
				}
				SessionsArr.Add(MakeShared<FJsonValueObject>(SJson));
			}
			OnSessionListUpdated.Broadcast(AgentName, JsonArrayToCompactString(SessionsArr));
		});

	UE_LOG(LogAgentService, Log, TEXT("Bound to agent manager delegates"));
}

void FAgentService::UnbindDelegates()
{
	FACPAgentManager& AgentMgr = FACPAgentManager::Get();

	if (AgentMessageHandle.IsValid()) { AgentMgr.OnAgentMessage.Remove(AgentMessageHandle); AgentMessageHandle.Reset(); }
	if (AgentStateHandle.IsValid()) { AgentMgr.OnAgentStateChanged.Remove(AgentStateHandle); AgentStateHandle.Reset(); }
	if (AgentErrorHandle.IsValid()) { AgentMgr.OnAgentError.Remove(AgentErrorHandle); AgentErrorHandle.Reset(); }
	if (ConfigOptionsAvailableHandle.IsValid()) { AgentMgr.OnAgentConfigOptionsAvailable.Remove(ConfigOptionsAvailableHandle); ConfigOptionsAvailableHandle.Reset(); }
	if (CommandsAvailableHandle.IsValid()) { AgentMgr.OnAgentCommandsAvailable.Remove(CommandsAvailableHandle); CommandsAvailableHandle.Reset(); }
	if (SessionListHandle.IsValid()) { AgentMgr.OnAgentSessionListReceived.Remove(SessionListHandle); SessionListHandle.Reset(); }
}

// ── Public API ─────────────────────────────────────────────────────────

FString FAgentService::CreateSession(const FString& AgentName, const FString& RequestedAuthMethod)
{
	FACPSessionManager& SessionMgr = FACPSessionManager::Get();
	const FACPAgentManager& AgentMgr = FACPAgentManager::Get();

	const FString ModelId = AgentMgr.IsChatGatewayAgent(AgentName)
		? FChatModelRegistry::Get().GetSelectedModel()
		: FString();
	FString SessionId = SessionMgr.CreateSession(AgentName, ModelId);
	FNeoStackAgentRuntimeCreateOptions RuntimeOptions;
	RuntimeOptions.SessionId = SessionId;
	RuntimeOptions.AgentName = AgentName;
	RuntimeOptions.RequestedAuthMethod = RequestedAuthMethod;
	RuntimeOptions.WorkingDirectory = FPaths::ProjectDir();
	FNeoStackAgentRuntimeService::Get().CreateSession(RuntimeOptions);

	if (UACPSettings* Settings = UACPSettings::Get())
	{
		Settings->LastUsedAgentName = AgentName;
		Settings->SavePreferences();
	}

	FNeoTelemetry::Get().CaptureAgentSelected(AgentName, SessionId);

	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("sessionId"), SessionId);
	Result->SetStringField(TEXT("agentName"), AgentName);
	return JsonToCompactString(Result);
}

FString FAgentService::SendPrompt(const FString& SessionId, const FString& Text, const FString& RequestId)
{
	const FString ResolvedRequestId = ResolvePromptRequestId(RequestId);
	const FString TrimmedSessionId = SessionId.TrimStartAndEnd();
	FString TrimmedText = Text;
	TrimmedText.TrimStartAndEndInline();
	if (TrimmedSessionId.IsEmpty() || TrimmedText.IsEmpty())
	{
		return BuildPromptActionResult(false, ResolvedRequestId, TEXT("invalid_request"), TEXT("Session and prompt text are required."));
	}

	// Ingestion finishes on the game thread. Never accept a snapshot that silently omits
	// files the user has already queued; every frontend shares this acceptance gate.
	if (FACPAttachmentManager::Get().HasPendingAttachments(TrimmedSessionId))
	{
		return BuildPromptActionResult(false, ResolvedRequestId, TEXT("ATTACHMENTS_PENDING"),
			TEXT("Wait for your attachments to finish preparing, then send again."));
	}

	FACPSessionManager& SessionMgr = FACPSessionManager::Get();
	FACPAgentManager& AgentMgr = FACPAgentManager::Get();
	if (SessionMgr.IsSessionPersistenceBusy(TrimmedSessionId))
	{
		return BuildPromptActionResult(false, ResolvedRequestId, TEXT("session_action_pending"),
			TEXT("A chat action is finishing. You can continue in another chat."));
	}

	const FACPActiveSession* Session = SessionMgr.GetActiveSession(TrimmedSessionId);
	if (!Session)
	{
		return BuildPromptActionResult(false, ResolvedRequestId, TEXT("session_not_found"), TEXT("This chat session is no longer available."));
	}
	if (Session->bIsLoadingHistory)
	{
		return BuildPromptActionResult(false, ResolvedRequestId, TEXT("history_loading"),
			TEXT("Wait for the saved conversation to finish loading before sending."));
	}

	FString AgentName = AgentMgr.GetSessionAgent(TrimmedSessionId);
	if (AgentName.IsEmpty()) AgentName = Session->Metadata.AgentName;
	if (AgentName.IsEmpty())
	{
		return BuildPromptActionResult(false, ResolvedRequestId, TEXT("agent_not_found"), TEXT("No agent is assigned to this chat session."));
	}

	FNeoStackAgentRuntimeService& Runtime = FNeoStackAgentRuntimeService::Get();
	if (!Runtime.HasLiveSession(TrimmedSessionId))
	{
		return BuildPromptActionResult(false, ResolvedRequestId, TEXT("runtime_unavailable"), TEXT("The agent runtime is not connected. Reopen the session and try again."));
	}
	const bool bShouldAutoTitle = Session->Metadata.MessageCount <= 1
		&& (Session->Metadata.Title.IsEmpty() || Session->Metadata.Title == TEXT("New conversation"));

	ActivePromptRequestIds.Add(TrimmedSessionId, ResolvedRequestId);
	FACPAgentPrompt Prompt;
	Prompt.Text = TrimmedText;
	Prompt.Attachments = FACPAttachmentManager::Get().GetAttachments(TrimmedSessionId);
	const bool bStandaloneTextPrompt = Prompt.IsStandaloneTextSubmission(TrimmedText);
	FString DispatchError;
	Prompt.Presentation = NeoStackPromptPresentation::Capture(Prompt, TrimmedText, {}, bStandaloneTextPrompt, DispatchError);
	if (!Prompt.Presentation)
	{
		ActivePromptRequestIds.Remove(TrimmedSessionId);
		return BuildPromptActionResult(false, ResolvedRequestId, TEXT("invalid_prompt_presentation"), DispatchError);
	}
	if (!Runtime.SendPrompt(TrimmedSessionId, AgentName, Prompt, &DispatchError))
	{
		ActivePromptRequestIds.Remove(TrimmedSessionId);
		return BuildPromptActionResult(false, ResolvedRequestId, TEXT("dispatch_rejected"),
			DispatchError.IsEmpty() ? TEXT("The agent did not accept this prompt.") : DispatchError);
	}
	TArray<FGuid> ConsumedAttachmentIds;
	for (const FACPContextAttachment& Attachment : Prompt.Attachments)
	{
		ConsumedAttachmentIds.Add(Attachment.AttachmentId);
	}
	FACPAttachmentManager::Get().RemoveAttachments(TrimmedSessionId, ConsumedAttachmentIds);

	// Persist only after a live runtime accepts the prompt.
	SessionMgr.AddUserMessage(TrimmedSessionId, TrimmedText, {}, FString(), bStandaloneTextPrompt, Prompt.Presentation, NeoStackPromptImages::TakeAcceptedImages(Prompt));

	// Auto-title from first message
	if (bShouldAutoTitle)
	{
		FString Title = TrimmedText;
		int32 Idx;
		if (Title.FindChar(TEXT('\n'), Idx)) Title = Title.Left(Idx);
		Title.TrimStartAndEndInline();
		if (Title.Len() > 80) Title = Title.Left(77) + TEXT("...");
		if (!Title.IsEmpty()) SessionMgr.UpdateSessionTitle(TrimmedSessionId, Title);
	}

	return BuildPromptActionResult(true, ResolvedRequestId, FString(), TEXT("Prompt accepted."));
}

FString FAgentService::CancelPrompt(const FString& SessionId, const FString& RequestId)
{
	const FString ResolvedRequestId = ResolvePromptRequestId(RequestId);
	const FString TrimmedSessionId = SessionId.TrimStartAndEnd();
	if (TrimmedSessionId.IsEmpty())
	{
		return BuildPromptActionResult(false, ResolvedRequestId, TEXT("invalid_request"), TEXT("A session is required to cancel a prompt."));
	}

	if (!FNeoStackAgentRuntimeService::Get().CancelPrompt(TrimmedSessionId))
	{
		return BuildPromptActionResult(false, ResolvedRequestId, TEXT("runtime_unavailable"), TEXT("The running prompt could not be found."));
	}

	return BuildPromptActionResult(true, ResolvedRequestId, FString(), TEXT("Cancellation accepted."));
}

FString FAgentService::GetSessionConfigOptions(const FString& SessionId) const
{
	const TArray<TSharedPtr<FJsonValue>> ConfigOptions =
		FRuntimeHostSessionBridge::Get().GetConfigOptions(SessionId);

	FString Json;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	FJsonSerializer::Serialize(ConfigOptions, Writer);
	return Json;
}

FString FAgentService::SetSessionConfigOption(
	const FString& SessionId,
	const FString& ConfigId,
	const FString& ValueJson)
{
	auto BuildResult = [](bool bAccepted, const FString& ErrorCode, const FString& Message)
	{
		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetBoolField(TEXT("accepted"), bAccepted);
		if (!ErrorCode.IsEmpty()) Result->SetStringField(TEXT("errorCode"), ErrorCode);
		if (!Message.IsEmpty()) Result->SetStringField(TEXT("message"), Message);
		return JsonToCompactString(Result);
	};

	if (SessionId.IsEmpty() || ConfigId.IsEmpty())
	{
		return BuildResult(false, TEXT("invalid_request"), TEXT("A session and config option are required."));
	}

	// ValueJson is a bare JSON scalar ("true" or "\"opus\""); UE's JSON reader
	// rejects top-level scalars, so parse it wrapped in an array.
	TSharedPtr<FJsonValue> Value;
	{
		TArray<TSharedPtr<FJsonValue>> Wrapped;
		TSharedRef<TJsonReader<>> Reader =
			TJsonReaderFactory<>::Create(FString::Printf(TEXT("[%s]"), *ValueJson));
		if (FJsonSerializer::Deserialize(Reader, Wrapped) && Wrapped.Num() == 1)
		{
			Value = Wrapped[0];
		}
	}
	if (!Value.IsValid()
		|| (Value->Type != EJson::String && Value->Type != EJson::Boolean))
	{
		return BuildResult(false, TEXT("invalid_value"), TEXT("Config values must be strings or booleans."));
	}

	if (!FRuntimeHostSessionBridge::Get().HasLiveSession(SessionId))
	{
		return BuildResult(false, TEXT("session_not_ready"), TEXT("The session is not ready to change settings."));
	}

	FString StringValue;
	bool bBoolValue = false;
	bool bSent = false;
	// UE's boolean JSON value also implements TryGetString. Dispatch by the
	// parsed scalar type so true does not become the select value "true".
	if (Value->Type == EJson::String && Value->TryGetString(StringValue))
	{
		bSent = FRuntimeHostSessionBridge::Get().SetSessionConfigValue(SessionId, ConfigId, StringValue);
	}
	else if (Value->Type == EJson::Boolean && Value->TryGetBool(bBoolValue))
	{
		bSent = FRuntimeHostSessionBridge::Get().SetSessionConfigBoolean(SessionId, ConfigId, bBoolValue);
	}
	return bSent
		? BuildResult(true, FString(), TEXT("Config option update accepted."))
		: BuildResult(false, TEXT("session_not_ready"), TEXT("The session is not ready to change settings."));
}

bool FAgentService::ShouldSelectActiveSession(const FACPActiveSession& Session, bool bHasRuntimeSession)
{
	// An active row can survive an immediate connection failure. Reuse a live
	// or pending runtime, but let a disconnected, idle row retry the attach.
	return Session.bIsConnected || Session.bIsLoadingHistory || bHasRuntimeSession;
}

FNeoStackAgentRuntimeResumeResult FAgentService::RunResumeAttempt(FACPSessionManager& Sessions,
	const FString& SessionId, TFunctionRef<FNeoStackAgentRuntimeResumeResult()> StartRuntime)
{
	Sessions.SetSessionLoadingHistory(SessionId, true);
	FNeoStackAgentRuntimeResumeResult Result = StartRuntime();
	// Look the session up again after the provider call: callbacks may have
	// finished replay, removed it or changed the active-session map. Never turn
	// loading back on after a synchronous completion. Cached messages stay intact.
	if (!Result.bStarted || !Result.bLoading) Sessions.SetSessionLoadingHistory(SessionId, false);
	const FACPActiveSession* Current = Sessions.GetActiveSession(SessionId);
	Result.bLoading = Result.bStarted && Result.bLoading && Current && Current->bIsLoadingHistory;
	return Result;
}

FString FAgentService::ResumeSession(const FString& SessionId)
{
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();

	if (SessionId.IsEmpty())
	{
		Result->SetBoolField(TEXT("success"), false);
		Result->SetStringField(TEXT("error"), TEXT("Empty session ID"));
		return JsonToCompactString(Result);
	}

	FACPSessionManager& SessionMgr = FACPSessionManager::Get();

	// A connected or already-starting session only needs selection. A previous
	// immediate attach failure leaves its cached row available for a real retry.
	const FACPActiveSession* ActiveSession = SessionMgr.GetActiveSession(SessionId);
	FString AgentName = ActiveSession ? ActiveSession->Metadata.AgentName : FString();
	if (ActiveSession && ShouldSelectActiveSession(*ActiveSession,
		FNeoStackAgentRuntimeService::Get().HasLiveSession(SessionId)))
	{
		const bool bLoading = ActiveSession->bIsLoadingHistory;
		SessionMgr.SwitchToSession(SessionId);
		Result->SetBoolField(TEXT("success"), true);
		Result->SetBoolField(TEXT("loading"), bLoading);
		Result->SetStringField(TEXT("agentName"), AgentName);
		return JsonToCompactString(Result);
	}

	// Find which agent owns this session: local projection, then the runtime
	// chat catalog, whose cwd is required for the provider's original session.
	if (SessionMgr.IsSessionPersistenceBusy(SessionId))
	{
		Result->SetBoolField(TEXT("success"), false);
		Result->SetStringField(TEXT("error"), TEXT("A chat action is finishing. Try opening this chat again afterward."));
		return JsonToCompactString(Result);
	}
	FString ChatCwd;
	FACPSessionMetadata StoredMetadata;
	if (AgentName.IsEmpty() && FNeoStackChatStore::Get().LoadSession(SessionId, StoredMetadata))
	{
		AgentName = StoredMetadata.AgentName;
	}
	for (const FRuntimeHostSessionBridge::FRuntimeChatSummary& Chat :
		FRuntimeHostSessionBridge::Get().GetCachedChats())
	{
		if (Chat.SessionId == SessionId)
		{
			if (AgentName.IsEmpty())
			{
				AgentName = Chat.AgentName;
			}
			ChatCwd = Chat.Cwd;
			break;
		}
	}

	if (AgentName.IsEmpty())
	{
		Result->SetBoolField(TEXT("success"), false);
		Result->SetStringField(TEXT("error"), TEXT("Session not found in any agent's session list"));
		return JsonToCompactString(Result);
	}

	// Restore the active row and its cached transcript (or select the existing
	// row on retry). This provider-resume path still loads full stored context;
	// bounded, read-only native history browsing uses ChatStore paging separately.
	FString ResumeError;
	if (!SessionMgr.ResumeSession(SessionId, &ResumeError))
	{
		Result->SetBoolField(TEXT("success"), false);
		Result->SetStringField(TEXT("error"), ResumeError.IsEmpty() ? TEXT("Failed to create active session") : ResumeError);
		return JsonToCompactString(Result);
	}

	if (FACPActiveSession* Session = SessionMgr.GetActiveSession(SessionId))
	{
		Session->Metadata.AgentName = AgentName;
		// The session manager already restored cached messages. Runtime replay or
		// gateway attachment owns any further reconciliation; do not preload again.
		Session->Metadata.AgentSessionId = SessionId;
	}

	FNeoStackAgentRuntimeResumeOptions RuntimeOptions;
	RuntimeOptions.SessionId = SessionId;
	RuntimeOptions.AgentName = AgentName;
	RuntimeOptions.WorkingDirectory = ChatCwd.IsEmpty() ? FPaths::ProjectDir() : ChatCwd;
	const FNeoStackAgentRuntimeResumeResult RuntimeResult =
		RunResumeAttempt(SessionMgr, SessionId, [&RuntimeOptions]
		{
			return FNeoStackAgentRuntimeService::Get().ResumeSession(RuntimeOptions);
		});

	Result->SetBoolField(TEXT("success"), RuntimeResult.bStarted);
	Result->SetBoolField(TEXT("loading"), RuntimeResult.bLoading);
	Result->SetStringField(TEXT("agentName"), AgentName);
	if (!RuntimeResult.Error.IsEmpty())
	{
		Result->SetStringField(TEXT("error"), RuntimeResult.Error);
	}
	return JsonToCompactString(Result);
}
