// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatSessionExport.h"
#include "Chat/ChatStore.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatSessionExport"

namespace NeoStackNativeChat
{
namespace SessionExportPrivate
{
FString Fence(const FString& Text, const TCHAR* Language = TEXT(""))
{
	int32 Run = 0, Longest = 2;
	for (TCHAR C : Text) { Run = C == TEXT('`') ? Run + 1 : 0; Longest = FMath::Max(Longest, Run); }
	const FString Marker = FString::ChrN(Longest + 1, TEXT('`'));
	return Marker + Language + TEXT("\n") + Text + TEXT("\n") + Marker + TEXT("\n\n");
}
FString Json(const TSharedRef<FJsonObject>& Object)
{
	FString Result;
	FJsonSerializer::Serialize(Object, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Result));
	return Result;
}
bool Append(const FString& Path, const FString& Text, FString& Error)
{
	if (FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
		&IFileManager::Get(), FILEWRITE_Append)) return true;
	Error = LOCTEXT("TheExportCouldNotBeWrittenCheckTheSavedFolderAndAvailablc06bbc", "The export could not be written. Check the saved folder and available disk space.").ToString();
	return false;
}
FString SingleLine(FString Value)
{
	Value.ReplaceInline(TEXT("\r"), TEXT(" ")); Value.ReplaceInline(TEXT("\n"), TEXT(" "));
	return Value;
}
void Section(FNativeTranscriptExport& Export, const FString& Name, FString& Markdown)
{
	if (Export.LastRuntimeSection == Name) return;
	Markdown += TEXT("\n\n## ") + Name + TEXT("\n\n");
	Export.LastRuntimeSection = Name;
}
bool CopyImages(FNativeTranscriptExport& Export, const FString& SessionId, FACPChatMessage& Message, FString& Error)
{
	for (auto& Block : Message.ContentBlocks)
	{
		for (auto& Image : Block.ToolResultImages)
		{
			const FString Extension = Image.MimeType == TEXT("image/png") ? TEXT("png")
				: Image.MimeType == TEXT("image/jpeg") ? TEXT("jpg") : Image.MimeType == TEXT("image/webp") ? TEXT("webp")
				: Image.MimeType == TEXT("image/gif") ? TEXT("gif") : TEXT("bin");
			const FString Name = FString::Printf(TEXT("image-%d.%s"), Export.OwnedImageFiles.Num() + 1, *Extension);
			const FString Destination = Export.Directory / TEXT("images") / Name;
			if (!IFileManager::Get().MakeDirectory(*(Export.Directory / TEXT("images")), true))
			{ Error = LOCTEXT("TheExportImageFolderCouldNotBeCreatede2fddd", "The export image folder could not be created.").ToString(); return false; }
			Export.OwnedImageFiles.Add(Destination);
			bool bCopied = false;
			if (!Image.Base64Data.IsEmpty())
			{
				TArray<uint8> Bytes;
				bCopied = FBase64::Decode(Image.Base64Data, Bytes) && FFileHelper::SaveArrayToFile(Bytes, *Destination);
			}
			else if (!Image.StoredFileName.IsEmpty() && FPaths::GetCleanFilename(Image.StoredFileName) == Image.StoredFileName)
			{
				bCopied = IFileManager::Get().Copy(*Destination, *(FNeoStackChatStore::ImageDirectory(SessionId) / Image.StoredFileName), false) == COPY_OK;
			}
			if (!bCopied) { Error = LOCTEXT("AnImageInThisChatCouldNotBeReadNoCompleteExportWasPublisdc4ab8", "An image in this chat could not be read. No complete export was published.").ToString(); return false; }
			Image.StoredFileName = Name; Image.Base64Data.Reset();
		}
	}
	return true;
}
}

FNativeTranscriptExport::~FNativeTranscriptExport()
{
	DiscardTranscriptExport(*this);
}

