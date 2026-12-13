// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Tools/UEToolsetsBridgePolicy.h"
#include "Tools/UEToolsetsBridgeTool.h"

#ifndef WITH_UE_TOOLSET_REGISTRY
#define WITH_UE_TOOLSET_REGISTRY 0
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackUEToolsetsPolicyTest,
	"NeoStack.Toolsets.PolicyIsFailClosed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackUEToolsetsPolicyTest::RunTest(const FString&)
{
	const TArray<FString> Allowed = {
		TEXT("ToolsetRegistry.AgentSkillToolset.List*"),
		TEXT("Project.SafeTools.Read")
	};
	const TArray<FString> Blocked = { TEXT("*.Create*"), TEXT("*NeoStack*") };
	FString Reason;

	TestTrue(TEXT("Curated read matches"), UE::NeoStack::ToolsetsBridge::IsExecutionAllowed(
		TEXT("ToolsetRegistry.AgentSkillToolset.ListSkills"), Allowed, Blocked, &Reason));
	TestFalse(TEXT("Non-allowed mutation is denied"), UE::NeoStack::ToolsetsBridge::IsExecutionAllowed(
		TEXT("Project.SafeTools.Write"), Allowed, Blocked, &Reason));
	TestTrue(TEXT("Denial explains allow policy"), Reason.Contains(TEXT("allow list")));
	TestFalse(TEXT("Block wins over an allow wildcard"), UE::NeoStack::ToolsetsBridge::IsExecutionAllowed(
		TEXT("Project.NeoStackTools.Read"), { TEXT("*") }, Blocked, &Reason));
	TestFalse(TEXT("Empty allow list denies all"), UE::NeoStack::ToolsetsBridge::IsExecutionAllowed(
		TEXT("Project.SafeTools.Read"), {}, {}, &Reason));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackUEToolsetsStructuredJsonTest,
	"NeoStack.Toolsets.StructuredJsonAndCompatibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackUEToolsetsStructuredJsonTest::RunTest(const FString&)
{
	const TSharedPtr<FJsonValue> Object =
		UE::NeoStack::ToolsetsBridge::ParseJsonValueOrString(TEXT("{\"answer\":42}"));
	TestEqual(TEXT("JSON object stays structured"), Object->Type, EJson::Object);
	TestEqual(TEXT("Object field is retained"), Object->AsObject()->GetNumberField(TEXT("answer")), 42.0);

	const TSharedPtr<FJsonValue> Array =
		UE::NeoStack::ToolsetsBridge::ParseJsonValueOrString(TEXT("[1,2]"));
	TestEqual(TEXT("JSON array stays structured"), Array->Type, EJson::Array);
	TestEqual(TEXT("Array length is retained"), Array->AsArray().Num(), 2);

	const TSharedPtr<FJsonValue> Plain =
		UE::NeoStack::ToolsetsBridge::ParseJsonValueOrString(TEXT("legacy plain output"));
	TestEqual(TEXT("Non-JSON compatibility output becomes a string"), Plain->Type, EJson::String);

	const TSharedPtr<FJsonValue> Quoted =
		UE::NeoStack::ToolsetsBridge::ParseJsonValueOrString(TEXT("\"{\\\"answer\\\":42}\""));
	TestEqual(TEXT("Scalar JSON strings decode as strings"), Quoted->Type, EJson::String);
	TestEqual(TEXT("Decoded scalar string retains its inner JSON"), Quoted->AsString(), TEXT("{\"answer\":42}"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackUEToolsetsRecursionGuardTest,
	"NeoStack.Toolsets.SingleFlightRecursionGuard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackUEToolsetsRecursionGuardTest::RunTest(const FString&)
{
	const bool bAcquired = UE::NeoStack::ToolsetsBridge::TryAcquireExecutionGuard();
	TestTrue(TEXT("First call acquires the guard"), bAcquired);
	if (bAcquired)
	{
		TestTrue(TEXT("Guard reports active"), UE::NeoStack::ToolsetsBridge::IsExecutionGuardActive());
		TestFalse(TEXT("Nested call is rejected"), UE::NeoStack::ToolsetsBridge::TryAcquireExecutionGuard());
		UE::NeoStack::ToolsetsBridge::ReleaseExecutionGuard();
		TestFalse(TEXT("Guard releases after the UE future settles"), UE::NeoStack::ToolsetsBridge::IsExecutionGuardActive());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackUEToolsetsSchemaAndFallbackTest,
	"NeoStack.Toolsets.SchemaMetadataAndFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackUEToolsetsSchemaAndFallbackTest::RunTest(const FString&)
{
	FUEToolsetsBridgeTool Tool;
	TestFalse(TEXT("Mixed-action bridge is conservatively classified as mutating"), Tool.IsReadOnly());
	TestTrue(TEXT("Mixed-action bridge requires confirmation"), Tool.RequiresConfirmation());

	const TSharedPtr<FJsonObject> Schema = Tool.GetInputSchema();
	const TSharedPtr<FJsonObject> Action =
		Schema->GetObjectField(TEXT("properties"))->GetObjectField(TEXT("action"));
	bool bFoundSkillList = false;
	bool bFoundSkillDetails = false;
	for (const TSharedPtr<FJsonValue>& Value : Action->GetArrayField(TEXT("enum")))
	{
		bFoundSkillList |= Value->AsString() == TEXT("skill_list");
		bFoundSkillDetails |= Value->AsString() == TEXT("skill_details");
	}
	TestTrue(TEXT("Schema exposes read-only skill discovery"), bFoundSkillList);
	TestTrue(TEXT("Schema exposes read-only skill detail"), bFoundSkillDetails);

#if !WITH_UE_TOOLSET_REGISTRY
	bool bCompleted = false;
	TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("action"), TEXT("list"));
	Tool.Execute(Args, [this, &bCompleted](const FToolResult& Result)
	{
		bCompleted = true;
		TestFalse(TEXT("Fallback fails closed"), Result.bSuccess);
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Result.Output);
		TestTrue(TEXT("Fallback remains structured JSON"), FJsonSerializer::Deserialize(Reader, Root));
		TestFalse(TEXT("Fallback reports unavailable"), Root->GetBoolField(TEXT("available")));
	});
	TestTrue(TEXT("Fallback completes synchronously"), bCompleted);
#endif
	return true;
}

#if WITH_UE_TOOLSET_REGISTRY
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackUEToolsetsUE58DiscoveryTest,
	"NeoStack.Toolsets.UE58.Discovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackUEToolsetsUE58DiscoveryTest::RunTest(const FString&)
{
	FUEToolsetsBridgeTool Tool;
	TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("action"), TEXT("list"));
	bool bCompleted = false;
	Tool.Execute(Args, [this, &bCompleted](const FToolResult& Result)
	{
		bCompleted = true;
		TestTrue(TEXT("Installed UE 5.8 registry discovery succeeds"), Result.bSuccess);
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Result.Output);
		TestTrue(TEXT("Discovery output is structured"), FJsonSerializer::Deserialize(Reader, Root));
		TestTrue(TEXT("Registry reports available"), Root->GetBoolField(TEXT("available")));
	});
	TestTrue(TEXT("Read-only discovery completes inline"), bCompleted);
	return true;
}
#endif

#endif // WITH_DEV_AUTOMATION_TESTS
