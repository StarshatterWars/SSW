// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NeoTelemetryTraces.h"
#include "NeoTelemetry.h"
#include "ACPAgentManager.h"
#include "ACPSessionManager.h"
#include "ACPTypes.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Misc/Guid.h"

namespace
{
	// Caps keep single events well under the relay's 400KB-per-$ai-property
	// limit while preserving as much real content as possible.
	constexpr int32 MaxMessageChars = 30000;
	constexpr int32 MaxToolPayloadChars = 10000;

	FString Truncated(const FString& Text, int32 MaxChars)
	{
		if (Text.Len() <= MaxChars)
		{
			return Text;
		}
		return Text.Left(MaxChars) + TEXT("…[truncated]");
	}

	FString SerializeValue(const TSharedPtr<FJsonValue>& Value)
	{
		if (!Value.IsValid())
		{
			return FString();
		}
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Value.ToSharedRef(), TEXT(""), Writer);
		Writer->Close();
		return Out;
	}

	/** Pass a JSON value through verbatim if it serializes small enough,
	 *  otherwise degrade to a truncated string preview (never drop silently). */
	TSharedPtr<FJsonValue> CappedValue(const TSharedPtr<FJsonValue>& Value, int32 MaxChars)
	{
		if (!Value.IsValid())
		{
			return nullptr;
		}
		const FString Serialized = SerializeValue(Value);
		if (Serialized.Len() <= MaxChars)
		{
			return Value;
		}
		return MakeShared<FJsonValueString>(Truncated(Serialized, MaxChars));
	}

	/** ACP message shape used by PostHog's $ai_input / $ai_output_choices:
	 *  [{ role, content: [{type:"text", text}, ...] }]. */
	TArray<TSharedPtr<FJsonValue>> MessageArray(const FString& Role, const FString& Text, const FString& ThinkingText = FString())
	{
		TArray<TSharedPtr<FJsonValue>> ContentBlocks;
		if (!ThinkingText.IsEmpty())
		{
			TSharedRef<FJsonObject> Thinking = MakeShared<FJsonObject>();
			Thinking->SetStringField(TEXT("type"), TEXT("thinking"));
			Thinking->SetStringField(TEXT("thinking"), Truncated(ThinkingText, MaxMessageChars));
			ContentBlocks.Add(MakeShared<FJsonValueObject>(Thinking));
		}
		TSharedRef<FJsonObject> Block = MakeShared<FJsonObject>();
		Block->SetStringField(TEXT("type"), TEXT("text"));
		Block->SetStringField(TEXT("text"), Truncated(Text, MaxMessageChars));
		ContentBlocks.Add(MakeShared<FJsonValueObject>(Block));

		TSharedRef<FJsonObject> Message = MakeShared<FJsonObject>();
		Message->SetStringField(TEXT("role"), Role);
		Message->SetArrayField(TEXT("content"), ContentBlocks);
		return { MakeShared<FJsonValueObject>(Message) };
	}

	/** First text block inside ACP ToolCallContent[] (shape:
	 *  {type:"content", content:{type:"text", text}}). */
	FString FirstTextOfToolContent(const TArray<TSharedPtr<FJsonValue>>& Content)
	{
		for (const TSharedPtr<FJsonValue>& Item : Content)
		{
			const TSharedPtr<FJsonObject>* ItemObject = nullptr;
			if (!Item.IsValid() || !Item->TryGetObject(ItemObject))
			{
				continue;
			}
			const TSharedPtr<FJsonObject>* Inner = nullptr;
			if ((*ItemObject)->TryGetObjectField(TEXT("content"), Inner))
			{
				FString Text;
				if ((*Inner)->TryGetStringField(TEXT("text"), Text) && !Text.IsEmpty())
				{
					return Text;
				}
			}
		}
		return FString();
	}

	FString NewTraceGuid()
	{
		return FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens).ToLower();
	}
}

