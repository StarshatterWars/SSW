// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Chat/ChatStore.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SQLitePreparedStatement.h"

namespace
{
FString LegacyRole(EACPMessageRole Role)
{
	switch (Role)
	{
	case EACPMessageRole::User: return TEXT("user");
	case EACPMessageRole::Assistant: return TEXT("assistant");
	case EACPMessageRole::System: return TEXT("system");
	default: return TEXT("unknown");
	}
}

FString LegacyBlockType(EACPContentBlockType Type)
{
	switch (Type)
	{
	case EACPContentBlockType::Text: return TEXT("text");
	case EACPContentBlockType::Thought: return TEXT("thought");
	case EACPContentBlockType::ToolCall: return TEXT("tool_call");
	case EACPContentBlockType::ToolResult: return TEXT("tool_result");
	case EACPContentBlockType::Image: return TEXT("image");
	case EACPContentBlockType::Error: return TEXT("error");
	case EACPContentBlockType::System: return TEXT("system");
	default: return TEXT("text");
	}
}

// Reference DOM serializer used as an oracle, confined to this test TU. The
// explicit standaloneTextPrompt schema field is emitted by both comparison paths.
// Images must already
// have a sidecar reference or be deliberate inline fallback. Filesystem behavior
// is tested separately through the real SaveMessage path, never simulated here.
FString LegacyDomMessageToJson(const FACPChatMessage& Message)
{
	TSharedRef<FJsonObject> MessageObj = MakeShared<FJsonObject>();
	MessageObj->SetStringField(TEXT("messageId"), Message.MessageId.ToString(EGuidFormats::DigitsWithHyphens));
	MessageObj->SetStringField(TEXT("role"), LegacyRole(Message.Role));
	MessageObj->SetStringField(TEXT("timestamp"), Message.Timestamp.ToIso8601());
	MessageObj->SetBoolField(TEXT("isStreaming"), Message.bIsStreaming);
	MessageObj->SetBoolField(TEXT("standaloneTextPrompt"), Message.bStandaloneTextPrompt);
	MessageObj->SetStringField(TEXT("providerText"), Message.ProviderText);
	TArray<TSharedPtr<FJsonValue>> Contexts;
	for (const FACPMessageContext& Context : Message.Contexts)
	{
		TSharedRef<FJsonObject> ContextObj = MakeShared<FJsonObject>();
		ContextObj->SetStringField(TEXT("path"), Context.Path);
		ContextObj->SetStringField(TEXT("displayName"), Context.DisplayName);
		ContextObj->SetNumberField(TEXT("type"), static_cast<int32>(Context.Type));
		ContextObj->SetNumberField(TEXT("status"), static_cast<int32>(Context.Status));
		ContextObj->SetNumberField(TEXT("lineCount"), Context.LineCount);
		ContextObj->SetBoolField(TEXT("truncated"), Context.bTruncated);
		ContextObj->SetStringField(TEXT("errorMessage"), Context.ErrorMessage);
		Contexts.Add(MakeShared<FJsonValueObject>(ContextObj));
	}
	MessageObj->SetArrayField(TEXT("contexts"), Contexts);
	TArray<TSharedPtr<FJsonValue>> Blocks;
	for (const FACPContentBlock& Block : Message.ContentBlocks)
	{
		TSharedRef<FJsonObject> BlockObj = MakeShared<FJsonObject>();
		BlockObj->SetStringField(TEXT("type"), LegacyBlockType(Block.Type));
		BlockObj->SetStringField(TEXT("text"), Block.Text);
		BlockObj->SetStringField(TEXT("toolCallId"), Block.ToolCallId);
		BlockObj->SetStringField(TEXT("toolName"), Block.ToolName);
		BlockObj->SetStringField(TEXT("toolArguments"), Block.ToolArguments);
		BlockObj->SetStringField(TEXT("toolCallKind"), Block.ToolCallKind);
		BlockObj->SetStringField(TEXT("toolCallStatus"), Block.ToolCallStatus);
		BlockObj->SetStringField(TEXT("parentToolCallId"), Block.ParentToolCallId);
		BlockObj->SetStringField(TEXT("toolResult"), Block.ToolResultContent);
		BlockObj->SetBoolField(TEXT("toolSuccess"), Block.bToolSuccess);
		BlockObj->SetStringField(TEXT("timestamp"), Block.Timestamp.ToIso8601());
		BlockObj->SetBoolField(TEXT("isStreaming"), Block.bIsStreaming);
		TArray<TSharedPtr<FJsonValue>> Images;
		for (const FACPToolResultImage& Image : Block.ToolResultImages)
		{
			TSharedRef<FJsonObject> ImageObj = MakeShared<FJsonObject>();
			if (!Image.StoredFileName.IsEmpty()) ImageObj->SetStringField(TEXT("imageFile"), Image.StoredFileName);
			else ImageObj->SetStringField(TEXT("base64"), Image.Base64Data);
			ImageObj->SetStringField(TEXT("mimeType"), Image.MimeType);
			ImageObj->SetNumberField(TEXT("width"), Image.Width);
			ImageObj->SetNumberField(TEXT("height"), Image.Height);
			Images.Add(MakeShared<FJsonValueObject>(ImageObj));
		}
		BlockObj->SetArrayField(TEXT("images"), Images);
		Blocks.Add(MakeShared<FJsonValueObject>(BlockObj));
	}
	MessageObj->SetArrayField(TEXT("contentBlocks"), Blocks);
	FString Out;
	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(MessageObj, Writer);
	return Out;
}

bool SameJson(const FString& Left, const FString& Right)
{
	TSharedPtr<FJsonObject> A, B;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Left), A) || !A
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Right), B) || !B) return false;
	return FJsonValue::CompareEqual(FJsonValueObject(A), FJsonValueObject(B));
}

