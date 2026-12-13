// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "ACPAgentManager.h"
#include "ACPSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeParserReentryTest, "NeoStack.Runtime.ParserReentry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRuntimeParserReentryTest::RunTest(const FString&)
{
	FRuntimeHostSessionBridge Bridge;
	const FString Id = TEXT("owned-parser-") + FGuid::NewGuid().ToString();
	const FString Agent = Id;
	auto& Events = FACPAgentManager::Get();
	const auto Install = [&]() -> FRuntimeHostSessionBridge::FBridgeSession&
	{
		FRuntimeHostSessionBridge::FBridgeSession Value;
		Value.AgentName = Agent;
		Value.ProviderSessionId = TEXT("owned-provider");
		Value.ReplayGeneration = 7;
		Bridge.Sessions.Add(Id, MoveTemp(Value));
		return Bridge.Sessions.FindChecked(Id);
	};
	ON_SCOPE_EXIT { Bridge.Shutdown(); };
	const auto Json = [](const TCHAR* Text)
	{
		TSharedPtr<FJsonObject> Result;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text)), Result);
		return Result;
	};
	const auto Config = Json(TEXT(R"({"update":{"sessionUpdate":"config_option_update","configOptions":[{"id":"model","category":"model","currentValue":"m","options":[{"value":"m","name":"Model"}]},{"id":"mode","category":"mode","currentValue":"a","options":[{"value":"a","name":"Mode"}]}]}})"));
	int32 Models = 0, Modes = 0, Configs = 0;
	bool bReplaceOnModel = true;
	bool bNestedOnModel = false;
	const auto ModelHandle = Events.OnAgentModelsAvailable.AddLambda(
		[&](const FString& SessionId, const FString&, const FACPSessionModelState&)
		{
			if (SessionId != Id) return;
			++Models;
			TestEqual(TEXT("All cache parsing finishes before first listener"), Bridge.Sessions.FindChecked(Id).ModeState.CurrentModeId, FString(TEXT("a")));
			if (bReplaceOnModel) { Bridge.Sessions.Remove(Id); Install(); }
			else if (bNestedOnModel)
			{
				bNestedOnModel = false;
				Bridge.HandleUpdateRecord(Id, Bridge.Sessions.FindChecked(Id), Config);
			}
		});
	const auto ModeHandle = Events.OnAgentModesAvailable.AddLambda(
		[&](const FString& SessionId, const FString&, const FACPSessionModeState&) { if (SessionId == Id) ++Modes; });
	const auto ConfigHandle = Events.OnAgentConfigOptionsAvailable.AddLambda(
		[&](const FString& SessionId, const FString&, const TArray<TSharedPtr<FJsonValue>>&) { if (SessionId == Id) ++Configs; });
	ON_SCOPE_EXIT
	{
		Events.OnAgentModelsAvailable.Remove(ModelHandle);
		Events.OnAgentModesAvailable.Remove(ModeHandle);
		Events.OnAgentConfigOptionsAvailable.Remove(ConfigHandle);
	};
	Install();
	Bridge.HandleUpdateRecord(Id, Bridge.Sessions.FindChecked(Id), Config);
	TestEqual(TEXT("One original models event"), Models, 1);
	TestEqual(TEXT("No stale modes event"), Modes, 0);
	TestEqual(TEXT("No stale config event"), Configs, 0);
	TestTrue(TEXT("Replacement caches stay empty"), Bridge.Sessions.FindChecked(Id).ConfigOptions.IsEmpty());

	// The state-frame caller must also reacquire its pointer after parsing.
	Install();
	auto Frame = Json(TEXT(R"({"runtimeState":"ready","turnState":"idle"})"));
	Frame->SetArrayField(TEXT("configOptions"), Config->GetObjectField(TEXT("update"))->GetArrayField(TEXT("configOptions")));
	Bridge.HandleSessionState(Id, Frame);
	TestFalse(TEXT("Old state frame cannot mark replacement ready"), Bridge.Sessions.FindChecked(Id).bRuntimeReady);

	bReplaceOnModel = false;
	Install();
	Models = Modes = Configs = 0;
	Bridge.HandleUpdateRecord(Id, Bridge.Sessions.FindChecked(Id), Config);
	TestEqual(TEXT("Models delivered normally"), Models, 1);
	TestEqual(TEXT("Modes delivered normally"), Modes, 1);
	TestEqual(TEXT("Config delivered normally"), Configs, 1);

	Install();
	Models = Modes = Configs = 0;
	bNestedOnModel = true;
	Bridge.HandleUpdateRecord(Id, Bridge.Sessions.FindChecked(Id), Config);
	TestEqual(TEXT("Nested same-owner models update delivered"), Models, 2);
	TestEqual(TEXT("Only newest same-owner modes delivered"), Modes, 1);
	TestEqual(TEXT("Only newest same-owner config delivered"), Configs, 1);

	// No disk write: unique synthetic agent key exists only for this scope.
	UACPSettings* Settings = UACPSettings::Get();
	Settings->SelectedReasoningPerAgent.Add(Agent, TEXT("high"));
	ON_SCOPE_EXIT { Settings->SelectedReasoningPerAgent.Remove(Agent); };
	int32 Reasoning = 0;
	Bridge.ReasoningWritebackForTest = [&](const FString& Value)
	{
		++Reasoning;
		TestEqual(TEXT("Saved reasoning is preserved"), Value, FString(TEXT("high")));
		Bridge.Sessions.Remove(Id);
		Install();
	};
	Install();
	Configs = 0;
	const auto ThoughtConfig = Json(TEXT(R"({"update":{"sessionUpdate":"config_option_update","configOptions":[{"id":"reasoning","category":"thought_level","currentValue":"low","options":[{"value":"high"}]},{"id":"later","category":"thought_level","currentValue":"low","options":[{"value":"high"}]}]}})"));
	Bridge.HandleUpdateRecord(Id, Bridge.Sessions.FindChecked(Id), ThoughtConfig);
	TestEqual(TEXT("Close during reasoning prevents subsequent writeback"), Reasoning, 1);
	TestEqual(TEXT("Close during reasoning prevents config notification"), Configs, 0);
	Bridge.ReasoningWritebackForTest = nullptr;

	int32 Started = 0, Content = 0, Plans = 0;
	bool bCloseOnPlan = false;
	const auto MessageHandle = Events.OnAgentMessage.AddLambda(
		[&](const FString& SessionId, const FString&, const FACPSessionUpdate& Update)
		{
			if (SessionId != Id) return;
			if (Update.UpdateType == EACPUpdateType::HistoryReplayStarted)
			{
				++Started;
				Bridge.Sessions.Remove(Id); Install();
			}
			else if (Update.UpdateType == EACPUpdateType::AgentMessageChunk || Update.UpdateType == EACPUpdateType::UserMessageChunk) ++Content;
			else if (bCloseOnPlan && Update.UpdateType == EACPUpdateType::Plan)
			{
				Bridge.Sessions.Remove(Id); Install();
			}
		});
	const auto PlanHandle = Events.OnAgentPlanUpdate.AddLambda(
		[&](const FString& SessionId, const FString&, const FACPPlan&) { if (SessionId == Id) ++Plans; });
	ON_SCOPE_EXIT { Events.OnAgentMessage.Remove(MessageHandle); Events.OnAgentPlanUpdate.Remove(PlanHandle); };
	Install().bReplaying = true;
	Bridge.HandleUpdateRecord(Id, Bridge.Sessions.FindChecked(Id), Json(TEXT(R"({"update":{"sessionUpdate":"agent_message_chunk","content":{"type":"text","text":"owned"}}})")));
	TestEqual(TEXT("Replay started once"), Started, 1);
	TestEqual(TEXT("No content crosses replacement boundary"), Content, 0);
	Install().bReplaying = true;
	Bridge.ApplyReplayRecord(Id, Bridge.Sessions.FindChecked(Id), Json(TEXT(R"({"kind":"prompt","payload":{"content":[{"type":"text","text":"owned prompt"}]}})")));
	TestEqual(TEXT("Prompt replay also uses guarded start"), Started, 2);
	TestEqual(TEXT("Prompt content cannot cross replacement boundary"), Content, 0);
	bCloseOnPlan = true;
	Install();
	Bridge.HandleUpdateRecord(Id, Bridge.Sessions.FindChecked(Id), Json(TEXT(R"({"update":{"sessionUpdate":"plan","entries":[{"content":"owned task","priority":"medium","status":"pending"}]}})")));
	TestEqual(TEXT("No stale dedicated plan event"), Plans, 0);

	Install();
	TArray<TSharedPtr<FJsonValue>> Options;
	for (int32 Index = 0; Index < 129; ++Index) Options.Add(MakeShared<FJsonValueObject>(MakeShared<FJsonObject>()));
	auto Oversize = Json(TEXT(R"({"update":{"sessionUpdate":"config_option_update"}})"));
	Oversize->GetObjectField(TEXT("update"))->SetArrayField(TEXT("configOptions"), Options);
	Configs = 0;
	Bridge.HandleUpdateRecord(Id, Bridge.Sessions.FindChecked(Id), Oversize);
	TestTrue(TEXT("Overcapacity explicitly fails admission"), Bridge.Sessions.FindChecked(Id).bReplayFailed);
	TestTrue(TEXT("Overcapacity does not mutate config cache"), Bridge.Sessions.FindChecked(Id).ConfigOptions.IsEmpty());
	TestEqual(TEXT("No partial config emission"), Configs, 0);
	Install();
	Options.Pop();
	Oversize->GetObjectField(TEXT("update"))->SetArrayField(TEXT("configOptions"), Options);
	Bridge.HandleUpdateRecord(Id, Bridge.Sessions.FindChecked(Id), Oversize);
	TestEqual(TEXT("Exact capacity remains accepted"), Bridge.Sessions.FindChecked(Id).ConfigOptions.Num(), 128);

	// Exercise the real live meta branch, not replay or a synthesized delegate.
	// Agent == Id in this fixture: both input identity references can therefore
	// originate in the exact session that a message listener is about to remove.
	{
		auto& OmittedSession = Install();
		const FString* BorrowedIdentity = &OmittedSession.AgentName;
		int32 OmittedMessages = 0;
		const auto OmittedHandle = Events.OnAgentMessage.AddLambda(
			[&](const FString& EventId, const FString& EventAgent, const FACPSessionUpdate& Update)
			{
				if (EventId != Id || Update.SystemStatus != TEXT("record_omitted")) return;
				++OmittedMessages;
				TestTrue(TEXT("Live omitted record is an explicit system message"), Update.bIsSystemStatus && Update.UpdateType == EACPUpdateType::AgentMessageChunk);
				TestEqual(TEXT("Omitted record does not claim recoverable image bytes"), Update.TextChunk,
					FString(TEXT("[One recorded message is too large to display. Its omitted content is unavailable here.]")));
				const bool IndependentArguments = &EventId != BorrowedIdentity && &EventAgent != BorrowedIdentity;
				// Fail before destructive reentry on an old borrowed-argument build,
				// rather than deliberately exposing unrelated subscribers to a UAF.
				if (!TestTrue(TEXT("Omitted multicast owns both identities independently of the session"), IndependentArguments)) return;
				TestEqual(TEXT("Listener removes its exact local bridge session"), Bridge.Sessions.Remove(Id), 1);
				TestEqual(TEXT("Session identity survives listener removal"), EventId, Id);
				TestEqual(TEXT("Agent identity survives listener removal"), EventAgent, Agent);
			});
		ON_SCOPE_EXIT { Events.OnAgentMessage.Remove(OmittedHandle); };
		const auto Omitted = Json(TEXT(R"({"kind":"meta","payload":{"type":"neostackRecordOmitted"}})"));
		Bridge.HandleSessionEvent(*BorrowedIdentity, Omitted);
		TestEqual(TEXT("Live omitted branch broadcasts exactly once"), OmittedMessages, 1);
		TestFalse(TEXT("Listener removal remains effective after live branch returns"), Bridge.Sessions.Contains(Id));
		Bridge.HandleSessionEvent(Id, Omitted);
		TestEqual(TEXT("Retired session does not receive another omitted message"), OmittedMessages, 1);
	}
	return true;
}
#endif