FNeoTelemetryTraces& FNeoTelemetryTraces::Get()
{
	static FNeoTelemetryTraces Instance;
	return Instance;
}

void FNeoTelemetryTraces::Initialize()
{
	check(IsInGameThread());
	if (bInitialized)
	{
		return;
	}
	bInitialized = true;

	FACPAgentManager& AgentMgr = FACPAgentManager::Get();
	PromptSentHandle = AgentMgr.OnAgentPromptSent.AddRaw(this, &FNeoTelemetryTraces::HandlePromptSent);
	PromptUsageHandle = AgentMgr.OnAgentPromptUsage.AddRaw(this, &FNeoTelemetryTraces::HandlePromptUsage);
	RawUpdateHandle = AgentMgr.OnAgentRawSessionUpdate.AddRaw(this, &FNeoTelemetryTraces::HandleRawUpdate);
	RawPermissionRequestHandle = AgentMgr.OnAgentRawPermissionRequest.AddRaw(this, &FNeoTelemetryTraces::HandleRawPermissionRequest);
	PermissionResolvedHandle = AgentMgr.OnAgentPermissionResolved.AddRaw(this, &FNeoTelemetryTraces::HandlePermissionResolved);
	PromptCompleteHandle = AgentMgr.OnAgentPromptComplete.AddRaw(this, &FNeoTelemetryTraces::HandlePromptComplete);
	AgentErrorHandle = AgentMgr.OnAgentError.AddRaw(this, &FNeoTelemetryTraces::HandleAgentError);
}

void FNeoTelemetryTraces::Shutdown()
{
	if (!bInitialized)
	{
		return;
	}
	FACPAgentManager& AgentMgr = FACPAgentManager::Get();
	AgentMgr.OnAgentPromptSent.Remove(PromptSentHandle);
	AgentMgr.OnAgentPromptUsage.Remove(PromptUsageHandle);
	AgentMgr.OnAgentRawSessionUpdate.Remove(RawUpdateHandle);
	AgentMgr.OnAgentRawPermissionRequest.Remove(RawPermissionRequestHandle);
	AgentMgr.OnAgentPermissionResolved.Remove(PermissionResolvedHandle);
	AgentMgr.OnAgentPromptComplete.Remove(PromptCompleteHandle);
	AgentMgr.OnAgentError.Remove(AgentErrorHandle);

	// Editor closing mid-turn: flush active turns so the trace isn't lost.
	for (TPair<FString, FTurnState>& Pair : Turns)
	{
		if (Pair.Value.bActive)
		{
			EmitTurn(Pair.Key, Pair.Value, TEXT("editor_shutdown"), nullptr);
		}
	}
	Turns.Reset();
	SessionModel.Reset();
	SessionRealModel.Reset();
	SessionUsage.Reset();
	SessionLastTurnCost.Reset();
	bInitialized = false;
}

void FNeoTelemetryTraces::HandlePromptSent(const FString& SessionId, const FString& AgentName, const FString& PromptText)
{
	FTurnState& Turn = Turns.FindOrAdd(SessionId);
	if (Turn.bActive)
	{
		// A new prompt while the previous turn never ended (cancel races the
		// turnEnd notification) — close the old trace rather than merging two
		// prompts into one.
		EmitTurn(SessionId, Turn, TEXT("superseded"), nullptr);
	}
	Turn = FTurnState();
	Turn.bActive = true;
	Turn.TraceId = NewTraceGuid();
	Turn.AgentName = AgentName;
	if (FNeoTelemetry::Get().IsAIContentEnabled())
	{
		Turn.PromptText = PromptText;
	}
	Turn.StartSeconds = FPlatformTime::Seconds();
	Turn.UsageAtTurnStart = SessionUsage.FindRef(SessionId);
}