bool SameCanonical(const FACPChatMessage& A, const FACPChatMessage& B)
{
	if (A.MessageId != B.MessageId || A.Role != B.Role || A.Timestamp.ToIso8601() != B.Timestamp.ToIso8601()
		|| A.bIsStreaming != B.bIsStreaming || A.bStandaloneTextPrompt != B.bStandaloneTextPrompt || A.ProviderText != B.ProviderText
		|| A.Contexts.Num() != B.Contexts.Num() || A.ContentBlocks.Num() != B.ContentBlocks.Num()) return false;
	for (int32 Index = 0; Index < A.Contexts.Num(); ++Index)
	{
		const auto& X = A.Contexts[Index]; const auto& Y = B.Contexts[Index];
		if (X.Path != Y.Path || X.DisplayName != Y.DisplayName || X.Type != Y.Type || X.Status != Y.Status
			|| X.LineCount != Y.LineCount || X.bTruncated != Y.bTruncated || X.ErrorMessage != Y.ErrorMessage) return false;
	}
	for (int32 Index = 0; Index < A.ContentBlocks.Num(); ++Index)
	{
		const auto& X = A.ContentBlocks[Index]; const auto& Y = B.ContentBlocks[Index];
		if (X.Type != Y.Type || X.Text != Y.Text || X.ToolCallId != Y.ToolCallId || X.ToolName != Y.ToolName
			|| X.ToolArguments != Y.ToolArguments || X.ToolCallKind != Y.ToolCallKind || X.ToolCallStatus != Y.ToolCallStatus
			|| X.ParentToolCallId != Y.ParentToolCallId || X.ToolResultContent != Y.ToolResultContent || X.bToolSuccess != Y.bToolSuccess
			|| X.Timestamp.ToIso8601() != Y.Timestamp.ToIso8601() || X.bIsStreaming != Y.bIsStreaming
			|| X.ToolResultImages.Num() != Y.ToolResultImages.Num()) return false;
		for (int32 ImageIndex = 0; ImageIndex < X.ToolResultImages.Num(); ++ImageIndex)
		{
			const auto& I = X.ToolResultImages[ImageIndex]; const auto& J = Y.ToolResultImages[ImageIndex];
			if (I.Base64Data != J.Base64Data || I.StoredFileName != J.StoredFileName || I.MimeType != J.MimeType
				|| I.Width != J.Width || I.Height != J.Height) return false;
		}
	}
	return true;
}

FString EscapedFixture()
{
	FString Text = TEXT("Quotes \" and backslash \\; tabs\t CRLF\r\n controls\b\f; e\u0301 \u0915\u093f \U0001F680 \U0001F469\u200D\U0001F4BB");
	Text.AppendChar(TCHAR(0));
	Text += TEXT("after embedded NUL");
	Text.AppendChar(TCHAR(1));
	return Text;
}

FACPChatMessage FullFixture()
{
	FACPChatMessage Message;
	Message.MessageId = FGuid(0x12345678, 0x12341234, 0x12341234, 0x12345678);
	Message.Timestamp = FDateTime(2026, 9, 7, 1, 2, 3, 456);
	Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
	Message.ProviderText = TEXT("provider-prefix ") + EscapedFixture();
	for (int32 Index = 0; Index < 6; ++Index)
	{
		FACPMessageContext Context;
		Context.Path = TEXT("C:/fixture/") + EscapedFixture(); Context.DisplayName = FString::FromInt(Index);
		Context.Type = static_cast<EACPContextType>(Index == 5 ? 255 : Index);
		Context.Status = static_cast<EACPContextStatus>(Index % 4 == 3 ? 255 : Index % 4);
		Context.LineCount = Index == 0 ? MIN_int32 : (Index == 1 ? MAX_int32 : Index);
		Context.bTruncated = Index % 2 != 0; Context.ErrorMessage = EscapedFixture();
		Message.Contexts.Add(MoveTemp(Context));
	}
	for (int32 Index = 0; Index < 7; ++Index)
	{
		FACPContentBlock Block; Block.Type = static_cast<EACPContentBlockType>(Index);
		Block.Timestamp = Message.Timestamp + FTimespan::FromSeconds(Index);
		Block.Text = EscapedFixture(); Block.ToolCallId = FString::FromInt(Index); Block.ToolName = TEXT("Read \"fixture\"");
		Block.ToolArguments = TEXT("{\"path\":\"C:\\\\literal\\\"file\",\"notParsed\": [ invalid JSON ]}");
		Block.ToolCallKind = TEXT("read"); Block.ToolCallStatus = TEXT("in_progress"); Block.ParentToolCallId = TEXT("parent-\u03BB");
		Block.ToolResultContent = TEXT("null\n") + EscapedFixture(); Block.bToolSuccess = Index % 2 == 0; Block.bIsStreaming = Index % 2 != 0;
		if (Block.Type == EACPContentBlockType::ToolResult)
		{
			FACPToolResultImage Image; Image.Base64Data = TEXT("!! invalid base64 !!"); Image.MimeType = TEXT("image/png");
			Image.Width = MIN_int32; Image.Height = MAX_int32; Block.ToolResultImages.Add(MoveTemp(Image));
			Block.ToolResultImages.AddDefaulted();
		}
		Message.ContentBlocks.Add(MoveTemp(Block));
	}
	return Message;
}