FString ExportMessageMarkdown(const FACPChatMessage& Message)
{
	using namespace SessionExportPrivate;
	FString Out = FString::Printf(TEXT("\n## %s\n\n"), Message.Role == EACPMessageRole::User ? TEXT("User")
		: Message.Role == EACPMessageRole::Assistant ? TEXT("Assistant") : TEXT("System"));
	for (const auto& Block : Message.ContentBlocks)
	{
		switch (Block.Type)
		{
		case EACPContentBlockType::Thought:
			Out += TEXT("<details><summary>Thinking</summary>\n\n") + Block.Text + TEXT("\n\n</details>\n\n"); break;
		case EACPContentBlockType::ToolCall:
			Out += TEXT("### ") + SingleLine(Block.ToolName.IsEmpty() ? TEXT("Tool call") : Block.ToolName) + TEXT("\n\n");
			if (!Block.ToolCallStatus.IsEmpty()) Out += TEXT("Status: ") + SingleLine(Block.ToolCallStatus) + TEXT("\n\n");
			if (!Block.ToolArguments.IsEmpty()) Out += Fence(Block.ToolArguments, TEXT("json"));
			if (!Block.Text.IsEmpty()) Out += Block.Text + TEXT("\n\n");
			break;
		case EACPContentBlockType::ToolResult:
			Out += Block.bToolSuccess ? TEXT("### Tool result\n\n") : TEXT("### Tool error\n\n");
			Out += Fence(Block.ToolResultContent); break;
		case EACPContentBlockType::Error:
			Out += TEXT("### Error\n\n") + Block.Text + TEXT("\n\n"); break;
		default: Out += Block.Text + TEXT("\n\n"); break;
		}
		for (const auto& Image : Block.ToolResultImages)
			Out += TEXT("![Chat image](images/") + Image.StoredFileName + TEXT(")\n\n");
	}
	if (!Message.ProviderText.IsEmpty()) Out += TEXT("<details><summary>Full prompt sent to provider</summary>\n\n") + Fence(Message.ProviderText) + TEXT("</details>\n\n");
	for (const auto& Context : Message.Contexts)
		Out += TEXT("Context: ") + SingleLine(Context.Path) + (Context.bTruncated ? TEXT(" (truncated before sending)") : TEXT("")) + TEXT("\n\n");
	return Out;
}