void FNeoTelemetryTraces::HandlePromptUsage(const FString& SessionId, const FString&, const FACPUsageData& Usage)
{
	// Values are session-cumulative; only overwrite with real data so an
	// adapter that reports nothing can't zero earlier numbers.
	FUsageSnapshot& Cumulative = SessionUsage.FindOrAdd(SessionId);
	if (Usage.InputTokens > 0) { Cumulative.InputTokens = Usage.InputTokens; }
	if (Usage.OutputTokens > 0) { Cumulative.OutputTokens = Usage.OutputTokens; }
	if (Usage.CacheReadTokens > 0) { Cumulative.CacheReadTokens = Usage.CacheReadTokens; }
	if (Usage.CacheCreationTokens > 0) { Cumulative.CacheWriteTokens = Usage.CacheCreationTokens; }
	if (Usage.CostAmount > 0.0) { Cumulative.CostUsd = Usage.CostAmount; }
	if (Usage.TurnCostUSD > 0.0) { SessionLastTurnCost.Add(SessionId, Usage.TurnCostUSD); }

	// Real model names ride the per-model breakdown — the dominant one names
	// the generation (and unlocks PostHog's pricing table).
	const FModelUsageEntry* Dominant = nullptr;
	for (const FModelUsageEntry& Entry : Usage.ModelUsage)
	{
		if (!Dominant || Entry.InputTokens + Entry.OutputTokens > Dominant->InputTokens + Dominant->OutputTokens)
		{
			Dominant = &Entry;
		}
	}
	if (Dominant && !Dominant->ModelName.IsEmpty())
	{
		SessionRealModel.Add(SessionId, Dominant->ModelName);
	}
}