// Each fixture owns a GUID directory and GUID session image directories. Cleanup
// verifies the resolved paths against Saved before recursively removing them.
struct FSerializationFiles
{
	FString Saved = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	FString Root = FPaths::Combine(Saved, TEXT("NativeChat"), TEXT("SerializationFixtures"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
	TArray<FString> ImageDirectories;
	FSerializationFiles() { IFileManager::Get().MakeDirectory(*Root, true); }
	FString NewSession()
	{
		const FString Id = TEXT("serialization-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		ImageDirectories.Add(FPaths::ConvertRelativePathToFull(FNeoStackChatStore::ImageDirectory(Id)));
		return Id;
	}
	~FSerializationFiles()
	{
		for (const FString& Directory : ImageDirectories)
		{
			if (!FPaths::IsUnderDirectory(Directory, Saved)) continue;
			if (IFileManager::Get().FileExists(*Directory)) IFileManager::Get().Delete(*Directory, false, true, true);
			else IFileManager::Get().DeleteDirectory(*Directory, false, true);
		}
		if (FPaths::IsUnderDirectory(Root, Saved)) IFileManager::Get().DeleteDirectory(*Root, false, true);
	}
};

FACPSessionMetadata MetadataFor(const FString& Id)
{
	FACPSessionMetadata Metadata; Metadata.SessionId = Id; Metadata.AgentName = TEXT("isolated-serialization-fixture");
	Metadata.Title = TEXT("Serializer fixture"); Metadata.MessageCount = 1;
	Metadata.CreatedAt = Metadata.LastModifiedAt = FDateTime(2026, 9, 7, 1, 2, 3);
	return Metadata;
}

int32 SidecarFileCount(const FString& SessionId)
{
	TArray<FString> Names;
	IFileManager::Get().FindFiles(Names, *(FNeoStackChatStore::ImageDirectory(SessionId) / TEXT("*")), true, false);
	return Names.Num();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatSerializationOracleTest, "NeoStack.NativeChat.Serialization.Oracle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatSerializationOracleTest::RunTest(const FString&)
{
	const FString Id = TEXT("serialization-no-file-io");
	for (const EACPMessageRole Role : {EACPMessageRole::User, EACPMessageRole::Assistant, EACPMessageRole::System})
	{
		FACPChatMessage Message = FullFixture(); Message.Role = Role;
		const FACPChatMessage Before = Message;
		const FString Legacy = LegacyDomMessageToJson(Message);
		const FString Direct = FNeoStackChatStore::MessageToJson(Id, Message);
		TestTrue(TEXT("Direct JSON matches the DOM oracle with the explicit provenance field"), SameJson(Direct, Legacy));
		TestTrue(TEXT("Pure/fallback serialization retains every canonical input field"), SameCanonical(Message, Before));
		FACPChatMessage Loaded;
		TestTrue(TEXT("Production parser accepts direct output"), FNeoStackChatStore::JsonToMessage(Id, Direct, Loaded));
		TestTrue(TEXT("All canonical fields survive round-trip, including escaped Unicode and NUL"), SameCanonical(Message, Loaded));
		TSharedPtr<FJsonObject> Parsed;
		if (TestTrue(TEXT("Read exact JSON field types"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Direct), Parsed)) && Parsed)
		{
			TestEqual(TEXT("Original seven fields plus explicit prompt provenance are present"), Parsed->Values.Num(), 8);
			TestTrue(TEXT("Prompt provenance is a JSON boolean"), Parsed->HasTypedField<EJson::Boolean>(TEXT("standaloneTextPrompt")));
			const auto Blocks = Parsed->GetArrayField(TEXT("contentBlocks"));
			TestEqual(TEXT("All block types are present in arrival order"), Blocks.Num(), 7);
			if (Blocks.Num() == 7)
			{
				TestTrue(TEXT("Tool arguments remain a string even when not valid JSON"), Blocks[2]->AsObject()->HasTypedField<EJson::String>(TEXT("toolArguments")));
				TestEqual(TEXT("JSON-looking result remains literal text"), Blocks[3]->AsObject()->GetStringField(TEXT("toolResult")), Message.ContentBlocks[3].ToolResultContent);
				TestTrue(TEXT("Tool success stays boolean, not a number"), Blocks[3]->AsObject()->HasTypedField<EJson::Boolean>(TEXT("toolSuccess")));
			}
		}
	}
	FACPChatMessage Empty; Empty.MessageId = FGuid(); Empty.Timestamp = FDateTime(2026, 1, 1);
	const FString EmptyJson = FNeoStackChatStore::MessageToJson(Id, Empty);
	TestTrue(TEXT("Empty arrays and empty provider text match legacy output"), SameJson(EmptyJson, LegacyDomMessageToJson(Empty)));
	TestTrue(TEXT("Empty arrays remain arrays rather than null or omitted"), EmptyJson.Contains(TEXT("\"contexts\":[]")) && EmptyJson.Contains(TEXT("\"contentBlocks\":[]")));
	FACPChatMessage Unknown = FullFixture(); Unknown.Role = static_cast<EACPMessageRole>(255); Unknown.ContentBlocks[0].Type = static_cast<EACPContentBlockType>(255);
	const FString UnknownJson = FNeoStackChatStore::MessageToJson(Id, Unknown);
	TestTrue(TEXT("Unknown enum output preserves legacy fallback"), SameJson(UnknownJson, LegacyDomMessageToJson(Unknown)));
	FACPChatMessage UnknownLoaded;
	TestTrue(TEXT("Unknown enum JSON parses"), FNeoStackChatStore::JsonToMessage(Id, UnknownJson, UnknownLoaded));
	Unknown.Role = EACPMessageRole::User; Unknown.ContentBlocks[0].Type = EACPContentBlockType::Text;
	TestTrue(TEXT("Unknown enum parse defaults remain unchanged"), SameCanonical(Unknown, UnknownLoaded));
	// The serializer cannot emit a C++ null string; loading old explicit-null
	// fields still uses existing defaults, then writes the regular fixed schema.
	const FString NullFields = TEXT("{\"role\":null,\"providerText\":null,\"isStreaming\":null,\"contexts\":[{\"path\":null,\"type\":null}],\"contentBlocks\":[{\"type\":null,\"text\":null,\"toolSuccess\":null,\"images\":[{\"base64\":null,\"width\":null}]}]}");
	FACPChatMessage Defaults;
	if (TestTrue(TEXT("Legacy explicit null fields retain parser compatibility"), FNeoStackChatStore::JsonToMessage(Id, NullFields, Defaults)))
	{
		TestTrue(TEXT("Message defaults are unchanged"), Defaults.Role == EACPMessageRole::User && Defaults.ProviderText.IsEmpty() && !Defaults.bIsStreaming);
		if (TestEqual(TEXT("Null-valued context retained"), Defaults.Contexts.Num(), 1))
			TestTrue(TEXT("Context defaults retained"), Defaults.Contexts[0].Type == EACPContextType::Unknown && Defaults.Contexts[0].Path.IsEmpty());
		if (TestEqual(TEXT("Null-valued block retained"), Defaults.ContentBlocks.Num(), 1))
			TestTrue(TEXT("Block defaults retained"), Defaults.ContentBlocks[0].Type == EACPContentBlockType::Text && Defaults.ContentBlocks[0].Text.IsEmpty() && Defaults.ContentBlocks[0].bToolSuccess);
		TestTrue(TEXT("Loaded legacy defaults use identical fixed-schema output"), SameJson(FNeoStackChatStore::MessageToJson(Id, Defaults), LegacyDomMessageToJson(Defaults)));
	}
	FACPChatMessage Referenced; FACPContentBlock Block; Block.Type = EACPContentBlockType::ToolResult;
	FACPToolResultImage Reference; Reference.StoredFileName = TEXT("unchanged-existing-reference.png"); Reference.Base64Data = TEXT("not used when reference exists");
	Block.ToolResultImages.Add(Reference); Referenced.ContentBlocks.Add(MoveTemp(Block));
	const FString ReferenceJson = FNeoStackChatStore::MessageToJson(Id, Referenced);
	TestTrue(TEXT("Existing filename stays authoritative without added filesystem validation"), SameJson(ReferenceJson, LegacyDomMessageToJson(Referenced)));
	TestFalse(TEXT("Reference does not also inline base64"), ReferenceJson.Contains(TEXT("\"base64\"")));
	// Old display-only rows may have lost attachments. Missing or coerced values
	// must never upgrade such a row to a known standalone submission.
	const FString PromptPrefix = TEXT("{\"role\":\"user\",\"contentBlocks\":[{\"type\":\"text\",\"text\":\"describe the attached image\"}]");
	for (const FString& Value : {FString(), FString(TEXT("null")), FString(TEXT("1")), FString(TEXT("0")),
		FString(TEXT("\"true\"")), FString(TEXT("\"false\"")), FString(TEXT("[]")), FString(TEXT("{}"))})
	{
		const FString Json = PromptPrefix + (Value.IsEmpty() ? FString() : TEXT(",\"standaloneTextPrompt\":") + Value) + TEXT("}");
		FACPChatMessage UnknownPrompt; UnknownPrompt.bStandaloneTextPrompt = true;
		TestTrue(TEXT("Legacy or wrongly typed provenance does not discard stored message text"), FNeoStackChatStore::JsonToMessage(Id, Json, UnknownPrompt));
		TestFalse(TEXT("Only an explicit boolean can establish standalone provenance"), UnknownPrompt.bStandaloneTextPrompt);
		if (TestEqual(TEXT("Legacy display text remains intact"), UnknownPrompt.ContentBlocks.Num(), 1))
			TestEqual(TEXT("No context is inferred from legacy wording"), UnknownPrompt.ContentBlocks[0].Text, FString(TEXT("describe the attached image")));
	}
	for (const bool Known : {false, true})
	{
		FACPChatMessage Prompt;
		const FString Json = PromptPrefix + (Known ? TEXT(",\"standaloneTextPrompt\":true}") : TEXT(",\"standaloneTextPrompt\":false}"));
		TestTrue(TEXT("Explicit provenance parses without coercion"), FNeoStackChatStore::JsonToMessage(Id, Json, Prompt));
		TestEqual(TEXT("Explicit boolean value is preserved"), Prompt.bStandaloneTextPrompt, Known);
		const FString Saved = FNeoStackChatStore::MessageToJson(Id, Prompt);
		TestTrue(TEXT("Both provenance values match the independent DOM oracle"), SameJson(Saved, LegacyDomMessageToJson(Prompt)));
		FACPChatMessage Reopened;
		TestTrue(TEXT("Saved provenance can be parsed again"), FNeoStackChatStore::JsonToMessage(Id, Saved, Reopened));
		TestTrue(TEXT("Provenance and canonical message fields round-trip together"), SameCanonical(Prompt, Reopened));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatSerializationStoreTest, "NeoStack.NativeChat.Serialization.StoreAndSidecars",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatSerializationStoreTest::RunTest(const FString&)
{
	FSerializationFiles Files;
	const FString DatabasePath = Files.Root / TEXT("history.sqlite");
	FNeoStackChatStore Store;
	ON_SCOPE_EXIT { Store.Shutdown(); };
	const auto OpenStore = [&]
	{
		Store.Database = MakeUnique<FSQLiteDatabase>();
		if (!Store.Database->Open(*DatabasePath)) return false;
		Store.bInitialized = true;
		return Store.CreateSchema();
	};
	if (!TestTrue(TEXT("Open isolated file SQLite with production schema and requested pragmas"), OpenStore())) return false;
	const FString Id = Files.NewSession();
	TestTrue(TEXT("Save fixture metadata"), Store.UpsertSession(MetadataFor(Id)));
	FACPChatMessage Message = FullFixture();
	FACPContentBlock& Result = Message.ContentBlocks[3]; Result.ToolResultImages.Reset();
	TArray<uint8> Bytes;
	for (int32 Index = 0; Index < 96; ++Index) Bytes.Add(static_cast<uint8>(Index));
	const FString Encoded = FBase64::Encode(Bytes);
	for (const FString& Mime : {FString(TEXT("image/png")), FString(TEXT("image/jpeg"))})
	{
		FACPToolResultImage Image; Image.Base64Data = Encoded; Image.MimeType = Mime;
		Image.Width = 320; Image.Height = 180; Result.ToolResultImages.Add(MoveTemp(Image));
	}
	TestEqual(TEXT("Fresh fixture starts with no sidecar files"), SidecarFileCount(Id), 0);
	const FACPChatMessage ImmutableSnapshot = Message;
	const double FirstStart = FPlatformTime::Seconds();
	if (!TestTrue(TEXT("First actual SaveMessage writes the complete row and image sidecars"), Store.SaveMessage(Id, 0, Message))) return false;
	const double FirstSaveMs = (FPlatformTime::Seconds() - FirstStart) * 1000;
	TestEqual(TEXT("One sidecar per image, with no leftover temp file"), SidecarFileCount(Id), 2);
	TArray<FString> Names;
	for (int32 Index = 0; Index < Result.ToolResultImages.Num(); ++Index)
	{
		const FACPToolResultImage& Image = Result.ToolResultImages[Index];
		Names.Add(Image.StoredFileName);
		TestTrue(TEXT("Canonical filename is stamped in the original image slot"), Image.StoredFileName.EndsWith(Index ? TEXT(".jpg") : TEXT(".png")));
		TestEqual(TEXT("Canonical base64 remains available after sidecar publication"), Image.Base64Data, Encoded);
		TArray<uint8> StoredBytes;
		TestTrue(TEXT("Sidecar is readable at its canonical relative filename"), FFileHelper::LoadFileToArray(StoredBytes, *(FNeoStackChatStore::ImageDirectory(Id) / Image.StoredFileName)));
		TestTrue(TEXT("Sidecar bytes are exact and retain image order"), StoredBytes == Bytes);
	}
	Result.ToolCallStatus = TEXT("completed");
	const double RepeatStart = FPlatformTime::Seconds();
	TestTrue(TEXT("Small tool-state update re-saves the same row"), Store.SaveMessage(Id, 0, Message));
	const double RepeatSaveMs = (FPlatformTime::Seconds() - RepeatStart) * 1000;
	TestEqual(TEXT("Repeat save reuses both sidecars without additional files"), SidecarFileCount(Id), 2);
	for (int32 Index = 0; Index < Names.Num(); ++Index)
		TestEqual(TEXT("Repeat save preserves canonical sidecar identity"), Result.ToolResultImages[Index].StoredFileName, Names[Index]);
	// The producer can retain an unstamped snapshot across worker admissions.
	// Re-serializing that copy must not allocate a fresh file per tool update.
	for (int32 Attempt = 0; Attempt < 3; ++Attempt)
	{
		FACPChatMessage Copy = ImmutableSnapshot;
		Copy.ContentBlocks[3].ToolCallStatus = TEXT("completed");
		TestTrue(TEXT("Fresh immutable image copy saves"), Store.SaveMessage(Id, 0, Copy));
		for (int32 Index = 0; Index < Names.Num(); ++Index)
			TestEqual(TEXT("Snapshot copies share sidecar identity"), Copy.ContentBlocks[3].ToolResultImages[Index].StoredFileName, Names[Index]);
	}
	TestEqual(TEXT("Fresh snapshot copies leave no extra sidecars or temp files"), SidecarFileCount(Id), 2);
	TestTrue(TEXT("Producer snapshot remains unstamped"), ImmutableSnapshot.ContentBlocks[3].ToolResultImages[0].StoredFileName.IsEmpty());
	const FString SidecarPath = FNeoStackChatStore::ImageDirectory(Id) / Names[0];
	const TArray<uint8> Damaged{1, 2, 3};
	TestTrue(TEXT("Inject truncated sidecar in owned fixture"), FFileHelper::SaveArrayToFile(Damaged, *SidecarPath));
	FACPChatMessage Repair = ImmutableSnapshot;
	Repair.ContentBlocks[3].ToolCallStatus = TEXT("completed");
	TestTrue(TEXT("Unstamped snapshot repairs incomplete content-addressed file"), Store.SaveMessage(Id, 0, Repair));
	TArray<uint8> RepairedBytes;
	TestTrue(TEXT("Repaired file is exactly the original bytes"), FFileHelper::LoadFileToArray(RepairedBytes, *SidecarPath) && RepairedBytes == Bytes);
	TestEqual(TEXT("Repair creates no extra sidecars or temp files"), SidecarFileCount(Id), 2);
	const auto ReadStoredJson = [&](const FString& SessionId)
	{
		FString Json;
		auto Query = Store.Database->PrepareStatement(TEXT("SELECT message_json FROM chat_messages_v2 WHERE session_id=?1 AND message_index=0;"));
		if (Query.IsValid())
		{
			Query.SetBindingValueByIndex(1, SessionId);
			Query.Execute([&](const FSQLitePreparedStatement& Row) { Row.GetColumnValueByIndex(0, Json); return ESQLitePreparedStatementExecuteRowResult::Stop; });
		}
		return Json;
	};
	TestTrue(TEXT("Actual stored row matches prior DOM output once sidecar state is resolved"), SameJson(ReadStoredJson(Id), LegacyDomMessageToJson(Message)));
	TArray<FACPChatMessage> Loaded;
	TestTrue(TEXT("Read actual SQLite row with hydrated image bytes"), Store.LoadMessages(Id, Loaded));
	if (TestEqual(TEXT("Exactly one stored row"), Loaded.Num(), 1))
		TestTrue(TEXT("All canonical fields and image payloads survive real store round-trip"), SameCanonical(Message, Loaded[0]));
	Store.Shutdown();
	if (!TestTrue(TEXT("Reopen the isolated persisted database"), OpenStore())) return false;
	Loaded.Reset(); Store.LoadMessages(Id, Loaded);
	if (TestEqual(TEXT("Persisted row survives database close/reopen"), Loaded.Num(), 1))
		TestTrue(TEXT("Reopened row and sidecars retain the exact canonical message"), SameCanonical(Message, Loaded[0]));

	// A regular file at this fixture's image-directory path deterministically
	// prevents sidecar creation. No host permissions or user paths are changed.
	const FString FallbackId = Files.NewSession();
	const FString BlockedDirectory = FNeoStackChatStore::ImageDirectory(FallbackId);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(BlockedDirectory), true);
	if (!TestTrue(TEXT("Create isolated sidecar failure fixture"), FFileHelper::SaveStringToFile(TEXT("fixture blocker"), *BlockedDirectory))) return false;
	TestTrue(TEXT("Save fallback session metadata"), Store.UpsertSession(MetadataFor(FallbackId)));
	FACPChatMessage Fallback; FACPContentBlock Output; Output.Type = EACPContentBlockType::ToolResult;
	FACPToolResultImage Image; Image.Base64Data = Encoded; Image.MimeType = TEXT("image/png"); Image.Width = 7; Image.Height = 9;
	Output.ToolResultImages.Add(Image); Fallback.ContentBlocks.Add(MoveTemp(Output));
	const FACPChatMessage BeforeFallback = Fallback;
	TestTrue(TEXT("Sidecar write failure still saves a lossless inline row"), Store.SaveMessage(FallbackId, 0, Fallback));
	TestTrue(TEXT("Failed sidecar does not mutate canonical filename or bytes"), SameCanonical(BeforeFallback, Fallback));
	const FString InlineJson = ReadStoredJson(FallbackId);
	TestTrue(TEXT("Real failed-sidecar JSON matches previous inline fallback schema"), SameJson(InlineJson, LegacyDomMessageToJson(Fallback)));
	TestTrue(TEXT("Fallback contains inline base64 and no reference"), InlineJson.Contains(TEXT("\"base64\"")) && !InlineJson.Contains(TEXT("\"imageFile\"")));
	Loaded.Reset(); Store.LoadMessages(FallbackId, Loaded);
	if (TestEqual(TEXT("Fallback row loads"), Loaded.Num(), 1)) TestTrue(TEXT("Fallback payload round-trips unchanged"), SameCanonical(Fallback, Loaded[0]));
	TestTrue(TEXT("Remove only the fixture blocker for retry"), IFileManager::Get().Delete(*BlockedDirectory, false, true));
	TestTrue(TEXT("A later save retries sidecar publication"), Store.SaveMessage(FallbackId, 0, Fallback));
	TestFalse(TEXT("Retry stamps the canonical image reference"), Fallback.ContentBlocks[0].ToolResultImages[0].StoredFileName.IsEmpty());
	TestEqual(TEXT("Retry creates exactly one sidecar"), SidecarFileCount(FallbackId), 1);
	Loaded.Reset(); Store.LoadMessages(FallbackId, Loaded);
	if (TestEqual(TEXT("Retried sidecar row loads"), Loaded.Num(), 1)) TestTrue(TEXT("Retry preserves bytes and canonical reference"), SameCanonical(Fallback, Loaded[0]));

	// Run the unchanged full-rewrite entry point, then clear its rows. This checks
	// the optimized emitter does not alter SaveMessages' transaction/caller path.
	TArray<FACPChatMessage> Rewritten = {Message, Fallback};
	FACPChatMessage PlainPrompt; PlainPrompt.bStandaloneTextPrompt = true;
	FACPContentBlock PlainText; PlainText.Text = TEXT("A known standalone prompt survives reopening.");
	PlainPrompt.ContentBlocks.Add(MoveTemp(PlainText)); Rewritten.Add(MoveTemp(PlainPrompt));
	const FString RewriteId = Files.NewSession();
	// References are session-relative, so use inline-only messages here.
	for (auto& Item : Rewritten) for (auto& Part : Item.ContentBlocks) Part.ToolResultImages.Reset();
	TestTrue(TEXT("Seed full rewrite session"), Store.UpsertSession(MetadataFor(RewriteId)));
	TestTrue(TEXT("Actual full rewrite remains successful"), Store.SaveMessages(RewriteId, Rewritten));
	Loaded.Reset(); Store.LoadMessages(RewriteId, Loaded);
	if (TestEqual(TEXT("Full rewrite retains both original messages and standalone prompt"), Loaded.Num(), 3))
		TestTrue(TEXT("Full rewrite round-trips exact fields and provenance"), SameCanonical(Rewritten[0], Loaded[0])
			&& SameCanonical(Rewritten[1], Loaded[1]) && SameCanonical(Rewritten[2], Loaded[2]));
	Store.Shutdown();
	if (!TestTrue(TEXT("Reopen full rewrite with prompt provenance"), OpenStore())) return false;
	Loaded.Reset(); Store.LoadMessages(RewriteId, Loaded);
	if (TestEqual(TEXT("All rewritten rows survive another database reopen"), Loaded.Num(), 3))
		TestTrue(TEXT("Standalone provenance survives real storage and database reopen"), Loaded[2].bStandaloneTextPrompt
			&& SameCanonical(Rewritten[2], Loaded[2]));
	TArray<FACPChatMessage> Empty;
	TestTrue(TEXT("Empty rewrite clears stored message rows"), Store.SaveMessages(RewriteId, Empty));
	FNeoStackStoredMessagePage Page;
	TestTrue(TEXT("Cleared session remains a readable empty page"), Store.LoadMessagesBefore(RewriteId, INDEX_NONE, 10, Page) && Page.Messages.IsEmpty());
	AddInfo(FString::Printf(TEXT("NativeChatSerializationSidecars firstSaveMs=%.3f repeatSaveMs=%.3f images=2 encodedTCHAR=%d; single real file-store samples, not a speed comparison"), FirstSaveMs, RepeatSaveMs, Encoded.Len()));
	return true;
}

namespace
{
FACPChatMessage BenchmarkFixture(int32 Characters, bool bManyBlocks)
{
	FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant;
	Message.Timestamp = FDateTime(2026, 9, 7, 1, 2, 3);
	const int32 Count = bManyBlocks ? 512 : 1;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FACPContentBlock Block; Block.Timestamp = Message.Timestamp; Block.Type = Index % 3 == 2 ? EACPContentBlockType::ToolResult : EACPContentBlockType::Text;
		Block.Text = FString::ChrN(Characters / Count, TEXT('x'));
		if (Block.Text.Len() > 80)
			Block.Text = EscapedFixture() + Block.Text.RightChop(EscapedFixture().Len());
		Block.ToolCallId = FString::FromInt(Index); Block.ToolName = TEXT("fixture"); Block.ToolCallKind = TEXT("read");
		Block.ToolArguments = TEXT("{\"path\":\"C:/synthetic/file.cpp\"}"); Block.ToolCallStatus = TEXT("in_progress");
		Block.ToolResultContent = TEXT("Recorded tool result"); Message.ContentBlocks.Add(MoveTemp(Block));
	}
	if (bManyBlocks)
	{
		for (int32 Index = 0; Index < 128; ++Index)
		{
			FACPMessageContext Context; Context.Path = FString::Printf(TEXT("C:/synthetic/context-%d.cpp"), Index);
			Context.DisplayName = TEXT("Attached source"); Context.Type = EACPContextType::CppFile; Context.LineCount = Index;
			Message.Contexts.Add(MoveTemp(Context));
		}
	}
	return Message;
}

struct FSerializationTimings
{
	TArray<double> Legacy, Direct;
	bool bSucceeded = true;
	double Median(bool bDirect) const
	{
		TArray<double> Sorted = bDirect ? Direct : Legacy; Sorted.Sort();
		return Sorted.IsEmpty() ? 0 : Sorted[Sorted.Num() / 2];
	}
	double Maximum(bool bDirect) const
	{
		double Maximum = 0; for (const double Value : bDirect ? Direct : Legacy) Maximum = FMath::Max(Maximum, Value); return Maximum;
	}
};

FSerializationTimings MeasurePair(TFunctionRef<bool()> Legacy, TFunctionRef<bool()> Direct, TFunctionRef<void()> Prepare)
{
	FSerializationTimings Result;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		Prepare(); Result.bSucceeded &= Legacy();
		Prepare(); Result.bSucceeded &= Direct();
	}
	const auto Sample = [&](bool bDirect)
	{
		Prepare();
		const double Start = FPlatformTime::Seconds();
		const bool bOk = bDirect ? Direct() : Legacy();
		(bDirect ? Result.Direct : Result.Legacy).Add((FPlatformTime::Seconds() - Start) * 1000);
		Result.bSucceeded &= bOk;
	};
	// Alternate order to avoid always charging one implementation first. Timing
	// includes output/callable-local destruction and excludes fixture construction.
	for (int32 Index = 0; Index < 9; ++Index) { Sample(Index % 2 != 0); Sample(Index % 2 == 0); }
	return Result;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatSerializationBenchmarkTest, "NeoStack.NativeChat.Serialization.Benchmark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatSerializationBenchmarkTest::RunTest(const FString&)
{
	FSerializationFiles Files;
	const FString Id = Files.NewSession();
	struct FCase { const TCHAR* Name; int32 Characters; bool bMany; };
	const FCase Cases[] = {{TEXT("64Ki"), 64 * 1024, false}, {TEXT("1Mi"), 1024 * 1024, false},
		{TEXT("4Mi"), 4 * 1024 * 1024, false}, {TEXT("many-blocks"), 64 * 1024, true}};
	for (const FCase& Case : Cases)
	{
		FACPChatMessage Message = BenchmarkFixture(Case.Characters, Case.bMany);
		const FString LegacyJson = LegacyDomMessageToJson(Message);
		const FString DirectJson = FNeoStackChatStore::MessageToJson(Id, Message);
		if (!TestTrue(TEXT("Benchmark compares semantically identical complete output"), SameJson(LegacyJson, DirectJson))) return false;
		int64 ObservedCharacters = 0;
		const auto Serializer = MeasurePair([&]
		{
			const FString Json = LegacyDomMessageToJson(Message); ObservedCharacters += Json.Len(); return !Json.IsEmpty();
		}, [&]
		{
			const FString Json = FNeoStackChatStore::MessageToJson(Id, Message); ObservedCharacters += Json.Len(); return !Json.IsEmpty();
		}, [] {});
		TestTrue(TEXT("Every warmed serialization produces output"), Serializer.bSucceeded && ObservedCharacters > 0);
		AddInfo(FString::Printf(TEXT("NativeChatSerializationBenchmark case=%s bodyTCHAR=%d blocks=%d contexts=%d samples=9 outputTCHAR=%d legacyMedianMs=%.3f directMedianMs=%.3f legacyMaxMs=%.3f directMaxMs=%.3f scope=serializer-only"),
			Case.Name, Case.Characters, Message.ContentBlocks.Num(), Message.Contexts.Num(), DirectJson.Len(),
			Serializer.Median(false), Serializer.Median(true), Serializer.Maximum(false), Serializer.Maximum(true)));
		for (const bool bFileStore : {false, true})
		{
			FNeoStackChatStore Store;
			ON_SCOPE_EXIT { Store.Shutdown(); };
			Store.Database = MakeUnique<FSQLiteDatabase>();
			const FString Path = bFileStore ? Files.Root / (FString(Case.Name) + TEXT(".sqlite")) : TEXT(":memory:");
			if (!TestTrue(TEXT("Open isolated benchmark store"), Store.Database->Open(*Path))) return false;
			Store.bInitialized = true;
			if (!TestTrue(TEXT("Create benchmark production schema"), Store.CreateSchema())
				|| !TestTrue(TEXT("Seed benchmark metadata"), Store.UpsertSession(MetadataFor(Id)))) return false;
			// A successful WAL request can retain rollback journaling with UE's
			// default VFS. Measure the production schema's actual mode; never force
			// different connection settings just to obtain a preferred benchmark.
			FString JournalMode, LockingMode;
			int32 Synchronous = INDEX_NONE;
			const int64 JournalRows = Store.Database->Execute(TEXT("PRAGMA journal_mode;"), [&](const FSQLitePreparedStatement& Row)
			{
				Row.GetColumnValueByIndex(0, JournalMode); return ESQLitePreparedStatementExecuteRowResult::Continue;
			});
			const int64 LockingRows = Store.Database->Execute(TEXT("PRAGMA locking_mode;"), [&](const FSQLitePreparedStatement& Row)
			{
				Row.GetColumnValueByIndex(0, LockingMode); return ESQLitePreparedStatementExecuteRowResult::Continue;
			});
			const int64 SynchronousRows = Store.Database->Execute(TEXT("PRAGMA synchronous;"), [&](const FSQLitePreparedStatement& Row)
			{
				Row.GetColumnValueByIndex(0, Synchronous); return ESQLitePreparedStatementExecuteRowResult::Continue;
			});
			if (!TestTrue(TEXT("Effective journal mode is reported by the actual store connection"), JournalRows == 1 && !JournalMode.IsEmpty())
				|| !TestTrue(TEXT("Effective locking mode is reported by the actual store connection"), LockingRows == 1 && !LockingMode.IsEmpty())
				|| !TestTrue(TEXT("Production NORMAL synchronization request is active"), SynchronousRows == 1 && Synchronous == 1)) return false;
			if (!TestTrue(TEXT("Benchmark retains production journaling without disabling durability"),
				bFileStore ? (JournalMode == TEXT("delete") || JournalMode == TEXT("wal")) : JournalMode == TEXT("memory"))) return false;
			// Reference DOM path. Same
			// connection, lock, statement, bindings and per-row write semantics.
			const auto LegacySave = [&]
			{
				FScopeLock Guard(&Store.Lock);
				if (!Store.OpenIfNeeded()) return false;
				auto Statement = Store.Database->PrepareStatement(TEXT(
					"INSERT INTO chat_messages_v2 (session_id, message_index, message_json, updated_at) VALUES (?1, ?2, ?3, ?4) "
					"ON CONFLICT(session_id, message_index) DO UPDATE SET message_json=excluded.message_json, updated_at=excluded.updated_at;"));
				if (!Statement.IsValid()) return false;
				Statement.SetBindingValueByIndex(1, Id);
				Statement.SetBindingValueByIndex(2, 0);
				Statement.SetBindingValueByIndex(3, LegacyDomMessageToJson(Message));
				Statement.SetBindingValueByIndex(4, FDateTime::Now().ToIso8601());
				return Statement.Execute();
			};
			const auto Timings = MeasurePair(LegacySave, [&] { return Store.SaveMessage(Id, 0, Message); }, [&]
			{
				// Force a real changed row on every call; identical-value updates
				// can otherwise measure SQLite no-op behavior. Mutation is untimed.
				Message.ContentBlocks.Last().bToolSuccess = !Message.ContentBlocks.Last().bToolSuccess;
			});
			TestTrue(TEXT("Every warmed real database write succeeds"), Timings.bSucceeded);
			TArray<FACPChatMessage> Loaded;
			TestTrue(TEXT("Benchmark database result remains readable"), Store.LoadMessages(Id, Loaded));
			if (TestEqual(TEXT("Repeated benchmark writes replace one row"), Loaded.Num(), 1))
				TestTrue(TEXT("Benchmark persisted all canonical fields"), SameCanonical(Message, Loaded[0]));
			AddInfo(FString::Printf(TEXT("NativeChatSerializationStoreBenchmark case=%s store=%s journalMode=%s lockingMode=%s synchronous=%d samples=9 legacyMedianMs=%.3f directMedianMs=%.3f legacyMaxMs=%.3f directMaxMs=%.3f scope=serialize-bind-sqlite"),
				Case.Name, bFileStore ? TEXT("temporary-file") : TEXT("memory"), *JournalMode, *LockingMode, Synchronous,
				Timings.Median(false), Timings.Median(true), Timings.Maximum(false), Timings.Maximum(true)));
		}
	}
	AddInfo(TEXT("Serialization timings exclude producer mutation/legacy delegate copies, session-lock contention, first-sidecar I/O and rendering. No speed threshold is asserted."));
	return true;
}
#endif
