// Copyright 2025-2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraphSchema_K2.h"
#include "GameFramework/SaveGame.h"
#include "Lua/LuaPinHelper.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLuaAutoConnectPinSelectionTest,
	"NeoStackAI.Blueprint.AutoConnectPinSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLuaAutoConnectPinSelectionTest::RunTest(const FString& Parameters)
{
	const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
	TestNotNull(TEXT("K2 schema exists"), Schema);
	if (!Schema)
	{
		return false;
	}

	UEdGraph* Graph = NewObject<UEdGraph>();
	Graph->Schema = UEdGraphSchema_K2::StaticClass();
	UEdGraphNode* SourceNode = NewObject<UEdGraphNode>(Graph);
	UEdGraphNode* SetterNode = NewObject<UEdGraphNode>(Graph);
	Graph->AddNode(SourceNode, false, false);
	Graph->AddNode(SetterNode, false, false);
	UEdGraphPin* SaveObject = SourceNode->CreatePin(
		EGPD_Output, UEdGraphSchema_K2::PC_Object, USaveGame::StaticClass(), TEXT("ReturnValue"));
	UEdGraphPin* StringValue = SetterNode->CreatePin(
		EGPD_Input, UEdGraphSchema_K2::PC_String, TEXT("PlayerName"));
	UEdGraphPin* Target = SetterNode->CreatePin(
		EGPD_Input, UEdGraphSchema_K2::PC_Object, USaveGame::StaticClass(), UEdGraphSchema_K2::PN_Self);
	TestTrue(
		TEXT("Object self target outranks an earlier broad string candidate"),
		NeoLuaPin::GetAutoConnectCandidateScore(Schema, SaveObject, Target, CONNECT_RESPONSE_MAKE)
			> NeoLuaPin::GetAutoConnectCandidateScore(Schema, SaveObject, StringValue, CONNECT_RESPONSE_MAKE));

	// Once Unreal's specialized AutowireNewNode hook has made the intended
	// object->self link, the fallback must preserve that exact connection.
	SaveObject->MakeLinkTo(Target);
	TestEqual(
		TEXT("Existing engine spawn-hook link is preserved"),
		NeoLuaPin::FindBestAutoConnectPin(Schema, SaveObject, SetterNode),
		Target);
	TestFalse(TEXT("String value pin remains unconnected"), StringValue->HasAnyConnections());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
