// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// Locks the wire-record parsing that feeds elicitation forms and the goal
// badge. A silent parse miss here means a hung turn (elicitation) or a badge
// stuck on a stale goal, so the malformed shapes matter as much as the happy
// path.

namespace RuntimeHostRecordParseTestsPrivate
{
TSharedRef<FJsonObject> ParseJson(const FString& Json)
{
	TSharedPtr<FJsonObject> Object;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	FJsonSerializer::Deserialize(Reader, Object);
	check(Object.IsValid());
	return Object.ToSharedRef();
}
} // namespace RuntimeHostRecordParseTestsPrivate

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackRuntimeElicitationRecordParseTest,
	"NeoStack.Runtime.Records.ElicitationRequest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackRuntimeElicitationRecordParseTest::RunTest(const FString& Parameters)
{
	using namespace RuntimeHostRecordParseTestsPrivate;
	FString ElicitationId;
	TSharedPtr<FJsonObject> Request;

	// The exact shape the runtime driver journals.
	const TSharedRef<FJsonObject> Valid = ParseJson(TEXT(
		R"({"type":"elicitationRequest","elicitationId":"e-1",)"
		R"("request":{"message":"Pick one","requestedSchema":{"properties":{"choice":{"type":"string"}}}}})"));
	TestTrue(TEXT("valid record parses"),
		FRuntimeHostSessionBridge::ParseElicitationRequestRecord(Valid, ElicitationId, Request));
	TestEqual(TEXT("id extracted"), ElicitationId, TEXT("e-1"));
	TestTrue(TEXT("raw request passed through"), Request.IsValid());
	TestEqual(TEXT("request keeps its message"),
		Request->GetStringField(TEXT("message")), TEXT("Pick one"));

	// Malformed shapes must be rejected, not broadcast with nulls.
	TestFalse(TEXT("missing id rejected"),
		FRuntimeHostSessionBridge::ParseElicitationRequestRecord(
			ParseJson(TEXT(R"({"type":"elicitationRequest","request":{"message":"x"}})")),
			ElicitationId, Request));
	TestFalse(TEXT("missing request rejected"),
		FRuntimeHostSessionBridge::ParseElicitationRequestRecord(
			ParseJson(TEXT(R"({"type":"elicitationRequest","elicitationId":"e-2"})")),
			ElicitationId, Request));
	TestFalse(TEXT("non-object request rejected"),
		FRuntimeHostSessionBridge::ParseElicitationRequestRecord(
			ParseJson(TEXT(R"({"elicitationId":"e-3","request":"not-an-object"})")),
			ElicitationId, Request));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackRuntimeGoalRecordParseTest,
	"NeoStack.Runtime.Records.Goal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackRuntimeGoalRecordParseTest::RunTest(const FString& Parameters)
{
	using namespace RuntimeHostRecordParseTestsPrivate;
	TSharedPtr<FJsonObject> Goal;

	// codex channel: _meta.codex.goal on a raw session update.
	const TSharedRef<FJsonObject> CodexSet = ParseJson(TEXT(
		R"({"sessionUpdate":"session_info_update","_meta":{"codex":{"goal":)"
		R"({"objective":"Ship it","status":"active","timeUsedSeconds":91,"createdAt":1753387200,)"
		R"("controlMethod":"_codex/session/goal_control"}}}})"));
	TestTrue(TEXT("codex goal field detected"),
		FRuntimeHostSessionBridge::ExtractCodexGoal(CodexSet, Goal));
	TestTrue(TEXT("codex goal object extracted"), Goal.IsValid());
	TestEqual(TEXT("objective survives"), Goal->GetStringField(TEXT("objective")), TEXT("Ship it"));
	// createdAt is a JSON number on the wire; consumers depend on it staying
	// numeric.
	double CreatedAt = 0.0;
	TestTrue(TEXT("createdAt stays numeric"), Goal->TryGetNumberField(TEXT("createdAt"), CreatedAt));

	// null clears: field present, object absent.
	TestTrue(TEXT("codex goal:null still detected (clear signal)"),
		FRuntimeHostSessionBridge::ExtractCodexGoal(
			ParseJson(TEXT(R"({"_meta":{"codex":{"goal":null}}})")), Goal));
	TestFalse(TEXT("cleared goal has no object"), Goal.IsValid());

	// Absent / other-provider meta must NOT read as a goal change.
	TestFalse(TEXT("no _meta ignored"),
		FRuntimeHostSessionBridge::ExtractCodexGoal(
			ParseJson(TEXT(R"({"sessionUpdate":"agent_message_chunk"})")), Goal));
	TestFalse(TEXT("claude meta ignored on the codex channel"),
		FRuntimeHostSessionBridge::ExtractCodexGoal(
			ParseJson(TEXT(R"({"_meta":{"claudeCode":{"goal":{"objective":"x"}}}})")), Goal));

	// claude channel: the claudeGoalRawUpdate meta record.
	const TSharedPtr<FJsonObject> ClaudeGoal = FRuntimeHostSessionBridge::ParseClaudeGoalRecord(
		ParseJson(TEXT(R"({"type":"claudeGoalRawUpdate","goal":{"objective":"Refactor","status":"active"}})")));
	TestTrue(TEXT("claude goal extracted"), ClaudeGoal.IsValid());
	TestEqual(TEXT("claude objective survives"),
		ClaudeGoal->GetStringField(TEXT("objective")), TEXT("Refactor"));
	TestFalse(TEXT("claude goal:null clears"),
		FRuntimeHostSessionBridge::ParseClaudeGoalRecord(
			ParseJson(TEXT(R"({"type":"claudeGoalRawUpdate","goal":null})"))).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackRuntimeChatTargetResolutionTest,
	"NeoStack.Runtime.Records.ChatTargetResolution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackRuntimeChatTargetResolutionTest::RunTest(const FString& Parameters)
{
	// Shared by the UI and relay config RPCs: an explicit live session
	// wins; a named-but-dead session must NEVER redirect to a sibling chat
	// (that would write another chat's model/mode); only an unspecified
	// session uses the agent fallback.
	TestEqual(TEXT("explicit live session wins"),
		FRuntimeHostSessionBridge::ResolveChatTarget(TEXT("s-1"), true, TEXT("s-other")),
		TEXT("s-1"));
	TestEqual(TEXT("dead session resolves empty, not the sibling"),
		FRuntimeHostSessionBridge::ResolveChatTarget(TEXT("s-1"), false, TEXT("s-other")),
		FString());
	TestEqual(TEXT("no session uses the agent fallback"),
		FRuntimeHostSessionBridge::ResolveChatTarget(FString(), false, TEXT("s-other")),
		TEXT("s-other"));
	TestEqual(TEXT("no session and no fallback resolves empty"),
		FRuntimeHostSessionBridge::ResolveChatTarget(FString(), false, FString()),
		FString());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
