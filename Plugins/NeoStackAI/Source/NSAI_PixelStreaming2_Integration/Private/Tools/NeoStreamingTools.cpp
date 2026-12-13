// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Tools/NeoStreamingTools.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "NeoMultiStreamController.h"

namespace
{
	FString ToJsonString(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	FToolResult StartStopResult(bool bOk, bool bSupported, const FString& Message)
	{
		TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetBoolField(TEXT("ok"), bOk);
		Body->SetBoolField(TEXT("supported"), bSupported);
		if (!Message.IsEmpty())
		{
			Body->SetStringField(TEXT("message"), Message);
		}
		// The whole answer (including failures) rides Output as JSON so the
		// client can distinguish "unsupported" from other errors.
		FToolResult Result;
		Result.bSuccess = bOk;
		Result.Output = ToJsonString(Body);
		return Result;
	}
}

FString FNeoStreamingStartMultiTool::GetDescription() const
{
	return TEXT("Start a multiplayer PIE playtest with one Pixel Streaming streamer per "
				"client window, each dialing its own signalling URL.");
}

TSharedPtr<FJsonObject> FNeoStreamingStartMultiTool::GetInputSchema() const
{
	TSharedPtr<FJsonObject> SessionProps = MakeShared<FJsonObject>();
	TSharedPtr<FJsonObject> StreamId = MakeShared<FJsonObject>();
	StreamId->SetStringField(TEXT("type"), TEXT("string"));
	TSharedPtr<FJsonObject> Url = MakeShared<FJsonObject>();
	Url->SetStringField(TEXT("type"), TEXT("string"));
	SessionProps->SetObjectField(TEXT("stream_id"), StreamId);
	SessionProps->SetObjectField(TEXT("url"), Url);
	TSharedPtr<FJsonObject> SessionSchema = MakeShared<FJsonObject>();
	SessionSchema->SetStringField(TEXT("type"), TEXT("object"));
	SessionSchema->SetObjectField(TEXT("properties"), SessionProps);

	TSharedPtr<FJsonObject> Sessions = MakeShared<FJsonObject>();
	Sessions->SetStringField(TEXT("type"), TEXT("array"));
	Sessions->SetObjectField(TEXT("items"), SessionSchema);
	TSharedPtr<FJsonObject> NetMode = MakeShared<FJsonObject>();
	NetMode->SetStringField(TEXT("type"), TEXT("string"));

	TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
	Props->SetObjectField(TEXT("sessions"), Sessions);
	Props->SetObjectField(TEXT("net_mode"), NetMode);
	TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("type"), TEXT("object"));
	Schema->SetObjectField(TEXT("properties"), Props);
	return Schema;
}

void FNeoStreamingStartMultiTool::Execute(
	const TSharedPtr<FJsonObject>& Args, const FResultCallback& OnComplete)
{
	FNeoMultiStreamConfig Config;
	const TArray<TSharedPtr<FJsonValue>>* Sessions = nullptr;
	if (Args.IsValid() && Args->TryGetArrayField(TEXT("sessions"), Sessions))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Sessions)
		{
			const TSharedPtr<FJsonObject>* Session = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(Session))
			{
				continue;
			}
			FNeoStreamSession Parsed;
			(*Session)->TryGetStringField(TEXT("stream_id"), Parsed.StreamId);
			(*Session)->TryGetStringField(TEXT("url"), Parsed.Url);
			Config.Sessions.Add(MoveTemp(Parsed));
		}
	}
	if (Args.IsValid())
	{
		Args->TryGetStringField(TEXT("net_mode"), Config.NetMode);
	}

	if (!FNeoMultiStreamController::IsMultiStreamSupported())
	{
		OnComplete(StartStopResult(
			false, false, TEXT("Multi-stream playtests need Unreal Engine 5.8 or newer.")));
		return;
	}
	// Synchronous by design: the registry serializes tools, so this tool must
	// answer inline (the controller never re-enters the registry). ok=true
	// means the PIE session is queued and armed; the controller's CancelPIE/timeout
	// teardown guarantees a failed start disarms rather than wedges.
	FString Error;
	const bool bStarted = FNeoMultiStreamController::Get().StartMulti(MoveTemp(Config), Error);
	OnComplete(StartStopResult(bStarted, true, Error));
}

FString FNeoStreamingStopTool::GetDescription() const
{
	return TEXT("End the running multi-stream playtest (PIE stops; the editor stays open).");
}

TSharedPtr<FJsonObject> FNeoStreamingStopTool::GetInputSchema() const
{
	TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("type"), TEXT("object"));
	Schema->SetObjectField(TEXT("properties"), MakeShared<FJsonObject>());
	return Schema;
}

void FNeoStreamingStopTool::Execute(
	const TSharedPtr<FJsonObject>& /*Args*/, const FResultCallback& OnComplete)
{
	FNeoMultiStreamController::Get().StopMulti();
	OnComplete(StartStopResult(true, FNeoMultiStreamController::IsMultiStreamSupported(), FString()));
}

FString FNeoStreamingStatusTool::GetDescription() const
{
	return TEXT("Per-slot state of the multi-stream playtest: "
				"{ active, supported, sessions: [{ stream_id, pie_instance, streaming }] }.");
}

TSharedPtr<FJsonObject> FNeoStreamingStatusTool::GetInputSchema() const
{
	TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("type"), TEXT("object"));
	Schema->SetObjectField(TEXT("properties"), MakeShared<FJsonObject>());
	return Schema;
}

void FNeoStreamingStatusTool::Execute(
	const TSharedPtr<FJsonObject>& /*Args*/, const FResultCallback& OnComplete)
{
	OnComplete(FToolResult::Ok(ToJsonString(FNeoMultiStreamController::Get().Status())));
}
