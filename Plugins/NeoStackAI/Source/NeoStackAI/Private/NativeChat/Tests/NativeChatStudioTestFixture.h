// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "NativeChat/NativeChatStudioModel.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace NeoStackNativeChat::StudioTest
{
inline FString Catalog()
{
	return TEXT(R"({"data":[{"id":"fixture-image","name":"Fixture image model","kind":"image","description":"A synthetic catalog for native Studio checks.","capabilities":{"cancellation":true},"required":["prompt"],"fields":[{"name":"prompt","type":"string","multiline":true,"description":"Describe the image.","required":true},{"name":"size","type":"string","enum":["square","wide"],"default":"square"},{"name":"count","type":"integer","minimum":1,"maximum":4,"default":1},{"name":"private","type":"boolean","default":true}]},{"id":"fixture-audio","name":"Fixture audio model","kind":"audio","description":"A synthetic audio catalog entry.","capabilities":{"cancellation":false},"required":["text"],"fields":[{"name":"text","type":"string","multiline":true,"required":true}]}]})");
}
inline FString Job(const TCHAR* Status = TEXT("queued"), const TCHAR* Id = TEXT("fixture-job"))
{
	return FString::Printf(TEXT(R"({"job":{"id":"%s","model":"fixture-image","status":"%s","stage":"%s","progress":42,"queue_position":2,"logs":[{"message":"Synthetic worker status."}],"result":{"image":{"url":"https://example.test/studio/result.png"}},"created_at":"2026-09-08T00:00:00Z","updated_at":"2026-09-08T00:00:01Z"}})"), Id, Status, Status);
}
inline FString List(const TCHAR* Status = TEXT("queued"))
{
	FString Result = Job(Status); Result.ReplaceInline(TEXT("{\"job\":"), TEXT("{\"jobs\":["));
	Result.LeftChopInline(1); return Result + TEXT("]}");
}
inline FString TextJob(const FString& Text, const TCHAR* Key = TEXT("text"), bool bList = false)
{
	auto Result = MakeShared<FJsonObject>(); Result->SetStringField(Key, Text);
	Result->SetStringField(TEXT("url"), TEXT("https://example.test/studio/transcript.txt"));
	auto Job = MakeShared<FJsonObject>(); Job->SetStringField(TEXT("id"), TEXT("fixture-transcription"));
	Job->SetStringField(TEXT("model"), TEXT("elevenlabs-scribe-v2")); Job->SetStringField(TEXT("status"), TEXT("succeeded"));
	Job->SetObjectField(TEXT("result"), Result);
	auto Root = MakeShared<FJsonObject>();
	if (bList) Root->SetArrayField(TEXT("jobs"), {MakeShared<FJsonValueObject>(Job)});
	else Root->SetObjectField(TEXT("job"), Job);
	FString Json; FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Json)); return Json;
}
inline FString FileCatalog()
{
	return TEXT(R"({"data":[{"id":"meshy-v6-image-to-3d","name":"Fixture image file model","kind":"3d","description":"Synthetic local file input contract.","capabilities":{"cancellation":true},"required":["image_url"],"fields":[{"name":"image_url","type":"string","required":true}]},{"id":"tripo-v2.5-image-to-3d","name":"Second fixture image file model","kind":"3d","required":["image_url"],"fields":[{"name":"image_url","type":"string","required":true}]}]})");
}
class FService final : public INativeStudioService
{
public:
	struct FPending { FString Kind; FDone Done; };
	TArray<FPending> Pending;
	TSharedPtr<FJsonObject> SubmittedInput;
	FString SubmittedModel;
	TArray<uint8> PreparedBytes;
	int32 PreparedCount = 0;
	int32 SubmitCount = 0, CancelCount = 0, ReadCount = 0, ModelCount = 0, ListCount = 0;
	void Models(FDone Done) override { ++ModelCount; Pending.Add({TEXT("models"), MoveTemp(Done)}); }
	void Jobs(FDone Done) override { ++ListCount; Pending.Add({TEXT("jobs"), MoveTemp(Done)}); }
	void Submit(const FString& Model, const TSharedRef<FJsonObject>& Input, FDone Done) override
	{ ++SubmitCount; SubmittedModel = Model; SubmittedInput = Input; Pending.Add({TEXT("submit"), MoveTemp(Done)}); }
	void SubmitPrepared(TArray<uint8>&& Utf8, FDone Done) override
	{ ++PreparedCount; PreparedBytes = MoveTemp(Utf8); Pending.Add({TEXT("submit-prepared"), MoveTemp(Done)}); }
	void Read(const FString& Id, FDone Done) override { ++ReadCount; Pending.Add({TEXT("read:") + Id, MoveTemp(Done)}); }
	void Cancel(const FString& Id, FDone Done) override { ++CancelCount; Pending.Add({TEXT("cancel:") + Id, MoveTemp(Done)}); }
	FDone Take(const FString& Kind)
	{
		for (int32 I = 0; I < Pending.Num(); ++I) if (Pending[I].Kind == Kind)
		{ auto Done = MoveTemp(Pending[I].Done); Pending.RemoveAt(I); return Done; }
		return {};
	}
	bool Complete(const FString& Kind, const FString& Json, bool bOk = true, const FString& Why = {})
	{ auto Done = Take(Kind); if (!Done) return false; Done(bOk, Json, Why); return true; }
};
}
