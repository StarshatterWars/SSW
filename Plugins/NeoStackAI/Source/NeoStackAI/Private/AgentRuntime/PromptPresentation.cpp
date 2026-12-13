// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/PromptPresentation.h"
#include "NativeChat/NativeChatJson.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Containers/StringView.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include <initializer_list>

namespace NeoStackPromptPresentation
{
namespace
{
const TCHAR* Convention = TEXT("unreal-local-wall-v1");
bool Bounded(const FString& Text, int32 Limit)
{
	if (Text.Len() > Limit) return false;
	int32 Units = 0;
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		const uint32 Character = static_cast<uint32>(Text[Index]);
		if (!Character) return false;
		if (sizeof(TCHAR) == 2 && Character >= 0xd800 && Character <= 0xdbff)
		{
			if (++Index >= Text.Len()) return false;
			const uint32 Low = static_cast<uint32>(Text[Index]);
			if (Low < 0xdc00 || Low > 0xdfff) return false;
			Units += 2;
		}
		else
		{
			if ((Character >= 0xd800 && Character <= 0xdfff) || Character > 0x10ffff) return false;
			Units += Character > 0xffff ? 2 : 1;
		}
		if (Units > Limit) return false;
	}
	return true;
}
const TCHAR* ContextType(EACPContextType Type)
{
	switch (Type)
	{
	case EACPContextType::Blueprint: return TEXT("Blueprint");
	case EACPContextType::CppFile: return TEXT("CppFile");
	case EACPContextType::Asset: return TEXT("Asset");
	case EACPContextType::Folder: return TEXT("Folder");
	case EACPContextType::Unknown: return TEXT("Unknown");
	default: return nullptr;
	}
}
const TCHAR* ContextStatus(EACPContextStatus Status)
{
	switch (Status)
	{
	case EACPContextStatus::Resolved: return TEXT("Resolved");
	case EACPContextStatus::NotFound: return TEXT("NotFound");
	case EACPContextStatus::Truncated: return TEXT("Truncated");
	default: return nullptr;
	}
}
bool Fields(const FJsonObject& Object, std::initializer_list<const TCHAR*> Allowed)
{
	if (Object.Values.Num() > static_cast<int32>(Allowed.size())) return false;
	for (const auto& Pair : Object.Values)
	{
		bool bFound = false;
		for (const TCHAR* Key : Allowed)
			if (FStringView(*Pair.Key, Pair.Key.Len()).Equals(Key, ESearchCase::CaseSensitive)) { bFound = true; break; }
		if (!bFound) return false;
	}
	return true;
}
bool String(const FJsonObject& Object, const TCHAR* Key, int32 Limit, FString& Out)
{
	const auto Value = Object.TryGetField(Key);
	// All supported UE JSON string types report owned allocation without copying.
	// Refuse an oversized DOM string before TryGetString creates an owned copy.
	if (!Value || Value->Type != EJson::String || Value->GetMemoryFootprint() > static_cast<SIZE_T>(Limit + 1) * 4 + 256) return false;
	return Value->TryGetString(Out) && Bounded(Out, Limit);
}
bool Boolean(const FJsonObject& Object, const TCHAR* Key, bool& Out)
{
	const auto Value = Object.TryGetField(Key);
	return Value && Value->Type == EJson::Boolean && Value->TryGetBool(Out);
}
bool Integer(const FJsonObject& Object, const TCHAR* Key, int32 Max, int32& Out)
{
	const auto Value = Object.TryGetField(Key); double Number = 0;
	if (!Value || Value->Type != EJson::Number || !Value->TryGetNumber(Number) || !FMath::IsFinite(Number)
		|| Number < 0 || Number > static_cast<double>(Max) || FMath::FloorToDouble(Number) != Number) return false;
	Out = static_cast<int32>(Number); return true;
}
bool Guid(const FString& Text, FGuid& Out)
{ return Text.Len() == 36 && FGuid::ParseExact(Text, EGuidFormats::DigitsWithHyphens, Out) && Out.IsValid(); }
bool Timestamp(const FString& Text, FDateTime& Out)
{ return Text.Len() == 24 && FDateTime::ParseIso8601(*Text, Out) && Out.ToIso8601().Equals(Text, ESearchCase::CaseSensitive); }
bool OptionalString(const FJsonObject& Object, const TCHAR* Key, int32 Limit, TOptional<FString>& Out)
{
	if (!Object.HasField(Key)) return true;
	FString Value; if (!String(Object, Key, Limit, Value)) return false;
	Out = MoveTemp(Value); return true;
}
bool OptionalInt(const FJsonObject& Object, const TCHAR* Key, TOptional<int32>& Out)
{
	if (!Object.HasField(Key)) return true;
	int32 Value; if (!Integer(Object, Key, 65536, Value)) return false;
	Out = Value; return true;
}
bool Validate(const FACPUserPromptPresentation& Value)
{
	if (!Value.MessageId.IsValid() || Value.CommandId.IsEmpty() || !Bounded(Value.CommandId, 128)
		|| !Bounded(Value.DisplayText, MaxDisplayCharacters) || Value.Contexts.Num() > MaxContexts || Value.Attachments.Num() > MaxAttachments) return false;
	FDateTime ParsedTime;
	if (!Timestamp(Value.Timestamp.ToIso8601(), ParsedTime) || ParsedTime != Value.Timestamp) return false;
	if (Value.bStandaloneTextPrompt && (Value.DisplayText.IsEmpty() || !Value.Contexts.IsEmpty() || !Value.Attachments.IsEmpty())) return false;
	for (const auto& Context : Value.Contexts)
		if (!Bounded(Context.Path, 4096) || !Bounded(Context.DisplayName, 1024) || !ContextType(Context.Type) || !ContextStatus(Context.Status)
			|| Context.LineCount < 0 || !Bounded(Context.ErrorMessage, 4096)) return false;
	for (const auto& Attachment : Value.Attachments)
	{
		if (!Attachment.Id.IsValid() || Attachment.Kind.IsEmpty() || !Bounded(Attachment.Kind, 64) || !Bounded(Attachment.Label, 1024)
			|| (Attachment.Reference && !Bounded(*Attachment.Reference, 4096)) || (Attachment.MimeType && !Bounded(*Attachment.MimeType, 128))
			|| (Attachment.Width && (*Attachment.Width < 0 || *Attachment.Width > 65536))
			|| (Attachment.Height && (*Attachment.Height < 0 || *Attachment.Height > 65536))) return false;
	}
	return true;
}
}

