// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/ManagedAgentReadiness.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FManagedReadinessTest, "NeoStack.NativeChat.ManagedAgentReadiness.TruthfulStatus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FManagedReadinessTest::RunTest(const FString&)
{
	const auto Row = MakeShared<FJsonObject>(); Row->SetStringField(TEXT("agentId"), TEXT("codex-acp"));
	TArray<TSharedPtr<FJsonValue>> Rows{MakeShared<FJsonValueObject>(Row)};
	auto Describe = [&] { return NeoStackManagedReadiness::Describe(Rows, TEXT("codex-acp")).ToString(); };
	TestTrue(TEXT("No snapshot never claims ready"), Describe().IsEmpty());
	Row->SetBoolField(TEXT("checking"), true);
	TestTrue(TEXT("Checking is not installation success"), Describe().Contains(TEXT("Checking")));
	Row->SetBoolField(TEXT("updating"), true);
	TestTrue(TEXT("Download and validation win over check"), Describe().Contains(TEXT("Downloading and validating")));
	TestTrue(TEXT("Other agent cannot borrow snapshot"), NeoStackManagedReadiness::Describe(Rows, TEXT("claude-acp")).IsEmpty());
	Row->SetBoolField(TEXT("checking"), false); Row->SetBoolField(TEXT("updating"), false);
	Row->SetStringField(TEXT("error"), TEXT("synthetic failure"));
	TestTrue(TEXT("Missing installation gets recovery"), Describe().Contains(TEXT("setup needs attention")));
	Row->SetStringField(TEXT("installedVersion"), TEXT("1.0"));
	TestTrue(TEXT("Update failure preserves installed fallback"), Describe().Contains(TEXT("installed agent remains available")));
	Row->RemoveField(TEXT("error")); Row->SetBoolField(TEXT("restartRecommended"), true);
	TestTrue(TEXT("Existing sessions are not told their version changed"), Describe().Contains(TEXT("Existing sessions keep")));
	Row->SetBoolField(TEXT("restartRecommended"), false);
	TestTrue(TEXT("Installed snapshot never means authenticated or session ready"), Describe().IsEmpty());
	return true;
}
#endif