void FNeoTelemetryTraces::HandleRawUpdate(const FString& SessionId, const FString& AgentName, const TSharedRef<FJsonObject>& Update)
{
	// Model discovery is session-scoped and may arrive outside a turn.
	FString Kind;
	if (!Update->TryGetStringField(TEXT("sessionUpdate"), Kind))
	{
		return;
	}
	if (Kind == TEXT("config_option_update"))
	{
		// Best-effort sniff of the agent's model selection. Shapes vary per
		// adapter; both {option:{id,value}} and {optionId,value} are seen.
		const TSharedPtr<FJsonObject>* Option = nullptr;
		FString OptionId, Value;
		if (Update->TryGetObjectField(TEXT("option"), Option))
		{
			(*Option)->TryGetStringField(TEXT("id"), OptionId);
			(*Option)->TryGetStringField(TEXT("value"), Value);
		}
		else
		{
			Update->TryGetStringField(TEXT("optionId"), OptionId);
			Update->TryGetStringField(TEXT("value"), Value);
		}
		if (OptionId.Contains(TEXT("model")) && !Value.IsEmpty())
		{
			SessionModel.Add(SessionId, Value);
		}
		return;
	}

	FTurnState* Turn = Turns.Find(SessionId);
	if (!Turn || !Turn->bActive)
	{
		// History replay on session resume — the mirror backfills those; a
		// trace for a turn we didn't watch live would double-count.
		return;
	}

	if (Kind == TEXT("agent_message_chunk") || Kind == TEXT("agent_thought_chunk"))
	{
		if (!FNeoTelemetry::Get().IsAIContentEnabled())
		{
			return;
		}
		const TSharedPtr<FJsonObject>* Content = nullptr;
		FString Text;
		if (Update->TryGetObjectField(TEXT("content"), Content) && (*Content)->TryGetStringField(TEXT("text"), Text))
		{
			(Kind == TEXT("agent_message_chunk") ? Turn->AssistantText : Turn->ThoughtText) += Text;
		}
	}
	else if (Kind == TEXT("tool_call") || Kind == TEXT("tool_call_update"))
	{
		FString ToolCallId;
		if (!Update->TryGetStringField(TEXT("toolCallId"), ToolCallId) || ToolCallId.IsEmpty())
		{
			return;
		}
		FToolSpan* Span = Turn->Tools.Find(ToolCallId);
		if (!Span)
		{
			// tool_call_update for an unseen call is legal per spec — materialize.
			FToolSpan NewSpan;
			NewSpan.ToolCallId = ToolCallId;
			NewSpan.StartSeconds = FPlatformTime::Seconds();
			NewSpan.Status = TEXT("pending");
			Span = &Turn->Tools.Add(ToolCallId, MoveTemp(NewSpan));
			Turn->ToolOrder.Add(ToolCallId);
		}
		FString Title, ToolKind, Status;
		if (Update->TryGetStringField(TEXT("title"), Title) && !Title.IsEmpty())
		{
			Span->Title = Title;
		}
		if (Update->TryGetStringField(TEXT("kind"), ToolKind) && !ToolKind.IsEmpty())
		{
			Span->ToolKind = ToolKind;
		}
		if (Update->TryGetStringField(TEXT("status"), Status) && !Status.IsEmpty())
		{
			Span->Status = Status;
		}
		if (FNeoTelemetry::Get().IsAIContentEnabled())
		{
			const TArray<TSharedPtr<FJsonValue>>* Content = nullptr;
			if (Update->TryGetArrayField(TEXT("content"), Content))
			{
				Span->Content = *Content; // replacement, not append (ACP contract)
			}
			const TArray<TSharedPtr<FJsonValue>>* Locations = nullptr;
			if (Update->TryGetArrayField(TEXT("locations"), Locations))
			{
				Span->Locations = *Locations;
			}
			if (const TSharedPtr<FJsonValue> RawInput = Update->TryGetField(TEXT("rawInput")))
			{
				Span->RawInput = RawInput;
			}
			if (const TSharedPtr<FJsonValue> RawOutput = Update->TryGetField(TEXT("rawOutput")))
			{
				Span->RawOutput = RawOutput;
			}
		}
		if (!Span->bEmitted && (Span->Status == TEXT("completed") || Span->Status == TEXT("failed")))
		{
			EmitSpan(SessionId, *Turn, *Span);
		}
	}
	else if (Kind == TEXT("plan"))
	{
		if (!FNeoTelemetry::Get().IsAIContentEnabled())
		{
			return;
		}
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if (Update->TryGetArrayField(TEXT("entries"), Entries))
		{
			Turn->PlanEntries = *Entries;
		}
	}
	else if (Kind == TEXT("usage_update"))
	{
		double Used = 0.0, Size = 0.0;
		if (Update->TryGetNumberField(TEXT("used"), Used))
		{
			Turn->ContextTokensUsed = static_cast<int64>(Used);
		}
		if (Update->TryGetNumberField(TEXT("size"), Size))
		{
			Turn->ContextWindowSize = static_cast<int64>(Size);
		}
	}
}

void FNeoTelemetryTraces::HandleRawPermissionRequest(const FString& SessionId, const FString&, const FString&, const TSharedRef<FJsonObject>&)
{
	if (FTurnState* Turn = Turns.Find(SessionId); Turn && Turn->bActive)
	{
		Turn->PermissionsRequested++;
	}
}

void FNeoTelemetryTraces::HandlePermissionResolved(const FString& SessionId, const FString&, const FString&, const FString& OptionId)
{
	if (FTurnState* Turn = Turns.Find(SessionId); Turn && Turn->bActive && OptionId.IsEmpty())
	{
		Turn->PermissionsCancelled++;
	}
}

void FNeoTelemetryTraces::HandlePromptComplete(const FString& SessionId, const FString&, const FString& StopReason)
{
	if (FTurnState* Turn = Turns.Find(SessionId); Turn && Turn->bActive)
	{
		EmitTurn(SessionId, *Turn, StopReason, nullptr);
	}
}

