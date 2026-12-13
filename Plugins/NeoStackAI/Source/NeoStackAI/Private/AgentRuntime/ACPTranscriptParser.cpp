// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/ACPTranscriptReducer.h"
#include "AgentRuntime/ReplayPresentation.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace NeoStackTranscript
{
namespace TranscriptParserPrivate
{
bool TextField(const FJsonObject& Object, const TCHAR* Name, bool Required = false, bool Nullable = false)
{
	const auto Value = Object.TryGetField(Name);
	return !Value ? !Required : Value->Type == EJson::String || (Nullable && Value->Type == EJson::Null);
}

TSharedPtr<FJsonObject> ReadOptionalObject(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name)
{
	const TSharedPtr<FJsonObject>* Value = nullptr;
	return Object && Object->TryGetObjectField(Name, Value) ? *Value : nullptr;
}

bool ObjectField(const FJsonObject& Object, const TCHAR* Name)
{
	const auto Value = Object.TryGetField(Name);
	return !Value || (Value->Type == EJson::Object && Value->AsObject());
}

bool ImageShape(const FJsonObject& Image, bool& Unrepresented)
{
	if (!TextField(Image, TEXT("data")) || !TextField(Image, TEXT("mimeType")) || !ObjectField(Image, TEXT("source"))) return false;
	FString Data;
	Image.TryGetStringField(TEXT("data"), Data);
	const TSharedPtr<FJsonObject>* Source = nullptr;
	if (Image.TryGetObjectField(TEXT("source"), Source))
	{
		if (!TextField(**Source, TEXT("data")) || !TextField(**Source, TEXT("media_type"))) return false;
		if (Data.IsEmpty()) (*Source)->TryGetStringField(TEXT("data"), Data);
	}
	Unrepresented |= Data.IsEmpty();
	return true;
}

bool ContentShape(const FJsonObject& Content, bool& Unrepresented)
{
	if (!TextField(Content, TEXT("type"), true)) return false;
	FString Type; Content.TryGetStringField(TEXT("type"), Type);
	if (Type.Equals(TEXT("text"), ESearchCase::CaseSensitive))
	{
		if (Content.HasField(TEXT("text"))) return TextField(Content, TEXT("text"), true);
		const TSharedPtr<FJsonObject>* Inner = nullptr;
		return Content.TryGetObjectField(TEXT("content"), Inner) && TextField(**Inner, TEXT("text"), true);
	}
	if (Type.Equals(TEXT("image"), ESearchCase::CaseSensitive)) return ImageShape(Content, Unrepresented);
	if (Type.Equals(TEXT("content"), ESearchCase::CaseSensitive))
	{
		const TSharedPtr<FJsonObject>* Inner = nullptr;
		if (!Content.TryGetObjectField(TEXT("content"), Inner) || !TextField(**Inner, TEXT("type"), true)) return false;
		FString InnerType; (*Inner)->TryGetStringField(TEXT("type"), InnerType);
		if (InnerType.Equals(TEXT("text"), ESearchCase::CaseSensitive)) return TextField(**Inner, TEXT("text"), true);
		if (InnerType.Equals(TEXT("image"), ESearchCase::CaseSensitive)) return ImageShape(**Inner, Unrepresented);
		Unrepresented = true;
		return true;
	}
	if (Type.Equals(TEXT("diff"), ESearchCase::CaseSensitive))
		return TextField(Content, TEXT("path"), true) && TextField(Content, TEXT("oldText"), false, true)
			&& TextField(Content, TEXT("newText"), true);
	if (Type.Equals(TEXT("terminal"), ESearchCase::CaseSensitive)) return TextField(Content, TEXT("terminalId"), true);
	Unrepresented = true;
	return true;
}

bool UpdateShape(const TSharedPtr<FJsonObject>& Object, const FString& Type, FParsedTranscriptUpdate& Out)
{
	for (const TCHAR* Name : {TEXT("toolCallId"), TEXT("id"), TEXT("title"), TEXT("name"), TEXT("kind"), TEXT("status")})
		if (!TextField(*Object, Name)) return false;
	if (!ObjectField(*Object, TEXT("_meta"))) return false;
	if (const auto Meta = ReadOptionalObject(Object, TEXT("_meta")))
	{
		if (!TextField(*Meta, TEXT("systemStatus")) || !ObjectField(*Meta, TEXT("claudeCode"))) return false;
		if (const auto Claude = ReadOptionalObject(Meta, TEXT("claudeCode")))
			if (!TextField(*Claude, TEXT("toolName")) || !TextField(*Claude, TEXT("parentToolCallId"))) return false;
	}
	if (Type.Equals(TEXT("agent_message_chunk"), ESearchCase::CaseSensitive)
		|| Type.Equals(TEXT("agent_thought_chunk"), ESearchCase::CaseSensitive)
		|| Type.Equals(TEXT("user_message_chunk"), ESearchCase::CaseSensitive))
	{
		if (!Object->HasField(TEXT("content"))) return TextField(*Object, TEXT("text"), true);
		const auto Content = ReadOptionalObject(Object, TEXT("content"));
		if (!Content || !TextField(*Content, TEXT("type"))) return false;
		FString ContentType; Content->TryGetStringField(TEXT("type"), ContentType);
		const bool NonText = !ContentType.IsEmpty() && !ContentType.Equals(TEXT("text"), ESearchCase::CaseSensitive);
		if (NonText)
		{
			Out.bHasNonTextUserContent = Type.Equals(TEXT("user_message_chunk"), ESearchCase::CaseSensitive);
			Out.bHasUnrepresentedContent = true;
			return true;
		}
		return TextField(*Content, TEXT("text"), true);
	}
	if (Type.Equals(TEXT("error"), ESearchCase::CaseSensitive))
	{
		const auto Code = Object->TryGetField(TEXT("code"));
		double Number = 0;
		if (!Code || Code->Type != EJson::Number || !Code->TryGetNumber(Number) || !FMath::IsFinite(Number)
			|| Number < static_cast<double>(MIN_int32) || Number > static_cast<double>(MAX_int32)
			|| FMath::FloorToDouble(Number) != Number || !TextField(*Object, TEXT("message"), true)
			|| !ObjectField(*Object, TEXT("data"))) return false;
		const auto Data = ReadOptionalObject(Object, TEXT("data"));
		return !Data || (TextField(*Data, TEXT("message")) && TextField(*Data, TEXT("details")));
	}
	for (const TCHAR* Name : {TEXT("rawInput"), TEXT("arguments")})
	{
		const auto Value = Object->TryGetField(Name);
		// rawInput is arbitrary JSON in ACP; the current canonical parser only
		// represents objects. Retain the explicit gap instead of claiming fidelity.
		Out.bHasUnrepresentedContent |= Value && Value->Type != EJson::Object && Value->Type != EJson::Null;
	}
	if (const auto Locations = Object->TryGetField(TEXT("locations")))
	{
		if (Locations->Type != EJson::Array) return false;
		for (const auto& Value : Locations->AsArray())
		{
			if (!Value || Value->Type != EJson::Object) return false;
			const auto Location = Value->AsObject();
			if (!Location || !TextField(*Location, TEXT("path"), true)) return false;
			if (const auto Line = Location->TryGetField(TEXT("line")))
			{
				double Number = 0;
				if (Line->Type != EJson::Number || !Line->TryGetNumber(Number) || !FMath::IsFinite(Number)
					|| Number < 1 || Number > static_cast<double>(MAX_int32) || FMath::FloorToDouble(Number) != Number) return false;
			}
		}
	}
	if (Type.Equals(TEXT("tool_call_update"), ESearchCase::CaseSensitive)
		|| Type.Equals(TEXT("tool_call"), ESearchCase::CaseSensitive))
	{
		if (const auto Content = Object->TryGetField(TEXT("content")))
		{
			if (Content->Type == EJson::Null) return true;
			if (Content->Type != EJson::Array) return false;
			// The compatibility-shaped initial call parser does not retain initial
			// content; report that omission so a consumer can refuse the partial event.
			Out.bHasUnrepresentedContent |= Type.Equals(TEXT("tool_call"), ESearchCase::CaseSensitive) && !Content->AsArray().IsEmpty();
			for (const auto& Value : Content->AsArray())
				if (!Value || Value->Type != EJson::Object || !Value->AsObject() || !ContentShape(*Value->AsObject(), Out.bHasUnrepresentedContent)) return false;
		}
		else if (Type.Equals(TEXT("tool_call_update"), ESearchCase::CaseSensitive) && !TextField(*Object, TEXT("result"))) return false;
	}
	return true;
}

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


} // namespace TranscriptParserPrivate

ETranscriptParseResult ParseTranscriptUpdate(const TSharedPtr<FJsonObject>& Params,
	FParsedTranscriptUpdate& Out, FString& Error)
{
	using namespace TranscriptParserPrivate;
	Out = FParsedTranscriptUpdate();
	Error.Reset();
	const auto Invalid = [&]
	{
		Out = FParsedTranscriptUpdate();
		Error = TEXT("The transcript update has invalid fields or exceeds its read limits.");
		return ETranscriptParseResult::Invalid;
	};
	if (!Params || !NeoStackReplayPresentation::IsBoundedPayload(*Params)
		|| !TextField(*Params, TEXT("sessionId")) || !TextField(*Params, TEXT("id"))) return Invalid();
	TSharedPtr<FJsonObject> UpdateObj = Params;
	if (Params->HasField(TEXT("update")))
	{
		UpdateObj = ReadOptionalObject(Params, TEXT("update"));
		if (!UpdateObj) return Invalid();
	}
	if (!TextField(*UpdateObj, TEXT("sessionUpdate")) || !TextField(*UpdateObj, TEXT("type"))) return Invalid();
	FString UpdateType;
	if (!UpdateObj->TryGetStringField(TEXT("sessionUpdate"), UpdateType)) UpdateObj->TryGetStringField(TEXT("type"), UpdateType);
	if (UpdateType.IsEmpty()) return Invalid();
	bool Recognized = false;
	for (const TCHAR* Type : {TEXT("agent_message_chunk"), TEXT("agent_thought_chunk"), TEXT("user_message_chunk"),
		TEXT("tool_call"), TEXT("tool_call_update"), TEXT("error")})
		Recognized |= UpdateType.Equals(Type, ESearchCase::CaseSensitive);
	if (!Recognized)
	{
		for (const TCHAR* Type : {TEXT("plan"), TEXT("available_commands_update"), TEXT("current_mode_update"),
			TEXT("usage_update"), TEXT("config_option_update"), TEXT("session_info_update")})
			if (UpdateType.Equals(Type, ESearchCase::CaseSensitive)) return ETranscriptParseResult::KnownNonTranscript;
		return ETranscriptParseResult::Unsupported;
	}
	// Codex ACP MCP output uses rawOutput.result.content. Reuse existing
	// content validation/extraction after the bounded whole-envelope admission.
	if (UpdateType == TEXT("tool_call_update") && !UpdateObj->HasField(TEXT("content")) && !UpdateObj->HasField(TEXT("result")))
	{
		const auto Raw = ReadOptionalObject(UpdateObj, TEXT("rawOutput"));
		const auto Result = ReadOptionalObject(Raw, TEXT("result"));
		if (Result && Result->HasField(TEXT("content")))
		{
			const auto Normalized = MakeShared<FJsonObject>(); Normalized->Values = UpdateObj->Values;
			Normalized->SetField(TEXT("content"), Result->TryGetField(TEXT("content")));
			bool IsError = false;
			const auto Failure = Raw->TryGetField(TEXT("error"));
			if ((Failure && Failure->Type != EJson::Null) || (Result->TryGetBoolField(TEXT("isError"), IsError) && IsError))
				Normalized->SetStringField(TEXT("status"), TEXT("failed"));
			UpdateObj = Normalized;
		}
	}
	if (!UpdateShape(UpdateObj, UpdateType, Out)) return Invalid();
	FACPSessionUpdate& Update = Out.Update;
	if (!Params->TryGetStringField(TEXT("sessionId"), Update.SessionId)) Params->TryGetStringField(TEXT("id"), Update.SessionId);
	if (Out.bHasNonTextUserContent)
	{
		Update.UpdateType = EACPUpdateType::UserMessageChunk;
		return ETranscriptParseResult::Transcript;
	}
	if (Out.bHasUnrepresentedContent && (UpdateType.Equals(TEXT("agent_message_chunk"), ESearchCase::CaseSensitive)
		|| UpdateType.Equals(TEXT("agent_thought_chunk"), ESearchCase::CaseSensitive)))
		return ETranscriptParseResult::Unsupported;
	if (UpdateType.Equals(TEXT("agent_message_chunk"), ESearchCase::CaseSensitive))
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
			else
			{
				// The legacy flat envelope still contains represented text; surface
				// flat status messages.
				Update.TextChunk = UpdateObj->GetStringField(TEXT("text"));
			}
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
					Update.TextChunk = StripAnsiCodes(Content->GetStringField(TEXT("text")));
				}
			}
			else
			{
				Update.TextChunk = StripAnsiCodes(UpdateObj->GetStringField(TEXT("text")));
			}
		}
	}
	else if (UpdateType.Equals(TEXT("agent_thought_chunk"), ESearchCase::CaseSensitive))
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
	else if (UpdateType.Equals(TEXT("user_message_chunk"), ESearchCase::CaseSensitive))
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
	}
	else if (UpdateType.Equals(TEXT("tool_call"), ESearchCase::CaseSensitive))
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
	}
	else if (UpdateType.Equals(TEXT("tool_call_update"), ESearchCase::CaseSensitive))
	{
		Update.UpdateType = EACPUpdateType::ToolCallUpdate;

		// Claude Code uses "toolCallId", legacy uses "id"
		if (!UpdateObj->TryGetStringField(TEXT("toolCallId"), Update.ToolCallId))
		{
			UpdateObj->TryGetStringField(TEXT("id"), Update.ToolCallId);
		}

		// Extract parentToolCallId from _meta.claudeCode
		if (UpdateObj->HasField(TEXT("_meta")))
		{
			TSharedPtr<FJsonObject> Meta = UpdateObj->GetObjectField(TEXT("_meta"));
			if (Meta.IsValid() && Meta->HasField(TEXT("claudeCode")))
			{
				TSharedPtr<FJsonObject> ClaudeCode = Meta->GetObjectField(TEXT("claudeCode"));
				if (ClaudeCode.IsValid())
				{
					ClaudeCode->TryGetStringField(TEXT("parentToolCallId"), Update.ParentToolCallId);
				}
			}
		}

		ParseToolArguments(UpdateObj, Update.ToolArguments);

		// ACP spec: tool_call_update can revise title, kind, and status mid-flight
		// (per the ACP schema, all fields on ToolCallUpdate are optional).
		// Use TryGet so missing fields don't clobber the initial tool_call values.
		UpdateObj->TryGetStringField(TEXT("title"), Update.ToolName);
		UpdateObj->TryGetStringField(TEXT("kind"), Update.ToolCallKind);
		UpdateObj->TryGetStringField(TEXT("status"), Update.ToolCallStatus);

		// ACP spec tool_call.locations[] — updates can revise the location set mid-tool
		// (e.g., a multi-file edit reports each file as it lands). Replace, don't merge —
		// the agent owns the canonical list for this update.
		ParseToolCallLocations(UpdateObj, Update.Locations);

		// Determine success from status field
		FString Status = Update.ToolCallStatus;
		if (!Status.IsEmpty())
		{
			Update.bToolSuccess = (Status != TEXT("failed"));
		}
		else
		{
			Update.bToolSuccess = !UpdateObj->HasField(TEXT("error"));
		}

		// Get result from content array (Claude Code) or result field (legacy)
		if (UpdateObj->HasField(TEXT("content")))
		{
			const TArray<TSharedPtr<FJsonValue>>* ContentArray;
			if (UpdateObj->TryGetArrayField(TEXT("content"), ContentArray) && ContentArray->Num() > 0)
			{
				// Loop through content blocks to extract text and images
				for (const TSharedPtr<FJsonValue>& ContentValue : *ContentArray)
				{
					TSharedPtr<FJsonObject> ContentBlock = ContentValue->AsObject();
					if (!ContentBlock.IsValid())
					{
						continue;
					}

					FString ContentType;
					ContentBlock->TryGetStringField(TEXT("type"), ContentType);

					if (ContentType == TEXT("text"))
					{
						// Extract text content
						FString Text;
						if (ContentBlock->TryGetStringField(TEXT("text"), Text))
						{
							if (!Update.ToolResult.IsEmpty())
							{
								Update.ToolResult += TEXT("\n");
							}
							Update.ToolResult += Text;
						}
						// Also check nested content structure (Claude Code format)
						else if (ContentBlock->HasField(TEXT("content")))
						{
							TSharedPtr<FJsonObject> InnerContent = ContentBlock->GetObjectField(TEXT("content"));
							if (InnerContent.IsValid())
							{
								InnerContent->TryGetStringField(TEXT("text"), Text);
								if (!Update.ToolResult.IsEmpty())
								{
									Update.ToolResult += TEXT("\n");
								}
								Update.ToolResult += Text;
							}
						}
					}
					else if (ContentType == TEXT("image"))
					{
						FACPToolResultImage Image;
						Image.Width = 0;
						Image.Height = 0;

						// Try direct format first: { type: "image", data: "...", mimeType: "..." }
						ContentBlock->TryGetStringField(TEXT("data"), Image.Base64Data);
						ContentBlock->TryGetStringField(TEXT("mimeType"), Image.MimeType);

						// Fall back to Anthropic API format: { type: "image", source: { data: "...", media_type: "...", type: "base64" } }
						if (Image.Base64Data.IsEmpty())
						{
							TSharedPtr<FJsonObject> SourceObj = ReadOptionalObject(ContentBlock, TEXT("source"));
							if (SourceObj.IsValid())
							{
								SourceObj->TryGetStringField(TEXT("data"), Image.Base64Data);
								SourceObj->TryGetStringField(TEXT("media_type"), Image.MimeType);
							}
						}

						if (!Image.Base64Data.IsEmpty())
						{
							Update.ToolResultImages.Add(Image);
						}
					}
					else if (ContentType == TEXT("content"))
					{
						// ACP wraps content blocks: { type: "content", content: { type: "image"|"text", ... } }
						TSharedPtr<FJsonObject> InnerContent = ContentBlock->GetObjectField(TEXT("content"));
						if (InnerContent.IsValid())
						{
							FString InnerType;
							InnerContent->TryGetStringField(TEXT("type"), InnerType);

							if (InnerType == TEXT("image"))
							{
								FACPToolResultImage Image;
								Image.Width = 0;
								Image.Height = 0;

								// Try ACP direct format first: { type: "image", data: "...", mimeType: "..." }
								InnerContent->TryGetStringField(TEXT("data"), Image.Base64Data);
								InnerContent->TryGetStringField(TEXT("mimeType"), Image.MimeType);

								// Fall back to Anthropic API format: { type: "image", source: { data, media_type } }
								if (Image.Base64Data.IsEmpty())
								{
									TSharedPtr<FJsonObject> SourceObj = ReadOptionalObject(InnerContent, TEXT("source"));
									if (SourceObj.IsValid())
									{
										SourceObj->TryGetStringField(TEXT("data"), Image.Base64Data);
										SourceObj->TryGetStringField(TEXT("media_type"), Image.MimeType);
									}
								}

								if (!Image.Base64Data.IsEmpty())
								{
									Update.ToolResultImages.Add(Image);
								}
							}
							else if (InnerType == TEXT("text"))
							{
								// Also handle nested text in content type
								FString Text;
								if (InnerContent->TryGetStringField(TEXT("text"), Text))
								{
									if (!Update.ToolResult.IsEmpty())
									{
										Update.ToolResult += TEXT("\n");
									}
									Update.ToolResult += Text;
								}
							}
						}
					}
					else if (ContentType == TEXT("diff"))
					{
						// ACP spec: diff content — { type: "diff", path, oldText?, newText }
						Update.bHasDiff = true;
						ContentBlock->TryGetStringField(TEXT("path"), Update.DiffPath);
						ContentBlock->TryGetStringField(TEXT("oldText"), Update.DiffOldText);
						ContentBlock->TryGetStringField(TEXT("newText"), Update.DiffNewText);

						// Also produce a readable text summary for the tool result
						FString DiffSummary = FString::Printf(TEXT("File: %s\n"), *Update.DiffPath);
						if (!Update.DiffOldText.IsEmpty())
						{
							DiffSummary += FString::Printf(TEXT("--- old\n%s\n"), *Update.DiffOldText);
						}
						DiffSummary += FString::Printf(TEXT("+++ new\n%s"), *Update.DiffNewText);
						if (!Update.ToolResult.IsEmpty()) Update.ToolResult += TEXT("\n");
						Update.ToolResult += DiffSummary;
					}
					else if (ContentType == TEXT("terminal"))
					{
						// ACP spec: terminal content — { type: "terminal", terminalId }
						FString TerminalId;
						ContentBlock->TryGetStringField(TEXT("terminalId"), TerminalId);
						if (!Update.ToolResult.IsEmpty()) Update.ToolResult += TEXT("\n");
						Update.ToolResult += FString::Printf(TEXT("[Terminal: %s]"), *TerminalId);
						// Structured id for the tool row's kill-terminal button.
						Update.TerminalId = TerminalId;
					}
				}
			}
		}
		else
		{
			UpdateObj->TryGetStringField(TEXT("result"), Update.ToolResult);
		}
	}
	else if (UpdateType.Equals(TEXT("error"), ESearchCase::CaseSensitive))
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

	return ETranscriptParseResult::Transcript;
}
}
