// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatStudioModel.h"
#include "MediaGenerationClient.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "StrictDoubleParse.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatStudioModel"

namespace NeoStackNativeChat
{
namespace StudioModelPrivate
{
constexpr int32 MaxResponseChars = 512 * 1024;
bool RootObject(const FString& Json, TSharedPtr<FJsonObject>& Root, FText& Error)
{
	if (Json.Len() > MaxResponseChars) { Error = LOCTEXT("TheStudioResponseIsTooLargeToDisplayTryRefreshingfa6b30", "The Studio response is too large to display. Try refreshing."); return false; }
	int32 Depth = 0; bool Quoted = false, Escaped = false;
	for (TCHAR Ch : Json)
	{
		if (Quoted) { if (Escaped) Escaped = false; else if (Ch == TEXT('\\')) Escaped = true; else if (Ch == TEXT('"')) Quoted = false; }
		else if (Ch == TEXT('"')) Quoted = true;
		else if (Ch == TEXT('{') || Ch == TEXT('[')) { if (++Depth > 32) { Error = LOCTEXT("TheStudioResponseIsTooDeeplyNestedcbf729", "The Studio response is too deeply nested."); return false; } }
		else if (Ch == TEXT('}') || Ch == TEXT(']')) --Depth;
	}
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root)
	{ Error = LOCTEXT("NeostackCloudReturnedAnInvalidStudioResponseTryRefreshin0cd14e", "NeoStack Cloud returned an invalid Studio response. Try refreshing."); return false; }
	return true;
}
FString Text(const FJsonObject& Object, const TCHAR* Key, int32 Limit = 2048)
{ FString Value; Object.TryGetStringField(Key, Value); return Value.Left(Limit); }
bool Identity(const FJsonObject& Object, const TCHAR* Key, FString& Value)
{ return Object.TryGetStringField(Key, Value) && !Value.IsEmpty() && Value.Len() <= 256; }
bool JobObject(const TSharedPtr<FJsonObject>& Object, FNativeStudioJob& Out)
{
	if (!Object || !Identity(*Object, TEXT("id"), Out.Id) || !Identity(*Object, TEXT("model"), Out.Model)) return false;
	Out.Status = Text(*Object, TEXT("status"), 32);
	if (!Out.IsActive() && Out.Status != TEXT("succeeded") && Out.Status != TEXT("failed") && Out.Status != TEXT("cancelled")) return false;
	Out.Stage = Text(*Object, TEXT("stage"), 256); Out.Error = Text(*Object, TEXT("error"), 4096);
	Out.Created = Text(*Object, TEXT("created_at"), 80); Out.Updated = Text(*Object, TEXT("updated_at"), 80);
	double Number;
	if (Object->TryGetNumberField(TEXT("progress"), Number) && FMath::IsFinite(Number)) Out.Progress = float(FMath::Clamp(Number, 0.0, 100.0));
	if (Object->TryGetNumberField(TEXT("queue_position"), Number) && FMath::IsFinite(Number) && Number >= 0 && Number <= MAX_int32) Out.QueuePosition = int32(Number);
	const TArray<TSharedPtr<FJsonValue>>* Logs;
	if (Object->TryGetArrayField(TEXT("logs"), Logs))
		for (int32 I = Logs->Num() - 1; I >= FMath::Max(0, Logs->Num() - 16); --I)
		{
			const auto& V = (*Logs)[I]; if (!V || V->Type != EJson::Object) continue;
			Out.LatestLog = Text(*V->AsObject(), TEXT("message"), 2048); if (!Out.LatestLog.IsEmpty()) break;
		}
	const auto Result = Object->TryGetField(TEXT("result"));
	// Transcription providers return recorded text directly in these result fields.
	// Do not mislabel prompts, log strings, or arbitrary nested metadata as output.
	if (Result && Result->Type == EJson::Object)
	{
		for (const TCHAR* Key : {TEXT("text"), TEXT("transcription")})
		{
			const auto Value = Result->AsObject()->TryGetField(Key);
			if (!Value || Value->Type != EJson::String || Value->AsString().IsEmpty()) continue;
			const FString& FullText = Value->AsString();
			constexpr int32 Limit = 32 * 1024;
			Out.bResultTextTruncated = FullText.Len() > Limit;
			int32 Length = FMath::Min(FullText.Len(), Limit);
			// Keep a UTF-16 surrogate pair intact at the retained prefix boundary.
			if (Out.bResultTextTruncated && Length && uint32(FullText[Length - 1]) >= 0xD800 && uint32(FullText[Length - 1]) <= 0xDBFF) --Length;
			Out.ResultText = FullText.Left(Length);
			break;
		}
	}
	// Walk only bounded result nodes; never launch URLs or download assets during parsing.
	TArray<TSharedPtr<FJsonValue>> Pending; if (Result) Pending.Add(Result);
	for (int32 Visited = 0; !Pending.IsEmpty() && Visited < 512 && Out.Results.Num() < 8; ++Visited)
	{
		const auto V = Pending.Pop(EAllowShrinking::No); if (!V) continue;
		if (V->Type == EJson::String) { const FString Url = V->AsString(); if (IsNativeStudioResultUrl(Url)) Out.Results.AddUnique(Url); }
		else if (V->Type == EJson::Array) { for (const auto& Child : V->AsArray()) { if (Pending.Num() >= 512) break; Pending.Add(Child); } }
		else if (V->Type == EJson::Object) { for (const auto& Child : V->AsObject()->Values) { if (Pending.Num() >= 512) break; Pending.Add(Child.Value); } }
	}
	FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Out.Fingerprint));
	return true;
}
class FStudioService final : public INativeStudioService
{
public:
	void Models(FDone Done) override { FMediaGenerationClient::Get().FetchModels(MoveTemp(Done)); }
	void Jobs(FDone Done) override { FMediaGenerationClient::Get().ListJobs(MoveTemp(Done)); }
	void Submit(const FString& Model, const TSharedRef<FJsonObject>& Input, FDone Done) override { FMediaGenerationClient::Get().SubmitJob(Model, Input, MoveTemp(Done)); }
	void SubmitPrepared(TArray<uint8>&& Utf8, FDone Done) override { FMediaGenerationClient::Get().SubmitPreparedJob(MoveTemp(Utf8), MoveTemp(Done)); }
	void Read(const FString& Job, FDone Done) override { FMediaGenerationClient::Get().GetJob(Job, MoveTemp(Done)); }
	void Cancel(const FString& Job, FDone Done) override { FMediaGenerationClient::Get().CancelJob(Job, MoveTemp(Done)); }
};
}
bool IsNativeStudioResultUrl(const FString& Url)
{
	const int32 Prefix = Url.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase) ? 8 : Url.StartsWith(TEXT("http://"), ESearchCase::IgnoreCase) ? 7 : 0;
	if (!Prefix || Url.Len() <= Prefix || Url.Len() > 4096) return false;
	for (TCHAR Ch : Url) if (Ch <= TEXT(' ') || Ch == TEXT('\\') || Ch == 127) return false;
	FString Authority = Url.Mid(Prefix); int32 End;
	if (Authority.FindChar(TEXT('/'), End)) Authority.LeftInline(End);
	if (Authority.FindChar(TEXT('?'), End)) Authority.LeftInline(End);
	if (Authority.FindChar(TEXT('#'), End)) Authority.LeftInline(End);
	return !Authority.IsEmpty() && !Authority.Contains(TEXT("@"));
}
bool ParseNativeStudioModels(const FString& Json, TArray<TSharedPtr<FNativeStudioModel>>& Out, FText& Error)
{
	using namespace StudioModelPrivate;
	TSharedPtr<FJsonObject> Root; if (!RootObject(Json, Root, Error)) return false;
	const TArray<TSharedPtr<FJsonValue>>* Rows;
	if (!Root->TryGetArrayField(TEXT("data"), Rows) || Rows->Num() > 128) { Error = LOCTEXT("TheStudioModelCatalogIsInvalidOrExceedsItsDisplayLimit6d74f0", "The Studio model catalog is invalid or exceeds its display limit."); return false; }
	TArray<TSharedPtr<FNativeStudioModel>> Parsed; TSet<FString> Ids;
	for (const auto& Row : *Rows)
	{
		if (!Row || Row->Type != EJson::Object) { Error = LOCTEXT("TheStudioCatalogContainsAnInvalidModelde9a29", "The Studio catalog contains an invalid model."); return false; }
		const auto O = Row->AsObject(); auto Model = MakeShared<FNativeStudioModel>();
		if (!Identity(*O, TEXT("id"), Model->Id) || !Identity(*O, TEXT("name"), Model->Name) || Ids.Contains(Model->Id)) { Error = LOCTEXT("TheStudioCatalogContainsAMissingOrDuplicateModelIdentityb6b164", "The Studio catalog contains a missing or duplicate model identity."); return false; }
		Ids.Add(Model->Id); Model->Kind = Text(*O, TEXT("kind"), 32); Model->Description = Text(*O, TEXT("description"));
		const TSharedPtr<FJsonObject>* Caps;
		if (O->TryGetObjectField(TEXT("capabilities"), Caps)) (*Caps)->TryGetBoolField(TEXT("cancellation"), Model->bCanCancel);
		TSet<FString> Required; const TArray<TSharedPtr<FJsonValue>>* Values;
		if (O->TryGetArrayField(TEXT("required"), Values)) for (const auto& V : *Values) if (V && V->Type == EJson::String) Required.Add(V->AsString());
		if (!O->TryGetArrayField(TEXT("fields"), Values) || Values->Num() > 32) { Error = LOCTEXT("ThisStudioModelHasAnUnsupportedForm8bd551", "This Studio model has an unsupported form."); return false; }
		TSet<FString> Names;
		for (const auto& V : *Values)
		{
			if (!V || V->Type != EJson::Object) { Error = LOCTEXT("TheStudioCatalogContainsAnInvalidInputFieldd80f1a", "The Studio catalog contains an invalid input field."); return false; }
			const auto F = V->AsObject(); FNativeStudioField Field;
			if (!Identity(*F, TEXT("name"), Field.Name) || Names.Contains(Field.Name)) { Error = LOCTEXT("AStudioInputFieldHasAMissingOrDuplicateName44cd96", "A Studio input field has a missing or duplicate name."); return false; }
			Names.Add(Field.Name); Field.Type = Text(*F, TEXT("type"), 32); Field.Description = Text(*F, TEXT("description"));
			if (Field.Type != TEXT("string") && Field.Type != TEXT("string_array") && Field.Type != TEXT("boolean") && Field.Type != TEXT("number") && Field.Type != TEXT("integer")) { Error = LOCTEXT("ThisStudioModelRequiresAnUnsupportedInputTypeadd80c", "This Studio model requires an unsupported input type."); return false; }
			F->TryGetBoolField(TEXT("required"), Field.bRequired); Field.bRequired |= Required.Contains(Field.Name);
			F->TryGetBoolField(TEXT("multiline"), Field.bMultiline); double Number;
			if (F->TryGetNumberField(TEXT("minimum"), Number) && FMath::IsFinite(Number)) Field.Minimum = Number;
			if (F->TryGetNumberField(TEXT("maximum"), Number) && FMath::IsFinite(Number)) Field.Maximum = Number;
			const TArray<TSharedPtr<FJsonValue>>* Options;
			if (F->TryGetArrayField(TEXT("enum"), Options))
			{
				if (Options->Num() > 128) { Error = LOCTEXT("AStudioFieldHasTooManyOptions9e11d9", "A Studio field has too many options."); return false; }
				for (const auto& Option : *Options) if (Option && Option->Type == EJson::String && Option->AsString().Len() <= 1024) Field.Options.Add(MakeShared<FString>(Option->AsString()));
			}
			const auto Default = F->TryGetField(TEXT("default"));
			if (Default && Default->Type != EJson::Null)
			{
				Field.bHasDefault = true;
				if (Default->Type == EJson::String) Field.DefaultValue = Default->AsString().Left(16384);
				else if (Default->Type == EJson::Boolean) Field.DefaultValue = Default->AsBool() ? TEXT("true") : TEXT("false");
				else if (Default->Type == EJson::Number) Field.DefaultValue = FString::Printf(TEXT("%.17g"), Default->AsNumber());
				else Field.bHasDefault = false;
			}
			Model->Fields.Add(MoveTemp(Field));
		}
		for (const auto& Name : Required) if (!Names.Contains(Name)) { Error = LOCTEXT("ARequiredStudioInputIsMissingFromItsForm6644c2", "A required Studio input is missing from its form."); return false; }
		Parsed.Add(Model);
	}
	Out = MoveTemp(Parsed); return true;
}
bool ParseNativeStudioJobs(const FString& Json, TArray<TSharedPtr<FNativeStudioJob>>& Out, FText& Error)
{
	using namespace StudioModelPrivate;
	TSharedPtr<FJsonObject> Root; if (!RootObject(Json, Root, Error)) return false;
	const TArray<TSharedPtr<FJsonValue>>* Rows;
	if (!Root->TryGetArrayField(TEXT("jobs"), Rows) || Rows->Num() > 50) { Error = LOCTEXT("TheStudioJobListIsInvalidOrExceedsItsDisplayLimitc53401", "The Studio job list is invalid or exceeds its display limit."); return false; }
	TArray<TSharedPtr<FNativeStudioJob>> Parsed; TSet<FString> Ids;
	for (const auto& Row : *Rows)
	{
		auto Job = MakeShared<FNativeStudioJob>();
		if (!Row || Row->Type != EJson::Object || !JobObject(Row->AsObject(), *Job) || Ids.Contains(Job->Id)) { Error = LOCTEXT("TheStudioJobListContainsAnInvalidOrDuplicateJob1874b4", "The Studio job list contains an invalid or duplicate job."); return false; }
		Ids.Add(Job->Id); Parsed.Add(Job);
	}
	Out = MoveTemp(Parsed); return true;
}
bool ParseNativeStudioJob(const FString& Json, FNativeStudioJob& Out, FText& Error)
{
	using namespace StudioModelPrivate;
	TSharedPtr<FJsonObject> Root; if (!RootObject(Json, Root, Error)) return false;
	const TSharedPtr<FJsonObject>* Job; FNativeStudioJob Parsed;
	if (!Root->TryGetObjectField(TEXT("job"), Job) || !JobObject(*Job, Parsed)) { Error = LOCTEXT("NeostackCloudDidNotReturnAValidGenerationJobRefreshJobsB19a36e", "NeoStack Cloud did not return a valid generation job. Refresh jobs before submitting again."); return false; }
	Out = MoveTemp(Parsed); return true;
}
bool BuildNativeStudioInput(const FNativeStudioModel& Model, const FNativeStudioDraft& Draft, TSharedPtr<FJsonObject>& Out, FText& Error)
{
	auto Input = MakeShared<FJsonObject>(); int32 Total = 0;
	for (const auto& Field : Model.Fields)
	{
		const auto Found = Draft.Find(Field.Name); const FString Raw = Found ? *Found : Field.bHasDefault ? Field.DefaultValue : FString();
		Total += Raw.Len(); if (Raw.Len() > 16384 || Total > 65536) { Error = LOCTEXT("ThisGenerationInputIsTooLongShortenThePromptOrInputUrls2ecf52", "This generation input is too long. Shorten the prompt or input URLs."); return false; }
		if (Raw.TrimStartAndEnd().IsEmpty()) { if (Field.bRequired) { Error = FText::Format(LOCTEXT("RequiredField", "{Field} is required."), FFormatNamedArguments{{TEXT("Field"), FText::FromString(Field.Name.Replace(TEXT("_"), TEXT(" ")))}}); return false; } continue; }
		if (!Field.Options.IsEmpty() && !Field.Options.ContainsByPredicate([&](const auto& Option) { return *Option == Raw; })) { Error = FText::Format(LOCTEXT("SupportedField", "Choose a supported value for {Field}."), FFormatNamedArguments{{TEXT("Field"), FText::FromString(Field.Name.Replace(TEXT("_"), TEXT(" ")))}}); return false; }
		if (Field.Type == TEXT("string")) Input->SetStringField(Field.Name, Raw);
		else if (Field.Type == TEXT("string_array"))
		{
			TArray<FString> Lines; Raw.ParseIntoArrayLines(Lines, true); TArray<TSharedPtr<FJsonValue>> Array;
			for (auto& Line : Lines) { Line.TrimStartAndEndInline(); if (!Line.IsEmpty()) Array.Add(MakeShared<FJsonValueString>(Line)); }
			if (Array.Num() > 64) { Error = FText::Format(LOCTEXT("EntryLimit", "Use at most 64 entries for {Field}."), FFormatNamedArguments{{TEXT("Field"), FText::FromString(Field.Name.Replace(TEXT("_"), TEXT(" ")))}}); return false; }
			Input->SetArrayField(Field.Name, Array);
		}
		else if (Field.Type == TEXT("boolean"))
		{
			if (Raw != TEXT("true") && Raw != TEXT("false")) { Error = FText::Format(LOCTEXT("BooleanField", "Choose enabled or disabled for {Field}."), FFormatNamedArguments{{TEXT("Field"), FText::FromString(Field.Name.Replace(TEXT("_"), TEXT(" ")))}}); return false; }
			Input->SetBoolField(Field.Name, Raw == TEXT("true"));
		}
		else
		{
			const auto Utf8 = StringCast<UTF8CHAR>(*Raw); const char* Begin = reinterpret_cast<const char*>(Utf8.Get()); double Number = 0;
			const bool bParsed = NeoStackStrictDouble::Parse(Begin, Begin + Utf8.Length(), Number);
			if (!bParsed || !FMath::IsFinite(Number)
				|| (Field.Type == TEXT("integer") && FMath::FloorToDouble(Number) != Number)) { Error = FText::Format(LOCTEXT("NumericField", "Enter a valid {Type} for {Field}."), FFormatNamedArguments{{TEXT("Type"), Field.Type == TEXT("integer") ? LOCTEXT("Integer", "integer") : LOCTEXT("Number", "number")}, {TEXT("Field"), FText::FromString(Field.Name)}}); return false; }
			if ((Field.Minimum.IsSet() && Number < Field.Minimum.GetValue()) || (Field.Maximum.IsSet() && Number > Field.Maximum.GetValue())) { Error = FText::Format(LOCTEXT("FieldRange", "{Field} is outside the supported range."), FFormatNamedArguments{{TEXT("Field"), FText::FromString(Field.Name.Replace(TEXT("_"), TEXT(" ")))}}); return false; }
			Input->SetNumberField(Field.Name, Number);
		}
	}
	Out = Input; return true;
}
TSharedRef<INativeStudioService> MakeNativeStudioService() { return MakeShared<StudioModelPrivate::FStudioService>(); }
}

#undef LOCTEXT_NAMESPACE