bool StartTranscriptExport(FNativeTranscriptExport& Export, const FACPSessionMetadata& Metadata, FString& Error, const FString& ExportRoot)
{
	using namespace SessionExportPrivate;
	Error.Reset();
	const FString Root = ExportRoot.IsEmpty() ? FPaths::ProjectSavedDir() / TEXT("NeoStackAI/Exports") : ExportRoot;
	const FString Name = FPaths::MakeValidFileName(Metadata.Title.IsEmpty() ? TEXT("conversation") : Metadata.Title).Left(60);
	Export.Directory = FPaths::ConvertRelativePathToFull(Root / (Name + TEXT("-") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	Export.MarkdownPath = Export.Directory / TEXT("conversation.md");
	Export.JournalPath = Export.Directory / TEXT("runtime-records.jsonl");
	Export.MarkdownTemporary = Export.MarkdownPath + TEXT(".partial");
	Export.JournalTemporary = Export.JournalPath + TEXT(".partial");
	if (!IFileManager::Get().MakeDirectory(*Export.Directory, true)) { Error = LOCTEXT("TheExportFolderCouldNotBeCreated5a62c3", "The export folder could not be created.").ToString(); return false; }
	const FString Header = TEXT("# ") + SingleLine(Metadata.Title.IsEmpty() ? TEXT("Conversation") : Metadata.Title)
		+ TEXT("\n\nAgent: ") + SingleLine(Metadata.AgentName) + TEXT("\n\nSession: ") + SingleLine(Metadata.SessionId) + TEXT("\n\n");
	return Append(Export.MarkdownTemporary, Header, Error);
}

bool AppendStoredExportPage(FNativeTranscriptExport& Export, const FString& SessionId, const TArray<FACPChatMessage>& Messages, FString& Error)
{
	using namespace SessionExportPrivate;
	for (const auto& Source : Messages)
	{
		FACPChatMessage Message = Source;
		if (!CopyImages(Export, SessionId, Message, Error) || !Append(Export.MarkdownTemporary, ExportMessageMarkdown(Message), Error)) return false;
		++Export.MessagesWritten;
	}
	return true;
}

bool AppendRuntimeExportPage(FNativeTranscriptExport& Export, const TSharedPtr<FJsonObject>& Page, FString& OutNextCursor, FString& Error)
{
	using namespace SessionExportPrivate;
	OutNextCursor.Reset(); Error.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Records = nullptr;
	if (!Page || !Page->TryGetArrayField(TEXT("records"), Records)) { Error = LOCTEXT("TheRuntimeReturnedAnInvalidHistoryPage6e138f", "The runtime returned an invalid history page.").ToString(); return false; }
	const auto Cursor = Page->TryGetField(TEXT("nextCursor"));
	if (!Cursor || (Cursor->Type != EJson::Null && Cursor->Type != EJson::String)) { Error = LOCTEXT("TheRuntimeReturnedAnInvalidHistoryCursor558ced", "The runtime returned an invalid history cursor.").ToString(); return false; }
	if (Cursor && Cursor->Type == EJson::String) OutNextCursor = Cursor->AsString();
	if (Records->IsEmpty() && !OutNextCursor.IsEmpty()) { Error = LOCTEXT("HistoryPagingStoppedMakingProgress49f692", "History paging stopped making progress.").ToString(); return false; }
	FString Markdown, Journal;
	for (const auto& Value : *Records)
	{
		if (!Value || Value->Type != EJson::Object) { Error = LOCTEXT("TheRuntimeReturnedAMalformedHistoryRecord3ac291", "The runtime returned a malformed history record.").ToString(); return false; }
		const auto Record = Value->AsObject();
		Journal += Json(Record.ToSharedRef()) + TEXT("\n");
		FString Kind; Record->TryGetStringField(TEXT("kind"), Kind);
		const TSharedPtr<FJsonObject>* Payload = nullptr;
		if (Record->TryGetObjectField(TEXT("payload"), Payload))
		{
			if (Kind == TEXT("prompt"))
			{
				Export.LastRuntimeSection.Reset(); Section(Export, TEXT("User"), Markdown);
				const TArray<TSharedPtr<FJsonValue>>* Content = nullptr;
				if ((*Payload)->TryGetArrayField(TEXT("content"), Content))
					for (const auto& Item : *Content)
					{
						if (Item && Item->Type == EJson::Object)
						{ FString Text; if (Item->AsObject()->TryGetStringField(TEXT("text"), Text)) Markdown += Text; }
					}
			}
			else if (Kind == TEXT("update"))
			{
				const TSharedPtr<FJsonObject>* Update = nullptr;
				if ((*Payload)->TryGetObjectField(TEXT("update"), Update))
				{
					FString Type; (*Update)->TryGetStringField(TEXT("sessionUpdate"), Type);
					if (Type == TEXT("agent_message_chunk") || Type == TEXT("user_message_chunk") || Type == TEXT("agent_thought_chunk"))
					{
						Section(Export, Type == TEXT("agent_thought_chunk") ? TEXT("Thinking") : Type == TEXT("user_message_chunk") ? TEXT("User") : TEXT("Assistant"), Markdown);
						const TSharedPtr<FJsonObject>* Content = nullptr;
						if ((*Update)->TryGetObjectField(TEXT("content"), Content))
						{ FString Text; if ((*Content)->TryGetStringField(TEXT("text"), Text)) Markdown += Text; }
					}
					else if (Type == TEXT("tool_call") || Type == TEXT("tool_call_update"))
					{
						Section(Export, TEXT("Tool activity"), Markdown);
						Markdown += TEXT("\n\n") + Fence(Json((*Update).ToSharedRef()), TEXT("json"));
					}
				}
			}
			else if (Kind == TEXT("turnError")) { Section(Export, TEXT("Error"), Markdown); Markdown += Fence(Json((*Payload).ToSharedRef()), TEXT("json")); }
		}
		if (Kind == TEXT("turnEnd") || Kind == TEXT("turnError")) Export.LastRuntimeSection.Reset();
		++Export.RecordsWritten;
	}
	return Append(Export.MarkdownTemporary, Markdown, Error) && Append(Export.JournalTemporary, Journal, Error);
}

bool FinishTranscriptExport(FNativeTranscriptExport& Export, bool bRuntime, FString& Error)
{
	using namespace SessionExportPrivate;
	if (bRuntime)
	{
		if (Export.RecordsWritten == 0) { Error = LOCTEXT("NoDurableTranscriptIsAvailableForThisChatYetNothingWasExe49b77", "No durable transcript is available for this chat yet. Nothing was exported.").ToString(); return false; }
		if (!Append(Export.MarkdownTemporary, TEXT("\n\n---\n\nThe complete runtime event history, including images, tool progress and provider metadata, is preserved in [runtime-records.jsonl](runtime-records.jsonl).\n"), Error)) return false;
		if (!IFileManager::Get().Move(*Export.JournalPath, *Export.JournalTemporary, false, false, false, true))
		{ Error = LOCTEXT("TheCompleteEventHistoryCouldNotBeSaved7c5bdc", "The complete event history could not be saved.").ToString(); return false; }
	}
	if (!IFileManager::Get().Move(*Export.MarkdownPath, *Export.MarkdownTemporary, false, false, false, true))
	{ Error = LOCTEXT("TheCompletedMarkdownExportCouldNotBeSavede4f888", "The completed Markdown export could not be saved.").ToString(); return false; }
	Export.bPublished = true;
	return true;
}

void DiscardTranscriptExport(const FNativeTranscriptExport& Export)
{
	if (Export.bPublished || Export.Directory.IsEmpty()) return;
	// Delete only files owned by this unique export, never a recursive tree.
	for (const auto& Path : Export.OwnedImageFiles) IFileManager::Get().Delete(*Path);
	for (const auto& Path : { Export.MarkdownTemporary, Export.JournalTemporary, Export.MarkdownPath, Export.JournalPath })
		if (!Path.IsEmpty()) IFileManager::Get().Delete(*Path);
	IFileManager::Get().DeleteDirectory(*(Export.Directory / TEXT("images")), false, false);
	IFileManager::Get().DeleteDirectory(*Export.Directory, false, false);
}

bool ValidateStoredExportPage(const FNeoStackStoredMessagePage& Page, int32 After, FString& Error)
{
	Error.Reset();
	if (Page.bRequiresLegacyMigration) { Error = LOCTEXT("OpenThisOlderChatOnceToUpdateItsSavedHistoryThenExportItf75f99", "Open this older chat once to update its saved history, then export it.").ToString(); return false; }
	int32 Expected = After + 1;
	for (const auto& Stored : Page.Messages)
		if (Stored.MessageIndex != Expected++) { Error = LOCTEXT("SavedHistoryHasAGapNoIncompleteExportWasPublished97de27", "Saved history has a gap. No incomplete export was published.").ToString(); return false; }
	if (Page.bHasNewer && (Page.Messages.IsEmpty() || Page.NextAfterIndex <= After))
	{ Error = LOCTEXT("SavedHistoryPagingDidNotAdvanceNoIncompleteExportWasPubl7bd2a4", "Saved history paging did not advance. No incomplete export was published.").ToString(); return false; }
	return true;
}

bool ValidateStoredExportCompletion(FNeoStackChatStore& Store, const FACPSessionMetadata& Started, int32 MessagesWritten, FString& Error)
{
	Error.Reset(); FACPSessionMetadata Current; bool bNeedsRepair = false;
	if (!Store.LoadSession(Started.SessionId, Current) || Current.MessageCount != Started.MessageCount
		|| Current.LastModifiedAt != Started.LastModifiedAt || MessagesWritten != Current.MessageCount
		|| !Store.NeedsReplayProjection(Started.SessionId, Current.MessageCount, bNeedsRepair) || bNeedsRepair)
	{
		Error = LOCTEXT("SavedHistoryChangedOrIsIncompleteNoIncompleteExportWasPu6053e6", "Saved history changed or is incomplete. No incomplete export was published; try again after the chat finishes.").ToString();
		return false;
	}
	return true;
}

bool IsAdvancingRuntimeExportCursor(const FString& Previous, const FString& Next)
{
	auto Parse = [](const FString& Text, uint64& Value)
	{
		if (Text.IsEmpty()) return false;
		Value = 0;
		for (TCHAR C : Text)
		{
			if (C < TEXT('0') || C > TEXT('9')) return false;
			const uint64 Digit = C - TEXT('0');
			if (Value > (MAX_uint64 - Digit) / 10) return false;
			Value = Value * 10 + Digit;
		}
		return true;
	};
	uint64 NextValue = 0, PreviousValue = 0;
	return Parse(Next, NextValue) && (Previous.IsEmpty() || Parse(Previous, PreviousValue)) && NextValue > PreviousValue;
}

bool BuildNativeTerminalCommand(const FString& RegistryId, const FString& AgentName, const FString& ProviderSessionId, FString& OutCommand, FString& Error)
{
	OutCommand.Reset(); Error.Reset();
	if (ProviderSessionId.IsEmpty()) { Error = LOCTEXT("ThisAgentHasNotSuppliedAResumableSessionIdYet76ab2d", "This agent has not supplied a resumable session ID yet.").ToString(); return false; }
	if (ProviderSessionId.Len() > 4096) { Error = LOCTEXT("TheAgentSuppliedATerminalSessionIdThatIsTooLong088990", "The agent supplied a terminal session ID that is too long.").ToString(); return false; }
	for (TCHAR C : ProviderSessionId)
		if (C < TEXT(' ') || C == 0x7f) { Error = LOCTEXT("TheAgentSuppliedAnInvalidTerminalSessionId3daf4c", "The agent supplied an invalid terminal session ID.").ToString(); return false; }
	const FString Id = RegistryId.TrimStartAndEnd().ToLower();
	FString Prefix;
	if (Id == TEXT("claude-acp")) Prefix = TEXT("claude --resume ");
	else if (Id == TEXT("codex-acp")) Prefix = TEXT("codex resume ");
	else if (Id == TEXT("gemini")) Prefix = TEXT("gemini --resume ");
	else if (Id == TEXT("github-copilot") || Id == TEXT("github-copilot-cli")) Prefix = TEXT("copilot --resume ");
	else if (ACPAgentIdentity::IsClaudeName(AgentName)) Prefix = TEXT("claude --resume ");
	else if (ACPAgentIdentity::IsCodexName(AgentName)) Prefix = TEXT("codex resume ");
	else if (AgentName.Equals(TEXT("Gemini CLI"), ESearchCase::IgnoreCase) || AgentName.Equals(TEXT("Gemini"), ESearchCase::IgnoreCase)) Prefix = TEXT("gemini --resume ");
	else if (AgentName.Equals(TEXT("Copilot CLI"), ESearchCase::IgnoreCase) || AgentName.Equals(TEXT("GitHub Copilot"), ESearchCase::IgnoreCase)) Prefix = TEXT("copilot --resume ");
	else { Error = LOCTEXT("ThisAgentDoesNotExposeASupportedTerminalResumeCommand39a443", "This agent does not expose a supported terminal resume command.").ToString(); return false; }
#if PLATFORM_WINDOWS
	// PowerShell single-quoted arguments are literal, including $, backticks,
	// double quotes and semicolons. A single quote is escaped by doubling it.
	const FString Quoted = TEXT("'") + ProviderSessionId.Replace(TEXT("'"), TEXT("''")) + TEXT("'");
#else
	const FString Quoted = TEXT("'") + ProviderSessionId.Replace(TEXT("'"), TEXT("'\\''")) + TEXT("'");
#endif
	OutCommand = Prefix + Quoted;
	return true;
}

bool ApplyNativeTerminalIdentity(FACPSessionMetadata& Metadata, FString& WorkingDirectory,
	const FNativeTerminalIdentity& Current)
{
	if (Current.SessionId.IsEmpty() || Current.SessionId != Metadata.SessionId) return false;
	if (!Current.AgentName.IsEmpty()) Metadata.AgentName = Current.AgentName;
	// Empty means the current provider has not supplied an ID. Retaining the old
	// one would silently resume the previous conversation after a reconnect.
	Metadata.AgentSessionId = Current.ProviderSessionId;
	WorkingDirectory = Current.WorkingDirectory;
	return true;
}
}

#undef LOCTEXT_NAMESPACE