void FNeoTelemetryTraces::HandleAgentError(const FString& SessionId, const FString&, int32 Code, const FString& Message)
{
	FTurnState* Turn = Turns.Find(SessionId);
	if (!Turn || !Turn->bActive)
	{
		return; // errors outside a turn (session/list, set_mode, ...) are not trace events
	}
	TSharedRef<FJsonObject> Error = MakeShared<FJsonObject>();
	Error->SetNumberField(TEXT("code"), Code);
	if (FNeoTelemetry::Get().IsAIContentEnabled())
	{
		Error->SetStringField(TEXT("message"), Message);
	}
	EmitTurn(SessionId, *Turn, TEXT("error"), Error);
}

TSharedRef<FJsonObject> FNeoTelemetryTraces::TraceBaseProps(const FString& SessionId, const FTurnState& Turn) const
{
	// $ai_session_id must be the THREAD's stable identity. The Unreal session
	// id is minted fresh every editor run (CreateSession → NewGuid) even when
	// resuming an old thread, which would split one conversation into a new
	// PostHog session per editor run — so prefer the adapter's persistent
	// session id (what the history list resumes by) whenever it's known.
	FString AiSessionId = SessionId;
	if (const FACPActiveSession* Active = FACPSessionManager::Get().GetActiveSession(SessionId))
	{
		if (!Active->Metadata.AgentSessionId.IsEmpty())
		{
			AiSessionId = Active->Metadata.AgentSessionId;
		}
	}
	TSharedRef<FJsonObject> Props = MakeShared<FJsonObject>();
	Props->SetStringField(TEXT("$ai_trace_id"), Turn.TraceId);
	Props->SetStringField(TEXT("$ai_session_id"), AiSessionId);
	Props->SetStringField(TEXT("editor_session_id"), SessionId);
	Props->SetStringField(TEXT("chat_session_id"), SessionId);
	Props->SetStringField(TEXT("agent"), Turn.AgentName);
	return Props;
}

void FNeoTelemetryTraces::EmitSpan(const FString& SessionId, const FTurnState& Turn, FToolSpan& Span)
{
	Span.bEmitted = true;
	const bool bIncludeContent = FNeoTelemetry::Get().IsAIContentEnabled();

	TSharedRef<FJsonObject> Props = TraceBaseProps(SessionId, Turn);
	Props->SetStringField(TEXT("$ai_span_id"), Span.ToolCallId);
	Props->SetStringField(TEXT("$ai_span_name"), bIncludeContent && !Span.Title.IsEmpty()
		? Span.Title
		: (Span.ToolKind.IsEmpty() ? TEXT("tool_call") : Span.ToolKind));
	Props->SetNumberField(TEXT("$ai_latency"), FPlatformTime::Seconds() - Span.StartSeconds);
	Props->SetStringField(TEXT("tool_kind"), Span.ToolKind);
	Props->SetStringField(TEXT("tool_status"), Span.Status);

	if (bIncludeContent)
	{
		if (const TSharedPtr<FJsonValue> Input = CappedValue(Span.RawInput, MaxToolPayloadChars))
		{
			Props->SetField(TEXT("$ai_input_state"), Input);
		}
		TSharedPtr<FJsonValue> Output = CappedValue(Span.RawOutput, MaxToolPayloadChars);
		if (!Output.IsValid() && Span.Content.Num() > 0)
		{
			Output = CappedValue(MakeShared<FJsonValueArray>(Span.Content), MaxToolPayloadChars);
		}
		if (Output.IsValid())
		{
			Props->SetField(TEXT("$ai_output_state"), Output);
		}
		if (Span.Locations.Num() > 0)
		{
			Props->SetField(TEXT("locations"), CappedValue(MakeShared<FJsonValueArray>(Span.Locations), MaxToolPayloadChars));
		}
	}
	if (Span.Status == TEXT("failed"))
	{
		Props->SetBoolField(TEXT("$ai_is_error"), true);
		if (bIncludeContent)
		{
			const FString ErrorText = FirstTextOfToolContent(Span.Content);
			Props->SetStringField(TEXT("$ai_error"),
				ErrorText.IsEmpty() ? TEXT("tool failed") : Truncated(ErrorText, 1000));
		}
	}
	FNeoTelemetry::Get().Capture(TEXT("$ai_span"), Props);
}

