// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "ACPSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// A saved effort level comes back through the adapter's own reasoning option
// id. Codex publishes "reasoning_effort" and Claude Code "effort"; the old
// fixed "thinking-effort" id matched neither, so every restart fell back to
// the adapter default even though the level had been saved.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeReasoningRestoreTest, "NeoStack.Runtime.ReasoningRestoreTargetsAdapterOption",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRuntimeReasoningRestoreTest::RunTest(const FString&)
{
	UACPSettings* Settings = UACPSettings::Get();
	if (!TestNotNull(TEXT("Settings are available"), Settings)) return false;
	FRuntimeHostSessionBridge Bridge;
	ON_SCOPE_EXIT { Bridge.Shutdown(); };
	TArray<TSharedPtr<FJsonObject>> Sent;
	Bridge.ConfigRequestOverride = [&](const TSharedPtr<FJsonObject>& Params) { Sent.Add(Params); return true; };
	const auto ConfigUpdate = [](const TCHAR* OptionId, const TCHAR* Current)
	{
		TSharedPtr<FJsonObject> Result;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(
			TEXT(R"({"update":{"sessionUpdate":"config_option_update","configOptions":[{"id":"%s","category":"thought_level","type":"select","currentValue":"%s","options":[{"value":"low"},{"value":"medium"},{"value":"high"}]}]}})"),
			OptionId, Current)), Result);
		return Result;
	};
	struct FCase { const TCHAR* Name; const TCHAR* Saved; const TCHAR* OptionId; const TCHAR* Current; bool bReplaying; bool bProviderSessionId; int32 ExpectedWrites; };
	const FCase Cases[] = {
		{TEXT("Codex option id is used verbatim"), TEXT("high"), TEXT("reasoning_effort"), TEXT("medium"), false, false, 1},
		{TEXT("Claude Code option id is used verbatim"), TEXT("high"), TEXT("effort"), TEXT("medium"), false, true, 1},
		{TEXT("A level the adapter already runs is not rewritten"), TEXT("medium"), TEXT("reasoning_effort"), TEXT("medium"), false, true, 0},
		{TEXT("A level the adapter does not offer is not sent"), TEXT("ultra"), TEXT("reasoning_effort"), TEXT("medium"), false, true, 0},
		{TEXT("Replayed pre-crash config never writes"), TEXT("high"), TEXT("reasoning_effort"), TEXT("medium"), true, true, 0},
	};
	for (const FCase& Case : Cases)
	{
		const FString Id = TEXT("owned-reasoning-") + FGuid::NewGuid().ToString();
		const FString Agent = Id;
		// Direct map entry: a unique synthetic agent key that never reaches disk.
		Settings->SelectedReasoningPerAgent.Add(Agent, Case.Saved);
		ON_SCOPE_EXIT { Settings->SelectedReasoningPerAgent.Remove(Agent); Bridge.Sessions.Remove(Id); };
		FRuntimeHostSessionBridge::FBridgeSession Session;
		Session.AgentName = Agent;
		Session.bReplaying = Case.bReplaying;
		if (Case.bProviderSessionId) Session.ProviderSessionId = TEXT("owned-provider");
		Bridge.Sessions.Add(Id, MoveTemp(Session));
		Sent.Reset();
		Bridge.HandleUpdateRecord(Id, Bridge.Sessions.FindChecked(Id), ConfigUpdate(Case.OptionId, Case.Current));
		TestEqual(FString(Case.Name) + TEXT(": adapter option id cached"), Bridge.Sessions.FindChecked(Id).ReasoningOptionId, FString(Case.OptionId));
		if (!TestEqual(FString(Case.Name) + TEXT(": write count"), Sent.Num(), Case.ExpectedWrites) || Case.ExpectedWrites == 0) continue;
		TestEqual(FString(Case.Name) + TEXT(": targets the adapter's option"), Sent[0]->GetStringField(TEXT("configId")), FString(Case.OptionId));
		TestEqual(FString(Case.Name) + TEXT(": carries the saved level"), Sent[0]->GetStringField(TEXT("value")), FString(Case.Saved));
		TestEqual(FString(Case.Name) + TEXT(": addressed to the bridge session"), Sent[0]->GetStringField(TEXT("sessionId")), Id);
	}
	// A record with two reasoning descriptors restores each through its own id,
	// in order, even though the requests run after the parse has moved on.
	{
		const FString Id = TEXT("owned-reasoning-pair-") + FGuid::NewGuid().ToString();
		Settings->SelectedReasoningPerAgent.Add(Id, TEXT("high"));
		ON_SCOPE_EXIT { Settings->SelectedReasoningPerAgent.Remove(Id); Bridge.Sessions.Remove(Id); };
		FRuntimeHostSessionBridge::FBridgeSession Session;
		Session.AgentName = Id;
		Bridge.Sessions.Add(Id, MoveTemp(Session));
		TSharedPtr<FJsonObject> Pair;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(
			TEXT(R"({"update":{"sessionUpdate":"config_option_update","configOptions":[{"id":"first","category":"thought_level","type":"select","currentValue":"low","options":[{"value":"low"},{"value":"high"}]},{"id":"second","category":"thought_level","type":"select","currentValue":"low","options":[{"value":"low"},{"value":"high"}]}]}})"))), Pair);
		Sent.Reset();
		Bridge.HandleUpdateRecord(Id, Bridge.Sessions.FindChecked(Id), Pair);
		if (TestEqual(TEXT("Two descriptors: one write each"), Sent.Num(), 2))
		{
			TestEqual(TEXT("Two descriptors: first keeps its own id"), Sent[0]->GetStringField(TEXT("configId")), FString(TEXT("first")));
			TestEqual(TEXT("Two descriptors: second keeps its own id"), Sent[1]->GetStringField(TEXT("configId")), FString(TEXT("second")));
		}
		TestEqual(TEXT("Two descriptors: cache remembers the last one"), Bridge.Sessions.FindChecked(Id).ReasoningOptionId, FString(TEXT("second")));
	}
	return true;
}
#endif
