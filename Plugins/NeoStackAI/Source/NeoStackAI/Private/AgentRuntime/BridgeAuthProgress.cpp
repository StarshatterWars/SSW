// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/BridgeAuthProgress.h"
#include "Dom/JsonObject.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"

namespace NeoStackBridgeAuth
{
namespace
{
	constexpr int32 MaxTailLines = 40;
	constexpr int32 MaxLineCharacters = 300;
	constexpr int32 MaxUrlCharacters = 4096;
	constexpr int32 MaxReasonCharacters = 400;

	bool IsSafeUrl(const FString& Url)
	{
		if (!Url.StartsWith(TEXT("https://"), ESearchCase::CaseSensitive) || Url.Len() <= 8 || Url.Len() > MaxUrlCharacters) return false;
		for (const TCHAR Character : Url) if (FChar::IsWhitespace(Character) || Character < 0x20 || Character == 0x7f) return false;
		return true;
	}
}

TSharedPtr<FJsonObject> CloneForResend(const TSharedPtr<FJsonObject>& Params)
{
	if (!Params) return nullptr;
	const auto Copy = MakeShared<FJsonObject>(*Params);
	const FString CommandId = FString::Printf(TEXT("prompt-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
	Copy->SetStringField(TEXT("commandId"), CommandId);
	const TSharedPtr<FJsonObject>* Presentation = nullptr;
	if (Params->TryGetObjectField(TEXT("presentation"), Presentation) && Presentation && Presentation->IsValid())
	{
		const auto Fresh = MakeShared<FJsonObject>(**Presentation);
		Fresh->SetStringField(TEXT("commandId"), CommandId);
		Fresh->SetStringField(TEXT("messageId"), FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens));
		Fresh->SetStringField(TEXT("timestamp"), FDateTime::UtcNow().ToIso8601());
		Copy->SetObjectField(TEXT("presentation"), Fresh);
	}
	return Copy;
}

FRuntimeHostSessionBridge::FAuthProgress ParseProgress(const FJsonObject& Payload)
{
	FRuntimeHostSessionBridge::FAuthProgress Progress;
	Payload.TryGetStringField(TEXT("methodId"), Progress.MethodId);
	Progress.MethodId.LeftInline(256);
	FString Url;
	if (Payload.TryGetStringField(TEXT("url"), Url) && IsSafeUrl(Url)) Progress.Url = Url;
	Payload.TryGetBoolField(TEXT("awaitingInput"), Progress.bAwaitingInput);
	const TArray<TSharedPtr<FJsonValue>>* Tail = nullptr;
	if (Payload.TryGetArrayField(TEXT("tail"), Tail) && Tail)
	{
		const int32 First = FMath::Max(0, Tail->Num() - MaxTailLines);
		for (int32 Index = First; Index < Tail->Num(); ++Index)
		{
			FString Line;
			if (!(*Tail)[Index] || !(*Tail)[Index]->TryGetString(Line)) continue;
			Line.ReplaceCharInline(TEXT('\t'), TEXT(' '));
			Line = Line.Left(MaxLineCharacters);
			Progress.Tail.Add(MoveTemp(Line));
		}
	}
	return Progress;
}

FString FailureReason(const FString& Message)
{
	FString Reason = Message;
	const int32 Log = Reason.Find(TEXT("adapter stderr"));
	if (Log != INDEX_NONE) Reason.LeftInline(Log);
	Reason.TrimStartAndEndInline();
	if (Reason.Len() > MaxReasonCharacters) Reason = Reason.Left(MaxReasonCharacters - 1) + TEXT("...");
	return Reason;
}
}