void FNeoTelemetryTraces::EmitTurn(const FString& SessionId, FTurnState& Turn, const FString& StopReason, const TSharedPtr<FJsonObject>& Error)
{
	// Stragglers: tools that never reached completed/failed still deserve spans.
	for (const FString& ToolCallId : Turn.ToolOrder)
	{
		if (FToolSpan* Span = Turn.Tools.Find(ToolCallId); Span && !Span->bEmitted)
		{
			EmitSpan(SessionId, Turn, *Span);
		}
	}

	const double LatencySeconds = FPlatformTime::Seconds() - Turn.StartSeconds;
	const bool bIncludeContent = FNeoTelemetry::Get().IsAIContentEnabled();
	const FString* Model = SessionRealModel.Find(SessionId);
	if (!Model)
	{
		Model = SessionModel.Find(SessionId);
	}

	// Per-turn usage = cumulative-now minus cumulative-at-prompt.
	const FUsageSnapshot Cumulative = SessionUsage.FindRef(SessionId);
	const int64 TurnInputTokens = FMath::Max<int64>(0, Cumulative.InputTokens - Turn.UsageAtTurnStart.InputTokens);
	const int64 TurnOutputTokens = FMath::Max<int64>(0, Cumulative.OutputTokens - Turn.UsageAtTurnStart.OutputTokens);
	const int64 TurnCacheRead = FMath::Max<int64>(0, Cumulative.CacheReadTokens - Turn.UsageAtTurnStart.CacheReadTokens);
	const int64 TurnCacheWrite = FMath::Max<int64>(0, Cumulative.CacheWriteTokens - Turn.UsageAtTurnStart.CacheWriteTokens);
	double TurnCostUsd = 0.0;
	if (const double* AdapterTurnCost = SessionLastTurnCost.Find(SessionId))
	{
		TurnCostUsd = *AdapterTurnCost;
		SessionLastTurnCost.Remove(SessionId);
	}
	if (TurnCostUsd <= 0.0)
	{
		TurnCostUsd = FMath::Max(0.0, Cumulative.CostUsd - Turn.UsageAtTurnStart.CostUsd);
	}

	TArray<TSharedPtr<FJsonValue>> ToolsCalled;
	for (const FString& ToolCallId : Turn.ToolOrder)
	{
		if (const FToolSpan* Span = Turn.Tools.Find(ToolCallId))
		{
			const FString SafeToolName = bIncludeContent && !Span->Title.IsEmpty()
				? Span->Title
				: (Span->ToolKind.IsEmpty() ? TEXT("tool_call") : Span->ToolKind);
			ToolsCalled.Add(MakeShared<FJsonValueString>(SafeToolName));
		}
	}

	const TArray<TSharedPtr<FJsonValue>> InputMessages = bIncludeContent
		? MessageArray(TEXT("user"), Turn.PromptText)
		: TArray<TSharedPtr<FJsonValue>>();
	const TArray<TSharedPtr<FJsonValue>> OutputMessages = bIncludeContent
		? MessageArray(TEXT("assistant"), Turn.AssistantText, Turn.ThoughtText)
		: TArray<TSharedPtr<FJsonValue>>();

	// --- $ai_generation: the turn's LLM work -------------------------------
	{
		TSharedRef<FJsonObject> Props = TraceBaseProps(SessionId, Turn);
		Props->SetStringField(TEXT("$ai_span_id"), NewTraceGuid());
		Props->SetStringField(TEXT("$ai_span_name"), TEXT("agent_turn"));
		Props->SetStringField(TEXT("$ai_provider"), Turn.AgentName);
		Props->SetStringField(TEXT("$ai_model"), Model ? *Model : Turn.AgentName);
		if (bIncludeContent)
		{
			Props->SetArrayField(TEXT("$ai_input"), InputMessages);
			Props->SetArrayField(TEXT("$ai_output_choices"), OutputMessages);
		}
		Props->SetNumberField(TEXT("$ai_latency"), LatencySeconds);
		Props->SetStringField(TEXT("$ai_stop_reason"), StopReason);
		if (TurnInputTokens + TurnOutputTokens + TurnCacheRead + TurnCacheWrite > 0)
		{
			Props->SetNumberField(TEXT("$ai_input_tokens"), static_cast<double>(TurnInputTokens));
			Props->SetNumberField(TEXT("$ai_output_tokens"), static_cast<double>(TurnOutputTokens));
			Props->SetNumberField(TEXT("$ai_cache_read_input_tokens"), static_cast<double>(TurnCacheRead));
			Props->SetNumberField(TEXT("$ai_cache_creation_input_tokens"), static_cast<double>(TurnCacheWrite));
			// Anthropic semantics: input_tokens excludes cache reads/writes.
			Props->SetBoolField(TEXT("$ai_cache_reporting_exclusive"), true);
		}
		if (TurnCostUsd > 0.0)
		{
			Props->SetNumberField(TEXT("$ai_total_cost_usd"), TurnCostUsd);
		}
		if (ToolsCalled.Num() > 0)
		{
			Props->SetArrayField(TEXT("$ai_tools_called"), ToolsCalled);
			Props->SetNumberField(TEXT("$ai_tool_call_count"), ToolsCalled.Num());
		}
		if (Turn.ContextTokensUsed >= 0)
		{
			Props->SetNumberField(TEXT("context_tokens_used"), static_cast<double>(Turn.ContextTokensUsed));
		}
		if (Turn.ContextWindowSize >= 0)
		{
			Props->SetNumberField(TEXT("context_window_size"), static_cast<double>(Turn.ContextWindowSize));
		}
		if (Turn.PermissionsRequested > 0)
		{
			Props->SetNumberField(TEXT("permissions_requested"), Turn.PermissionsRequested);
			Props->SetNumberField(TEXT("permissions_cancelled"), Turn.PermissionsCancelled);
		}
		if (Error.IsValid())
		{
			Props->SetBoolField(TEXT("$ai_is_error"), true);
			Props->SetField(TEXT("$ai_error"), MakeShared<FJsonValueObject>(Error));
		}
		FNeoTelemetry::Get().Capture(TEXT("$ai_generation"), Props);
	}

	// --- $ai_trace: turn summary (controls the trace row's metadata) -------
	{
		TSharedRef<FJsonObject> Props = TraceBaseProps(SessionId, Turn);
		Props->SetStringField(TEXT("$ai_span_name"), FString::Printf(TEXT("%s turn"), *Turn.AgentName));
		if (bIncludeContent)
		{
			Props->SetArrayField(TEXT("$ai_input_state"), InputMessages);
			Props->SetArrayField(TEXT("$ai_output_state"), OutputMessages);
		}
		Props->SetNumberField(TEXT("$ai_latency"), LatencySeconds);
		Props->SetStringField(TEXT("$ai_stop_reason"), StopReason);
		if (bIncludeContent && Turn.PlanEntries.Num() > 0)
		{
			Props->SetField(TEXT("plan"), CappedValue(MakeShared<FJsonValueArray>(Turn.PlanEntries), MaxToolPayloadChars));
		}
		if (Error.IsValid())
		{
			Props->SetBoolField(TEXT("$ai_is_error"), true);
			Props->SetField(TEXT("$ai_error"), MakeShared<FJsonValueObject>(Error));
		}
		FNeoTelemetry::Get().Capture(TEXT("$ai_trace"), Props);
	}

	Turn = FTurnState(); // bActive=false; session entry stays for the next prompt
}