bool Serialize(const FACPUserPromptPresentation& Value, FString& OutJson, FString& Error)
{
	OutJson.Reset(); Error = TEXT("Prompt display metadata is invalid or exceeds supported limits. Reduce the text or attached context and try again.");
	if (!Validate(Value)) return false;
	FString Json;
	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("version"), 1);
	Writer->WriteValue(TEXT("messageId"), Value.MessageId.ToString(EGuidFormats::DigitsWithHyphens));
	Writer->WriteValue(TEXT("commandId"), Value.CommandId);
	Writer->WriteValue(TEXT("timestamp"), Value.Timestamp.ToIso8601());
	Writer->WriteValue(TEXT("timestampConvention"), Convention);
	Writer->WriteValue(TEXT("displayText"), Value.DisplayText);
	Writer->WriteValue(TEXT("standaloneTextPrompt"), Value.bStandaloneTextPrompt);
	Writer->WriteArrayStart(TEXT("contexts"));
	for (const auto& Context : Value.Contexts)
	{
		Writer->WriteObjectStart(); Writer->WriteValue(TEXT("path"), Context.Path); Writer->WriteValue(TEXT("displayName"), Context.DisplayName);
		Writer->WriteValue(TEXT("type"), ContextType(Context.Type)); Writer->WriteValue(TEXT("status"), ContextStatus(Context.Status));
		Writer->WriteValue(TEXT("lineCount"), Context.LineCount); Writer->WriteValue(TEXT("truncated"), Context.bTruncated);
		Writer->WriteValue(TEXT("errorMessage"), Context.ErrorMessage); Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd(); Writer->WriteArrayStart(TEXT("attachments"));
	for (const auto& Attachment : Value.Attachments)
	{
		Writer->WriteObjectStart(); Writer->WriteValue(TEXT("id"), Attachment.Id.ToString(EGuidFormats::DigitsWithHyphens));
		Writer->WriteValue(TEXT("kind"), Attachment.Kind); Writer->WriteValue(TEXT("label"), Attachment.Label);
		if (Attachment.Reference) Writer->WriteValue(TEXT("reference"), *Attachment.Reference);
		if (Attachment.MimeType) Writer->WriteValue(TEXT("mimeType"), *Attachment.MimeType);
		if (Attachment.Width) Writer->WriteValue(TEXT("width"), *Attachment.Width);
		if (Attachment.Height) Writer->WriteValue(TEXT("height"), *Attachment.Height);
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd(); Writer->WriteObjectEnd(); Writer->Close();
	if (Json.Len() > MaxEncodedBytes || FTCHARToUTF8(*Json).Length() > MaxEncodedBytes) return false;
	OutJson = MoveTemp(Json); Error.Reset(); return true;
}

bool Parse(const TSharedPtr<FJsonObject>& Object, const FString& ExpectedCommandId,
	FACPUserPromptPresentationPtr& Out, FString& Error)
{
	Out.Reset(); Error = TEXT("Prompt display metadata is malformed or exceeds supported limits.");
	if (!Object || !Fields(*Object, {TEXT("version"), TEXT("messageId"), TEXT("commandId"), TEXT("timestamp"), TEXT("timestampConvention"),
		TEXT("displayText"), TEXT("standaloneTextPrompt"), TEXT("contexts"), TEXT("attachments")})) return false;
	auto Value = MakeShared<FACPUserPromptPresentation, ESPMode::ThreadSafe>();
	int32 Version; FString Id, Time, Policy;
	if (!Integer(*Object, TEXT("version"), 1, Version) || Version != 1 || !String(*Object, TEXT("messageId"), 36, Id) || !Guid(Id, Value->MessageId)
		|| !String(*Object, TEXT("commandId"), 128, Value->CommandId) || !Value->CommandId.Equals(ExpectedCommandId, ESearchCase::CaseSensitive)
		|| !String(*Object, TEXT("timestamp"), 24, Time) || !Timestamp(Time, Value->Timestamp)
		|| !String(*Object, TEXT("timestampConvention"), 32, Policy) || !Policy.Equals(Convention, ESearchCase::CaseSensitive)
		|| !String(*Object, TEXT("displayText"), MaxDisplayCharacters, Value->DisplayText)
		|| !Boolean(*Object, TEXT("standaloneTextPrompt"), Value->bStandaloneTextPrompt)) return false;
	const TArray<TSharedPtr<FJsonValue>> *Contexts = nullptr, *Attachments = nullptr;
	if (!Object->TryGetArrayField(TEXT("contexts"), Contexts) || !Contexts || Contexts->Num() > MaxContexts
		|| !Object->TryGetArrayField(TEXT("attachments"), Attachments) || !Attachments || Attachments->Num() > MaxAttachments) return false;
	for (const auto& Entry : *Contexts)
	{
		if (!Entry || Entry->Type != EJson::Object) return false;
		const auto Context = Entry->AsObject();
		if (!Context || !Fields(*Context, {TEXT("path"), TEXT("displayName"), TEXT("type"), TEXT("status"), TEXT("lineCount"), TEXT("truncated"), TEXT("errorMessage")})) return false;
		FACPMessageContext Row; FString Type, Status;
		if (!String(*Context, TEXT("path"), 4096, Row.Path) || !String(*Context, TEXT("displayName"), 1024, Row.DisplayName)
			|| !String(*Context, TEXT("type"), 16, Type) || !String(*Context, TEXT("status"), 16, Status)
			|| !Integer(*Context, TEXT("lineCount"), MAX_int32, Row.LineCount) || !Boolean(*Context, TEXT("truncated"), Row.bTruncated)
			|| !String(*Context, TEXT("errorMessage"), 4096, Row.ErrorMessage)) return false;
		bool bTypeFound = false, bStatusFound = false;
		for (const auto Candidate : {EACPContextType::Blueprint, EACPContextType::CppFile, EACPContextType::Asset, EACPContextType::Folder, EACPContextType::Unknown})
			if (Type.Equals(ContextType(Candidate), ESearchCase::CaseSensitive)) { Row.Type = Candidate; bTypeFound = true; break; }
		for (const auto Candidate : {EACPContextStatus::Resolved, EACPContextStatus::NotFound, EACPContextStatus::Truncated})
			if (Status.Equals(ContextStatus(Candidate), ESearchCase::CaseSensitive)) { Row.Status = Candidate; bStatusFound = true; break; }
		if (!bTypeFound || !bStatusFound) return false;
		Value->Contexts.Add(MoveTemp(Row));
	}
	for (const auto& Entry : *Attachments)
	{
		if (!Entry || Entry->Type != EJson::Object) return false;
		const auto Attachment = Entry->AsObject();
		if (!Attachment || !Fields(*Attachment, {TEXT("id"), TEXT("kind"), TEXT("label"), TEXT("reference"), TEXT("mimeType"), TEXT("width"), TEXT("height")})) return false;
		FACPUserPromptAttachment Row;
		if (!String(*Attachment, TEXT("id"), 36, Id) || !Guid(Id, Row.Id) || !String(*Attachment, TEXT("kind"), 64, Row.Kind)
			|| !String(*Attachment, TEXT("label"), 1024, Row.Label) || !OptionalString(*Attachment, TEXT("reference"), 4096, Row.Reference)
			|| !OptionalString(*Attachment, TEXT("mimeType"), 128, Row.MimeType) || !OptionalInt(*Attachment, TEXT("width"), Row.Width)
			|| !OptionalInt(*Attachment, TEXT("height"), Row.Height)) return false;
		Value->Attachments.Add(MoveTemp(Row));
	}
	FString Canonical;
	if (!Serialize(*Value, Canonical, Error)) return false;
	Out = Value; Error.Reset(); return true;
}
bool ParseJson(const FString& Json, const FString& ExpectedCommandId, FACPUserPromptPresentationPtr& Out, FString& Error)
{
	Out.Reset(); Error = TEXT("Prompt display metadata is malformed or exceeds supported limits.");
	if (!NeoStackNativeChat::IsNativeJsonArgumentSafe(Json, MaxEncodedBytes) || !Bounded(Json, MaxEncodedBytes)
		|| FTCHARToUTF8(*Json).Length() > MaxEncodedBytes) return false;
	TSharedPtr<FJsonObject> Object;
	return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object) && Parse(Object, ExpectedCommandId, Out, Error);
}
bool ParseStored(const TSharedPtr<FJsonObject>& Object, FACPUserPromptPresentationPtr& Out, FString& Error)
{
	Out.Reset();
	Error = TEXT("Saved prompt display metadata is malformed or exceeds supported limits.");
	FString CommandId;
	return Object && String(*Object, TEXT("commandId"), 128, CommandId) && Parse(Object, CommandId, Out, Error);
}

