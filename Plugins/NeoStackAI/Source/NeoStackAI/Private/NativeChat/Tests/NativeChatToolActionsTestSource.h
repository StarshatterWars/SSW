// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatToolActions.h"
#include "Widgets/SWidget.h"

namespace NeoStackNativeChat::ToolActionTest
{
inline TSharedRef<FJsonObject> Update(const FString& Call, const TCHAR* Type = TEXT("tool_call_update"), const TCHAR* Status = TEXT(""))
{
	auto Value = MakeShared<FJsonObject>(); Value->SetStringField(TEXT("sessionUpdate"), Type); Value->SetStringField(TEXT("toolCallId"), Call);
	if (*Status) Value->SetStringField(TEXT("status"), Status); return Value;
}
inline TSharedRef<FJsonObject> Terminal(const FString& Call, const FString& Id, bool Owned = true, const TCHAR* Field = TEXT("terminal_output_delta"))
{
	auto Value = Update(Call); auto Meta = MakeShared<FJsonObject>(); auto Record = MakeShared<FJsonObject>(); auto Neo = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("terminal_id"), Id); Record->SetStringField(TEXT("data"), TEXT("owned fixture output"));
	Neo->SetBoolField(TEXT("ownedTerminal"), Owned); Meta->SetObjectField(TEXT("neostack"), Neo); Meta->SetObjectField(Field, Record);
	Value->SetObjectField(TEXT("_meta"), Meta); return Value;
}
inline TSharedRef<FJsonObject> Embed(const FString& Call, const FString& Id)
{
	auto Value = Update(Call); auto Block = MakeShared<FJsonObject>(); Block->SetStringField(TEXT("type"), TEXT("terminal")); Block->SetStringField(TEXT("terminalId"), Id);
	Value->SetArrayField(TEXT("content"), {MakeShared<FJsonValueObject>(Block)}); return Value;
}
class FSource final : public INativeToolTerminalSource
{
public:
	FRuntimeToolTerminalCache Cache;
	FString Session = TEXT("owned-fixture-session");
	FGuid Lease = FGuid::NewGuid(), Message = FGuid::NewGuid();
	mutable int32 Reads = 0;
	TArray<TPair<FString, FString>> Requests;
	bool bAdmit = true;
	FRuntimeHostSessionBridge::FOnToolTerminalChanged Events;
	bool Read(const FString& Id, const FGuid& MessageId, const FString& Tool, FRuntimeToolTerminalSnapshot& Out) const override
	{
		++Reads; Out = {};
		return Id.Equals(Session, ESearchCase::CaseSensitive) && MessageId == Message && Cache.Read(MessageId, Tool, Out);
	}
	bool Stop(const FRuntimeToolTerminalSnapshot& Expected) override
	{
		const bool Result = Cache.RequestStop(Expected, [this](const FString& Id, const FString& TerminalId)
		{ if (bAdmit) Requests.Emplace(Id, TerminalId); return bAdmit; });
		Events.Broadcast(Session); return Result;
	}
	FRuntimeHostSessionBridge::FOnToolTerminalChanged& Changed() override { return Events; }
	void Apply(const TSharedRef<FJsonObject>& Value) { if (Cache.Apply(Session, Lease, Message, Value)) Events.Broadcast(Session); }
	void Start(const FString& Call = TEXT("call-a"), const FString& TerminalId = TEXT("terminal-a"))
	{ Apply(Update(Call, TEXT("tool_call"), TEXT("in_progress"))); Apply(Terminal(Call, TerminalId)); }
	void Retire() { Cache.Reset(); Events.Broadcast(Session); }
};
inline TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Widget, FName Tag)
{
	if (Widget->GetTag() == Tag) return Widget;
	const auto Children = Widget->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I) if (auto Found = Find(Children->GetChildAt(I), Tag)) return Found;
	return {};
}
}
#endif
