// Copyright 2026 Betide Studio. All Rights Reserved.

#include "AgentRuntime/ACPSessionUpdateProcessor.h"
#include "AgentRuntime/AssistantImageCapture.h"
#include "AgentRuntime/ACPTranscriptReducer.h"

#include "ACPSessionManager.h"
#include "ACPSettings.h"
#include "Dom/JsonObject.h"
#include "NeoStackAIModule.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace ACPSessionUpdateProcessorPrivate
{
// Both initial calls and later updates can carry input. Missing fields leave
// the previously stored input intact; malformed/non-object input is ignored.
static void ParseToolArguments(const TSharedPtr<FJsonObject>& Object, FString& Out)
{
	const TSharedPtr<FJsonObject>* Arguments = nullptr;
	if (!Object->TryGetObjectField(TEXT("rawInput"), Arguments))
		Object->TryGetObjectField(TEXT("arguments"), Arguments);
	if (Arguments && Arguments->IsValid() && !(*Arguments)->Values.IsEmpty())
		FJsonSerializer::Serialize(Arguments->ToSharedRef(), TJsonWriterFactory<>::Create(&Out));
}

// Parse a tool_call.locations[] array from a tool_call or tool_call_update payload.
// Schema (ACP tool-calls protocol doc): [{ "path": "...", "line": 12 }, ...]. Path is required;
// line is optional (we store INDEX_NONE when absent). Silently skips entries with missing/empty path.
static void ParseToolCallLocations(const TSharedPtr<FJsonObject>& UpdateObj, TArray<FACPToolCallLocation>& OutLocations)
{
	const TArray<TSharedPtr<FJsonValue>>* LocationsArray = nullptr;
	if (!UpdateObj->TryGetArrayField(TEXT("locations"), LocationsArray) || !LocationsArray)
	{
		return;
	}

	for (const TSharedPtr<FJsonValue>& Entry : *LocationsArray)
	{
		const TSharedPtr<FJsonObject>* LocObjPtr = nullptr;
		if (!Entry.IsValid() || !Entry->TryGetObject(LocObjPtr) || !LocObjPtr || !LocObjPtr->IsValid())
		{
			continue;
		}

		FACPToolCallLocation Loc;
		if (!(*LocObjPtr)->TryGetStringField(TEXT("path"), Loc.Path) || Loc.Path.IsEmpty())
		{
			continue;
		}

		// Line is optional; spec uses 1-based numbering. Default INDEX_NONE = "no line provided".
		double LineDouble = 0.0;
		if ((*LocObjPtr)->TryGetNumberField(TEXT("line"), LineDouble))
		{
			Loc.Line = static_cast<int32>(LineDouble);
		}

		OutLocations.Add(MoveTemp(Loc));
	}
}

// Helper to strip ANSI escape sequences from text (terminal color codes, etc.)
static FString StripAnsiCodes(const FString& Input)
{
	FString Result;
	Result.Reserve(Input.Len());

	bool bInEscape = false;
	for (int32 i = 0; i < Input.Len(); ++i)
	{
		TCHAR C = Input[i];

		if (C == 0x1B) // ESC character
		{
			bInEscape = true;
			continue;
		}

		if (bInEscape)
		{
			// ANSI escape sequences end with a letter (a-zA-Z)
			if ((C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z'))
			{
				bInEscape = false;
			}
			continue;
		}

		Result.AppendChar(C);
	}

	return Result;
}
} // namespace ACPSessionUpdateProcessorPrivate

void FACPSessionUpdateProcessor::Process(TSharedPtr<FJsonObject> Params,
	const FACPSessionUpdateParseContext& Context, FACPSessionUpdateParseState& State,
	const FACPSessionUpdateSink& Sink)
{
	using namespace ACPSessionUpdateProcessorPrivate;
	if (!Params.IsValid())
	{
		return;
	}

	FACPSessionUpdate Update;

	// Track source session for manager-side routing.
	if (!Params->TryGetStringField(TEXT("sessionId"), Update.SessionId))
	{
		Params->TryGetStringField(TEXT("id"), Update.SessionId);
	}

	// ACP spec: params contains sessionId and update object
	// The update object has sessionUpdate (type) and content
	// OpenRouter uses flat format with type/text at top level
	TSharedPtr<FJsonObject> UpdateObj;
	if (Params->HasField(TEXT("update")))
	{
		UpdateObj = Params->GetObjectField(TEXT("update"));
	}
	else
	{
		// Fallback: flat format (OpenRouter agent uses type/text at top level)
		UpdateObj = Params;
	}


	// Get the update type - ACP uses "sessionUpdate", legacy uses "type"
	FString UpdateType;
	if (!UpdateObj->TryGetStringField(TEXT("sessionUpdate"), UpdateType))
	{
		UpdateObj->TryGetStringField(TEXT("type"), UpdateType);
	}

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPClient: Processing session update type: '%s'"), *UpdateType);

	if (UpdateType == TEXT("agent_message_chunk"))
	{
		// Check for system status messages (e.g., compaction events) via _meta.systemStatus
		bool bIsSystemStatus = false;
		if (UpdateObj->HasField(TEXT("_meta")))
		{
			TSharedPtr<FJsonObject> Meta = UpdateObj->GetObjectField(TEXT("_meta"));
			if (Meta.IsValid() && Meta->HasField(TEXT("systemStatus")))
			{
				bIsSystemStatus = true;
				Update.SystemStatus = Meta->GetStringField(TEXT("systemStatus"));
			}
		}

		if (bIsSystemStatus)
		{
			// System status message — render as inline status indicator (not regular text)
			Update.UpdateType = EACPUpdateType::AgentMessageChunk;
			Update.bIsSystemStatus = true;
			if (UpdateObj->HasField(TEXT("content")))
			{
				TSharedPtr<FJsonObject> Content = UpdateObj->GetObjectField(TEXT("content"));
				if (Content.IsValid())
				{
					Update.TextChunk = Content->GetStringField(TEXT("text"));
				}
			}
			else UpdateObj->TryGetStringField(TEXT("text"), Update.TextChunk);
			UE_LOG(LogNeoStackAI, Log, TEXT("ACPClient: System status: '%s' — %s"), *Update.SystemStatus, *Update.TextChunk);
		}
		else
		{
			Update.UpdateType = EACPUpdateType::AgentMessageChunk;
			// ACP format: content.text, legacy: text
			if (UpdateObj->HasField(TEXT("content")))
			{
				TSharedPtr<FJsonObject> Content = UpdateObj->GetObjectField(TEXT("content"));
				if (Content.IsValid())
				{
					FString Kind;
					if (Content->TryGetStringField(TEXT("type"), Kind) && Kind == TEXT("image"))
						Update.AssistantImage = NeoStackAssistantImages::Describe(*Content);
					else Update.TextChunk = StripAnsiCodes(Content->GetStringField(TEXT("text")));
				}
			}
			else
			{
				Update.TextChunk = StripAnsiCodes(UpdateObj->GetStringField(TEXT("text")));
			}
			UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPClient: Parsed message chunk: '%s'"), *Update.TextChunk);
		}
	}
	else if (UpdateType == TEXT("agent_thought_chunk"))
	{
		Update.UpdateType = EACPUpdateType::AgentThoughtChunk;
		if (UpdateObj->HasField(TEXT("content")))
		{
			TSharedPtr<FJsonObject> Content = UpdateObj->GetObjectField(TEXT("content"));
			if (Content.IsValid())
			{
				Update.TextChunk = StripAnsiCodes(Content->GetStringField(TEXT("text")));
			}
		}
		else
		{
			Update.TextChunk = StripAnsiCodes(UpdateObj->GetStringField(TEXT("text")));
		}
	}
	else if (UpdateType == TEXT("user_message_chunk"))
	{
		// User messages arrive during session/load history replay
		Update.UpdateType = EACPUpdateType::UserMessageChunk;
		if (UpdateObj->HasField(TEXT("content")))
		{
			TSharedPtr<FJsonObject> Content = UpdateObj->GetObjectField(TEXT("content"));
			if (Content.IsValid())
			{
				Update.TextChunk = Content->GetStringField(TEXT("text"));
			}
		}
		else
		{
			Update.TextChunk = UpdateObj->GetStringField(TEXT("text"));
		}
		UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPClient: User message chunk during replay: '%s'"), *Update.TextChunk.Left(100));
	}
	else if (UpdateType == TEXT("tool_call"))
	{
		Update.UpdateType = EACPUpdateType::ToolCall;

		// Claude Code uses "toolCallId", legacy uses "id"
		if (!UpdateObj->TryGetStringField(TEXT("toolCallId"), Update.ToolCallId))
		{
			UpdateObj->TryGetStringField(TEXT("id"), Update.ToolCallId);
		}

		// Get tool name - try multiple locations:
		// 1. _meta.claudeCode.toolName (Claude Code format)
		// 2. title (display name)
		// 3. name (legacy)
		if (UpdateObj->HasField(TEXT("_meta")))
		{
			TSharedPtr<FJsonObject> Meta = UpdateObj->GetObjectField(TEXT("_meta"));
			if (Meta.IsValid() && Meta->HasField(TEXT("claudeCode")))
			{
				TSharedPtr<FJsonObject> ClaudeCode = Meta->GetObjectField(TEXT("claudeCode"));
				if (ClaudeCode.IsValid())
				{
					ClaudeCode->TryGetStringField(TEXT("toolName"), Update.ToolName);
					ClaudeCode->TryGetStringField(TEXT("parentToolCallId"), Update.ParentToolCallId);
				}
			}
		}

		// Fall back to title or name if toolName not found
		if (Update.ToolName.IsEmpty())
		{
			if (!UpdateObj->TryGetStringField(TEXT("title"), Update.ToolName))
			{
				UpdateObj->TryGetStringField(TEXT("name"), Update.ToolName);
			}
		}

		// If ToolName is empty or just "{}" (Gemini CLI quirk), extract from toolCallId
		if (Update.ToolName.IsEmpty() || Update.ToolName == TEXT("{}"))
		{
			// toolCallId format: "toolname-timestamp" (e.g., "read_asset-1768495861936")
			FString ExtractedName = Update.ToolCallId;
			int32 DashIndex;
			if (ExtractedName.FindLastChar(TEXT('-'), DashIndex))
			{
				ExtractedName = ExtractedName.Left(DashIndex);
			}
			if (!ExtractedName.IsEmpty())
			{
				Update.ToolName = ExtractedName;
			}
		}

		ParseToolArguments(UpdateObj, Update.ToolArguments);

		// ACP spec: tool call kind and status
		UpdateObj->TryGetStringField(TEXT("kind"), Update.ToolCallKind);
		UpdateObj->TryGetStringField(TEXT("status"), Update.ToolCallStatus);

		// ACP spec tool_call.locations[] — surface file:line pointers the agent declared.
		ParseToolCallLocations(UpdateObj, Update.Locations);

		UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPClient: Tool call - ID: %s, Name: %s, Kind: %s, Locations: %d"),
			*Update.ToolCallId, *Update.ToolName, *Update.ToolCallKind, Update.Locations.Num());
	}
	else if (UpdateType == TEXT("tool_call_update"))
	{
		// Live native delivery and persisted transcript replay must interpret the
		// same bounded tool envelope, including Codex rawOutput MCP content.
		NeoStackTranscript::FParsedTranscriptUpdate Parsed; FString Error;
		if (NeoStackTranscript::ParseTranscriptUpdate(Params, Parsed, Error) != NeoStackTranscript::ETranscriptParseResult::Transcript)
		{
			UE_LOG(LogNeoStackAI, Warning, TEXT("ACPClient: Ignored invalid tool update: %s"), *Error);
			return;
		}
		Update = MoveTemp(Parsed.Update);
	}
	else if (UpdateType == TEXT("plan"))
	{
		Update.UpdateType = EACPUpdateType::Plan;

		// Parse plan entries
		const TArray<TSharedPtr<FJsonValue>>* EntriesArray = nullptr;

		// Try content.entries (ACP format) or entries directly
		if (UpdateObj->HasField(TEXT("content")))
		{
			TSharedPtr<FJsonObject> Content = UpdateObj->GetObjectField(TEXT("content"));
			if (Content.IsValid())
			{
				Content->TryGetArrayField(TEXT("entries"), EntriesArray);
			}
		}
		if (!EntriesArray)
		{
			UpdateObj->TryGetArrayField(TEXT("entries"), EntriesArray);
		}

		if (EntriesArray)
		{
			for (const TSharedPtr<FJsonValue>& EntryValue : *EntriesArray)
			{
				TSharedPtr<FJsonObject> EntryObj = EntryValue->AsObject();
				if (!EntryObj.IsValid())
				{
					continue;
				}

				FACPPlanEntry Entry;
				EntryObj->TryGetStringField(TEXT("content"), Entry.Content);
				EntryObj->TryGetStringField(TEXT("activeForm"), Entry.ActiveForm);

				// Parse priority
				FString PriorityStr;
				if (EntryObj->TryGetStringField(TEXT("priority"), PriorityStr))
				{
					if (PriorityStr == TEXT("high"))
					{
						Entry.Priority = EACPPlanEntryPriority::High;
					}
					else if (PriorityStr == TEXT("low"))
					{
						Entry.Priority = EACPPlanEntryPriority::Low;
					}
					else
					{
						Entry.Priority = EACPPlanEntryPriority::Medium;
					}
				}

				// Parse status
				FString StatusStr;
				if (EntryObj->TryGetStringField(TEXT("status"), StatusStr))
				{
					if (StatusStr == TEXT("completed"))
					{
						Entry.Status = EACPPlanEntryStatus::Completed;
					}
					else if (StatusStr == TEXT("in_progress"))
					{
						Entry.Status = EACPPlanEntryStatus::InProgress;
					}
					else
					{
						Entry.Status = EACPPlanEntryStatus::Pending;
					}
				}

				Update.Plan.Entries.Add(Entry);
			}

			UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPClient: Plan update - %d entries, %d completed"),
				Update.Plan.Entries.Num(), Update.Plan.GetCompletedCount());
		}
	}
	else if (UpdateType == TEXT("error"))
	{
		Update.UpdateType = EACPUpdateType::Error;
		Update.ErrorCode = UpdateObj->GetIntegerField(TEXT("code"));
		Update.ErrorMessage = UpdateObj->GetStringField(TEXT("message"));

		// Check for more detailed message in data (agents use different field names)
		if (UpdateObj->HasField(TEXT("data")))
		{
			TSharedPtr<FJsonObject> ErrorData = UpdateObj->GetObjectField(TEXT("data"));
			if (ErrorData.IsValid())
			{
				FString DetailedMessage;
				// Try data.message first (Codex CLI)
				if (ErrorData->TryGetStringField(TEXT("message"), DetailedMessage) && !DetailedMessage.IsEmpty())
				{
					Update.ErrorMessage = DetailedMessage;
				}
				// Try data.details (Gemini CLI)
				else if (ErrorData->TryGetStringField(TEXT("details"), DetailedMessage) && !DetailedMessage.IsEmpty())
				{
					Update.ErrorMessage = DetailedMessage;
				}
			}
		}
	}
	else if (UpdateType == TEXT("available_commands_update"))
	{
		// Parse available slash commands
		State.AvailableCommands.Empty();

		const TArray<TSharedPtr<FJsonValue>>* CommandsArray = nullptr;

		// Try content.availableCommands (ACP format) or availableCommands directly
		if (UpdateObj->HasField(TEXT("content")))
		{
			TSharedPtr<FJsonObject> Content = UpdateObj->GetObjectField(TEXT("content"));
			if (Content.IsValid())
			{
				Content->TryGetArrayField(TEXT("availableCommands"), CommandsArray);
			}
		}
		if (!CommandsArray)
		{
			UpdateObj->TryGetArrayField(TEXT("availableCommands"), CommandsArray);
		}

		if (CommandsArray)
		{
			for (const TSharedPtr<FJsonValue>& CmdValue : *CommandsArray)
			{
				TSharedPtr<FJsonObject> CmdObj = CmdValue->AsObject();
				if (!CmdObj.IsValid())
				{
					continue;
				}

				FACPSlashCommand Command;
				CmdObj->TryGetStringField(TEXT("name"), Command.Name);
				CmdObj->TryGetStringField(TEXT("description"), Command.Description);

				// Parse input hint if present (input can be null or an object)
				const TSharedPtr<FJsonObject>* InputObjPtr = nullptr;
				if (CmdObj->TryGetObjectField(TEXT("input"), InputObjPtr) && InputObjPtr && InputObjPtr->IsValid())
				{
					(*InputObjPtr)->TryGetStringField(TEXT("hint"), Command.InputHint);
				}

				if (!Command.Name.IsEmpty())
				{
					State.AvailableCommands.Add(Command);
				}
			}

			UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPClient: Received %d available commands"), State.AvailableCommands.Num());
			if (Sink.OnCommandsAvailable)
			{
				Sink.OnCommandsAvailable(State.AvailableCommands);
			}
		}

		return; // Don't broadcast as regular session update
	}
	else if (UpdateType == TEXT("current_mode_update"))
	{
		// Mode changed - update our state. The ACP schema's field is a flat
		// camelCase `currentModeId` (CurrentModeUpdate); the legacy
		// content.modeId / modeId spellings are kept as fallbacks for older
		// adapters.
		FString NewModeId;
		UpdateObj->TryGetStringField(TEXT("currentModeId"), NewModeId);
		if (NewModeId.IsEmpty() && UpdateObj->HasField(TEXT("content")))
		{
			TSharedPtr<FJsonObject> Content = UpdateObj->GetObjectField(TEXT("content"));
			if (Content.IsValid())
			{
				Content->TryGetStringField(TEXT("modeId"), NewModeId);
			}
		}
		if (NewModeId.IsEmpty())
		{
			UpdateObj->TryGetStringField(TEXT("modeId"), NewModeId);
		}

		if (!NewModeId.IsEmpty())
		{
			State.ModeState.CurrentModeId = NewModeId;
			UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPClient: Session mode changed to: %s"), *NewModeId);
			if (Sink.OnModeChanged)
			{
				Sink.OnModeChanged(NewModeId);
			}
		}
		return; // Don't broadcast as session update
	}
	else if (UpdateType == TEXT("usage_update"))
	{
		Update.UpdateType = EACPUpdateType::UsageUpdate;

		// Parse context window info (required per ACP spec)
		int32 ContextUsed = 0, ContextSize = 0;
		if (UpdateObj->TryGetNumberField(TEXT("used"), ContextUsed))
		{
			Update.Usage.ContextUsed = ContextUsed;
		}
		if (UpdateObj->TryGetNumberField(TEXT("size"), ContextSize))
		{
			Update.Usage.ContextSize = ContextSize;
		}

		// Parse cost info (optional per ACP spec)
		if (UpdateObj->HasField(TEXT("cost")))
		{
			TSharedPtr<FJsonObject> CostObj = UpdateObj->GetObjectField(TEXT("cost"));
			if (CostObj.IsValid())
			{
				double CostAmount = 0.0;
				FString CostCurrency = TEXT("USD");
				CostObj->TryGetNumberField(TEXT("amount"), CostAmount);
				CostObj->TryGetStringField(TEXT("currency"), CostCurrency);

				Update.Usage.CostAmount = CostAmount;
				Update.Usage.CostCurrency = CostCurrency;
			}
		}

		// Parse detailed token breakdown from _meta (sent by our adapter)
		if (UpdateObj->HasField(TEXT("_meta")))
		{
			TSharedPtr<FJsonObject> Meta = UpdateObj->GetObjectField(TEXT("_meta"));
			if (Meta.IsValid())
			{
				int32 InTok = 0, OutTok = 0, CacheRead = 0, CacheCreate = 0;
				Meta->TryGetNumberField(TEXT("inputTokens"), InTok);
				Meta->TryGetNumberField(TEXT("outputTokens"), OutTok);
				Meta->TryGetNumberField(TEXT("cacheReadTokens"), CacheRead);
				Meta->TryGetNumberField(TEXT("cacheCreationTokens"), CacheCreate);

				Update.Usage.InputTokens = InTok;
				Update.Usage.OutputTokens = OutTok;
				Update.Usage.CacheReadTokens = CacheRead;
				Update.Usage.CacheCreationTokens = CacheCreate;
				Update.Usage.CachedTokens = CacheRead + CacheCreate;
				Update.Usage.TotalTokens = InTok + OutTok;

				// Result-only fields
				double TotalCost = 0.0, TurnCost = 0.0;
				int32 NumTurns = 0, DurationMs = 0;
				Meta->TryGetNumberField(TEXT("totalCostUSD"), TotalCost);
				Meta->TryGetNumberField(TEXT("turnCostUSD"), TurnCost);
				Meta->TryGetNumberField(TEXT("numTurns"), NumTurns);
				Meta->TryGetNumberField(TEXT("durationMs"), DurationMs);
				Update.Usage.TurnCostUSD = TurnCost;
				Update.Usage.NumTurns = NumTurns;
				Update.Usage.DurationMs = DurationMs;

				// Per-model breakdown
				if (Meta->HasField(TEXT("modelUsage")))
				{
					TSharedPtr<FJsonObject> ModelObj = Meta->GetObjectField(TEXT("modelUsage"));
					if (ModelObj.IsValid())
					{
						Update.Usage.ModelUsage.Empty();
						for (const auto& Pair : ModelObj->Values)
						{
							TSharedPtr<FJsonObject> MU = Pair.Value->AsObject();
							if (!MU.IsValid()) continue;

							FModelUsageEntry Entry;
							Entry.ModelName = Pair.Key;
							MU->TryGetNumberField(TEXT("inputTokens"), Entry.InputTokens);
							MU->TryGetNumberField(TEXT("outputTokens"), Entry.OutputTokens);
							MU->TryGetNumberField(TEXT("cacheReadTokens"), Entry.CacheReadTokens);
							MU->TryGetNumberField(TEXT("cacheCreationTokens"), Entry.CacheCreationTokens);
							MU->TryGetNumberField(TEXT("costUSD"), Entry.CostUSD);
							MU->TryGetNumberField(TEXT("contextWindow"), Entry.ContextWindow);
							MU->TryGetNumberField(TEXT("maxOutputTokens"), Entry.MaxOutputTokens);
							MU->TryGetNumberField(TEXT("webSearchRequests"), Entry.WebSearchRequests);
							Update.Usage.ModelUsage.Add(MoveTemp(Entry));
						}
					}
				}
			}
		}

		// Update cumulative session usage
		State.Usage.ContextUsed = ContextUsed;
		State.Usage.ContextSize = ContextSize;
		State.Usage.InputTokens = Update.Usage.InputTokens;
		State.Usage.OutputTokens = Update.Usage.OutputTokens;
		State.Usage.CacheReadTokens = Update.Usage.CacheReadTokens;
		State.Usage.CacheCreationTokens = Update.Usage.CacheCreationTokens;
		State.Usage.CachedTokens = Update.Usage.CachedTokens;
		State.Usage.TotalTokens = Update.Usage.TotalTokens;
		State.Usage.TurnCostUSD = Update.Usage.TurnCostUSD;
		State.Usage.NumTurns = Update.Usage.NumTurns;
		State.Usage.DurationMs = Update.Usage.DurationMs;
		State.Usage.ModelUsage = Update.Usage.ModelUsage;
		if (Update.Usage.CostAmount > 0.0)
		{
			State.Usage.CostAmount = Update.Usage.CostAmount;
			State.Usage.CostCurrency = Update.Usage.CostCurrency;
		}

		UE_LOG(LogNeoStackAI, Log, TEXT("ACPClient: Usage update - Context: %d/%d, In: %d, Out: %d, Cache: %d+%d, Cost: %s"),
			ContextUsed, ContextSize, Update.Usage.InputTokens, Update.Usage.OutputTokens,
			Update.Usage.CacheReadTokens, Update.Usage.CacheCreationTokens,
			*Update.Usage.GetFormattedCost());
	}
	else if (UpdateType == TEXT("config_option_update"))
	{
		// Unified config options — parse and feed into existing model/mode/thinking infrastructure
		const TArray<TSharedPtr<FJsonValue>>* ConfigArray = nullptr;
		UpdateObj->TryGetArrayField(TEXT("configOptions"), ConfigArray);
		if (!ConfigArray)
		{
			return;
		}

		State.ConfigOptions = *ConfigArray;
		State.BooleanOptions.Empty();

		bool bFoundReasoningConfig = false;
		bool bFoundModels = false;
		bool bFoundModes = false;
		for (const TSharedPtr<FJsonValue>& OptionValue : *ConfigArray)
		{
			TSharedPtr<FJsonObject> OptionObj = OptionValue->AsObject();
			if (!OptionObj.IsValid())
			{
				continue;
			}

			FString OptionId, Category, CurrentValue;
			OptionObj->TryGetStringField(TEXT("id"), OptionId);
			OptionObj->TryGetStringField(TEXT("category"), Category);
			OptionObj->TryGetStringField(TEXT("currentValue"), CurrentValue);

			const TArray<TSharedPtr<FJsonValue>>* OptionsArray = nullptr;
			OptionObj->TryGetArrayField(TEXT("options"), OptionsArray);

			if (Category == TEXT("model") && OptionsArray)
			{
				// Agent provides models via configOptions — use unified config path
				State.bUsesConfigOptions = true;
				bFoundModels = true;
				State.ModelState.AvailableModels.Empty();
				State.ModelState.CurrentModelId = CurrentValue;

				for (const TSharedPtr<FJsonValue>& OptValue : *OptionsArray)
				{
					TSharedPtr<FJsonObject> OptObj = OptValue->AsObject();
					if (!OptObj.IsValid()) continue;

					FACPModelInfo ModelInfo;
					OptObj->TryGetStringField(TEXT("value"), ModelInfo.ModelId);
					OptObj->TryGetStringField(TEXT("name"), ModelInfo.Name);
					OptObj->TryGetStringField(TEXT("description"), ModelInfo.Description);
					State.ModelState.AvailableModels.Add(ModelInfo);
				}

				UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPClient: config_option_update - %d models, current: %s"),
					State.ModelState.AvailableModels.Num(), *CurrentValue);
			}
			else if (Category == TEXT("mode") && OptionsArray)
			{
				// Convert to State.ModeState for existing mode selector UI
				bFoundModes = true;
				State.ModeState.AvailableModes.Empty();
				State.ModeState.CurrentModeId = CurrentValue;

				for (const TSharedPtr<FJsonValue>& OptValue : *OptionsArray)
				{
					TSharedPtr<FJsonObject> OptObj = OptValue->AsObject();
					if (!OptObj.IsValid()) continue;

					FACPSessionMode ModeInfo;
					OptObj->TryGetStringField(TEXT("value"), ModeInfo.ModeId);
					OptObj->TryGetStringField(TEXT("name"), ModeInfo.Name);
					OptObj->TryGetStringField(TEXT("description"), ModeInfo.Description);
					State.ModeState.AvailableModes.Add(ModeInfo);
				}

				UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPClient: config_option_update - %d modes, current: %s"),
					State.ModeState.AvailableModes.Num(), *CurrentValue);
			}
			// ACP spec: boolean config options (UNSTABLE)
			FString OptionType;
			OptionObj->TryGetStringField(TEXT("type"), OptionType);
			if (OptionType == TEXT("boolean"))
			{
				bool bCurrentBool = false;
				OptionObj->TryGetBoolField(TEXT("currentValue"), bCurrentBool);
				State.BooleanOptions.Add(OptionId, bCurrentBool);
				UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPClient: Boolean config option '%s' = %s"),
					*OptionId, bCurrentBool ? TEXT("true") : TEXT("false"));
				continue; // Boolean options don't have select options array
			}

			if (Category == TEXT("thought_level") && OptionsArray)
			{
				bFoundReasoningConfig = true;
				// Reasoning effort options for agents like Codex
				State.ReasoningOptionId = OptionId.IsEmpty() ? TEXT("thinking") : OptionId;
				State.ReasoningEfforts.Empty();
				State.ReasoningEffort = CurrentValue;

				for (const TSharedPtr<FJsonValue>& OptValue : *OptionsArray)
				{
					TSharedPtr<FJsonObject> OptObj = OptValue->AsObject();
					if (!OptObj.IsValid()) continue;

					FString Value;
					OptObj->TryGetStringField(TEXT("value"), Value);
					if (!Value.IsEmpty())
					{
						State.ReasoningEfforts.Add(Value);
					}
				}

				UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPClient: config_option_update - %d reasoning options, current: %s"),
					State.ReasoningEfforts.Num(), *CurrentValue);

				// Reapply persisted reasoning level if available and supported.
					if (UACPSettings* Settings = UACPSettings::Get())
					{
						FString SavedReasoning = Settings->GetSavedReasoningForAgent(Context.AgentName);
						if (!SavedReasoning.IsEmpty())
						{
							FString SavedThinkingValue = SavedReasoning == TEXT("none") ? TEXT("off") : SavedReasoning;
							if (State.ReasoningEfforts.Contains(SavedThinkingValue)
								&& SavedThinkingValue != State.ReasoningEffort)
							{
								if (Sink.RequestReasoningEffort)
								{
									Sink.RequestReasoningEffort(State.ReasoningOptionId, SavedThinkingValue);
								}
							}
						}
				}
			}
		}

		if (!bFoundReasoningConfig)
		{
			State.ReasoningEfforts.Empty();
			State.ReasoningEffort.Empty();
			State.ReasoningOptionId.Empty();
		}

		// Broadcast AFTER all configOptions are parsed so reasoning
		// state is set before the models push checks SupportsReasoningEffortControl()
		if (bFoundModels)
		{
			if (Sink.OnModelsAvailable)
			{
				Sink.OnModelsAvailable(State.ModelState);
			}
		}
		if (bFoundModes)
		{
			if (Sink.OnModesAvailable)
			{
				Sink.OnModesAvailable(State.ModeState);
			}
		}
		if (Sink.OnConfigOptionsAvailable)
		{
			Sink.OnConfigOptionsAvailable(State.ConfigOptions);
		}
		return; // Don't broadcast as regular session update
	}
	else if (UpdateType == TEXT("session_info_update"))
	{
		// ACP spec: session metadata update (title, updatedAt)
		FString Title;
		if (UpdateObj->HasField(TEXT("content")))
		{
			TSharedPtr<FJsonObject> Content = UpdateObj->GetObjectField(TEXT("content"));
			if (Content.IsValid())
			{
				Content->TryGetStringField(TEXT("title"), Title);
			}
		}
		else
		{
			UpdateObj->TryGetStringField(TEXT("title"), Title);
		}

		// Prefer the update's own session (shared clients serve several); the
		// client-global Context.FallbackUnrealSessionId is the single-session fallback.
		FString OwningUnrealSession = Context.ResolveUnrealSession(Update.SessionId);
		if (OwningUnrealSession.IsEmpty())
		{
			OwningUnrealSession = Context.FallbackUnrealSessionId;
		}
		if (!Title.IsEmpty() && !OwningUnrealSession.IsEmpty())
		{
			FACPSessionManager::Get().UpdateSessionTitle(OwningUnrealSession, Title);
			if (Sink.OnSessionInfoUpdated)
			{
				Sink.OnSessionInfoUpdated(OwningUnrealSession, Title);
			}
			UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPClient: Session title updated via agent: %s"), *Title);
		}
		return; // Don't broadcast as regular session update
	}
	else if (!UpdateType.IsEmpty())
	{
		// Log unknown update types so we can add support for them
		FString UpdateJson;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&UpdateJson);
		FJsonSerializer::Serialize(UpdateObj.ToSharedRef(), Writer);
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPClient: Unhandled session update type '%s': %s"), *UpdateType, *UpdateJson);
	}

	if (Sink.OnUpdate)

	{

		Sink.OnUpdate(Update);

	}
}