FACPUserPromptPresentationPtr Capture(const FACPAgentPrompt& Prompt, const FString& DisplayText,
	const TArray<FACPMessageContext>& Contexts, bool bStandaloneTextPrompt, FString& Error)
{
	Error = TEXT("Prompt display metadata exceeds supported limits. Reduce the text or attached context and try again.");
	if (!Bounded(DisplayText, MaxDisplayCharacters) || Contexts.Num() > MaxContexts || Prompt.Attachments.Num() > MaxAttachments) return nullptr;
	for (const auto& Context : Contexts)
		if (!Bounded(Context.Path, 4096) || !Bounded(Context.DisplayName, 1024) || !Bounded(Context.ErrorMessage, 4096)) return nullptr;
	auto Value = MakeShared<FACPUserPromptPresentation, ESPMode::ThreadSafe>();
	Value->MessageId = FGuid::NewGuid();
	Value->CommandId = FString::Printf(TEXT("prompt-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
	// Preserve Unreal's existing local-wall convention. Quantize once, so the
	// live row and its ISO millisecond representation have exactly equal ticks.
	const int64 NowTicks = FDateTime::Now().GetTicks();
	Value->Timestamp = FDateTime(NowTicks - NowTicks % 10000);
	Value->DisplayText = DisplayText; Value->Contexts = Contexts;
	Value->bStandaloneTextPrompt = bStandaloneTextPrompt && Prompt.IsStandaloneTextSubmission(DisplayText, !Contexts.IsEmpty());
	for (const auto& Attachment : Prompt.Attachments)
	{
		FACPUserPromptAttachment Row;
		Row.Id = Attachment.AttachmentId;
		const auto Describe = [&Row](const TCHAR* Kind, const FString& Label, const FString& Reference, const FString& Mime = FString())
		{
			if (!Bounded(Label, 1024) || !Bounded(Reference, 4096) || !Bounded(Mime, 128)) return false;
			Row.Kind = Kind; Row.Label = Label.IsEmpty() ? Row.Kind : Label;
			if (!Reference.IsEmpty()) Row.Reference = Reference;
			if (!Mime.IsEmpty()) Row.MimeType = Mime;
			return true;
		};
		switch (Attachment.Type)
		{
		case EACPAttachmentType::BlueprintNode:
			if (!Describe(TEXT("BlueprintNode"), Attachment.NodeAttachment.NodeTitle, Attachment.NodeAttachment.BlueprintPath)) return nullptr;
			break;
		case EACPAttachmentType::Blueprint:
			if (!Describe(TEXT("Blueprint"), Attachment.BlueprintAttachment.DisplayName, Attachment.BlueprintAttachment.AssetPath)) return nullptr;
			break;
		case EACPAttachmentType::ImageAsset:
			if (!Describe(TEXT("ImageAsset"), Attachment.ImageAttachment.DisplayName, Attachment.ImageAttachment.Path, Attachment.ImageAttachment.MimeType)) return nullptr;
			Row.Width = Attachment.ImageAttachment.Width; Row.Height = Attachment.ImageAttachment.Height;
			break;
		case EACPAttachmentType::FileAsset:
			if (!Describe(TEXT("FileAsset"), Attachment.FileAttachment.DisplayName, Attachment.FileAttachment.Path, Attachment.FileAttachment.MimeType)) return nullptr;
			break;
		case EACPAttachmentType::Actor:
			if (!Describe(TEXT("Actor"), Attachment.ActorAttachment.ActorLabel, Attachment.ActorAttachment.BlueprintPath)) return nullptr;
			break;
		case EACPAttachmentType::GenericObject:
			if (!Describe(TEXT("GenericObject"), Attachment.GenericObjectAttachment.DisplayName, Attachment.GenericObjectAttachment.AssetPath)) return nullptr;
			break;
		default: return nullptr;
		}
		Value->Attachments.Add(MoveTemp(Row));
	}
	FString Encoded;
	if (!Serialize(*Value, Encoded, Error)) return nullptr;
	return Value;
}
bool ContextsEqual(const TArray<FACPMessageContext>& Left, const TArray<FACPMessageContext>& Right)
{
	if (Left.Num() != Right.Num()) return false;
	for (int32 I = 0; I < Left.Num(); ++I)
	{
		const auto& A = Left[I]; const auto& B = Right[I];
		if (!A.Path.Equals(B.Path, ESearchCase::CaseSensitive) || !A.DisplayName.Equals(B.DisplayName, ESearchCase::CaseSensitive)
			|| A.Type != B.Type || A.Status != B.Status || A.LineCount != B.LineCount || A.bTruncated != B.bTruncated
			|| !A.ErrorMessage.Equals(B.ErrorMessage, ESearchCase::CaseSensitive)) return false;
	}
	return true;
}
bool MatchesMessage(const FACPUserPromptPresentation& Value, const FACPChatMessage& Message)
{
	return Message.Role == EACPMessageRole::User && Message.MessageId == Value.MessageId
		&& Message.Timestamp == Value.Timestamp
		&& Message.ContentBlocks.Num() == 1 && Message.ContentBlocks[0].Type == EACPContentBlockType::Text
		&& Message.ContentBlocks[0].Text.Equals(Value.DisplayText, ESearchCase::CaseSensitive)
		&& Message.bStandaloneTextPrompt == Value.bStandaloneTextPrompt && ContextsEqual(Value.Contexts, Message.Contexts)
		&& (!Value.bStandaloneTextPrompt || Message.ProviderText.IsEmpty());
}
}
