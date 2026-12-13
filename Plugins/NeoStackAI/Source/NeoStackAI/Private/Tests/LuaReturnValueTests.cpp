// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Lua/NeoLuaState.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Tools/ExecuteNeoStackLuaTool.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackLuaReturnValueTest,
	"NeoStackAI.Lua.ReturnValueSerialization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackLuaReturnValueTest::RunTest(const FString& Parameters)
{
	const FScriptResult StringResult =
		FNeoLuaState::ExecuteSyncBlocking(TEXT("return 'runner-ready'"));
	TestTrue(TEXT("string return succeeds"), StringResult.bSuccess);
	TestTrue(TEXT("string return is present"), StringResult.bHasReturnValue);
	TestEqual(TEXT("string return remains unquoted"), StringResult.ReturnValue, FString(TEXT("runner-ready")));

	const FScriptResult EmptyStringResult =
		FNeoLuaState::ExecuteSyncBlocking(TEXT("return ''"));
	TestTrue(TEXT("empty string return is present"), EmptyStringResult.bHasReturnValue);
	TestEqual(TEXT("empty string return remains empty"), EmptyStringResult.ReturnValue, FString());

	const FScriptResult BooleanResult =
		FNeoLuaState::ExecuteSyncBlocking(TEXT("return true"));
	TestTrue(TEXT("boolean return succeeds"), BooleanResult.bSuccess);
	TestTrue(TEXT("boolean return is present"), BooleanResult.bHasReturnValue);
	TestEqual(TEXT("boolean return is surfaced"), BooleanResult.ReturnValue, FString(TEXT("true")));

	const FScriptResult NilResult =
		FNeoLuaState::ExecuteSyncBlocking(TEXT("return nil"));
	TestTrue(TEXT("nil return is present"), NilResult.bHasReturnValue);
	TestEqual(TEXT("nil return is explicit"), NilResult.ReturnValue, FString(TEXT("nil")));

	const FScriptResult NoReturnResult =
		FNeoLuaState::ExecuteSyncBlocking(TEXT("local x = 1"));
	TestFalse(TEXT("no return remains distinguishable"), NoReturnResult.bHasReturnValue);

	const FScriptResult TableResult = FNeoLuaState::ExecuteSyncBlocking(TEXT(R"LUA(
local result = {
    state = { lane = 1, moving = true },
    frames = { 101, 202 },
    status = "ok",
}
return result
)LUA"));
	TestTrue(TEXT("table return succeeds"), TableResult.bSuccess);
	TestTrue(TEXT("table return is present"), TableResult.bHasReturnValue);
	TestFalse(TEXT("table return is not empty"), TableResult.ReturnValue.IsEmpty());
	TestFalse(TEXT("table return does not expose a Lua address"),
		TableResult.ReturnValue.Contains(TEXT("table: 0x")));
	TestEqual(
		TEXT("table return uses canonical lexical key order"),
		TableResult.ReturnValue,
		FString(TEXT("{\"frames\":[101,202],\"state\":{\"lane\":1,\"moving\":true},\"status\":\"ok\"}")));

	TSharedPtr<FJsonValue> Parsed;
	const TSharedRef<TJsonReader<>> Reader =
		TJsonReaderFactory<>::Create(TableResult.ReturnValue);
	TestTrue(TEXT("table return is valid JSON"),
		FJsonSerializer::Deserialize(Reader, Parsed) && Parsed.IsValid());
	if (Parsed.IsValid() && Parsed->Type == EJson::Object)
	{
		const TSharedPtr<FJsonObject> Root = Parsed->AsObject();
		TestEqual(TEXT("string field survives"), Root->GetStringField(TEXT("status")), FString(TEXT("ok")));
		TestEqual(TEXT("nested numeric field survives"),
			Root->GetObjectField(TEXT("state"))->GetIntegerField(TEXT("lane")), 1);
		TestTrue(TEXT("nested boolean field survives"),
			Root->GetObjectField(TEXT("state"))->GetBoolField(TEXT("moving")));
		TestEqual(TEXT("array field survives"),
			Root->GetArrayField(TEXT("frames")).Num(), 2);
	}
	else
	{
		AddError(TEXT("table return root should be a JSON object"));
	}

	const FScriptResult ReverseOrderResult =
		FNeoLuaState::ExecuteSyncBlocking(TEXT("local t={}; t.status='ok'; t.frames={101,202}; "
			"t.state={moving=true,lane=1}; return t"));
	TestEqual(TEXT("opposite insertion order is identical"),
		ReverseOrderResult.ReturnValue, TableResult.ReturnValue);

	const FScriptResult EmptyTableResult =
		FNeoLuaState::ExecuteSyncBlocking(TEXT("return {}"));
	TestEqual(TEXT("empty table is an object"), EmptyTableResult.ReturnValue, FString(TEXT("{}")));

	const FScriptResult LargeIntegerResult =
		FNeoLuaState::ExecuteSyncBlocking(TEXT("return {value=9007199254740993}"));
	TestEqual(TEXT("large integers do not pass through double"),
		LargeIntegerResult.ReturnValue,
		FString(TEXT("{\"value\":9007199254740993}")));

	const FScriptResult NonFiniteResult =
		FNeoLuaState::ExecuteSyncBlocking(TEXT("return {value=1/0}"));
	TestEqual(TEXT("non-finite numbers produce a stable diagnostic"),
		NonFiniteResult.ReturnValue,
		FString(TEXT("<return serialization error: non-finite number>")));

	const FScriptResult EntryBudgetResult = FNeoLuaState::ExecuteSyncBlocking(TEXT(R"LUA(
local result = {}
for i = 1, 10001 do result[i] = i end
return result
)LUA"));
	TestEqual(TEXT("oversized tables stop at the traversal budget"),
		EntryBudgetResult.ReturnValue,
		FString(TEXT("<return serialization error: table entry count exceeds 10000>")));

	const FScriptResult OutputBudgetResult =
		FNeoLuaState::ExecuteSyncBlocking(TEXT("return {value=string.rep('x', 1024 * 1024)}"));
	TestEqual(TEXT("oversized output stops before JSON allocation"),
		OutputBudgetResult.ReturnValue,
		FString(TEXT("<return serialization error: output exceeds 1 MiB budget>")));

	const FScriptResult CycleResult =
		FNeoLuaState::ExecuteSyncBlocking(TEXT("local t={}; t.self=t; return t"));
	TestEqual(TEXT("cycle is a stable diagnostic"),
		CycleResult.ReturnValue,
		FString(TEXT("<return serialization error: cyclic table>")));

	const FScriptResult MultipleResult =
		FNeoLuaState::ExecuteSyncBlocking(TEXT("return 'first', {last=true}"));
	TestEqual(TEXT("multiple returns preserve the last-value contract"),
		MultipleResult.ReturnValue, FString(TEXT("{\"last\":true}")));

	const TSharedPtr<FExecuteNeoStackLuaTool> Tool = MakeShared<FExecuteNeoStackLuaTool>();
	const TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("script"), TEXT("return {b=2,a=1}"));
	bool bToolCompleted = false;
	FToolResult ToolResult;
	Tool->Execute(Args, [&bToolCompleted, &ToolResult](const FToolResult& Result)
	{
		bToolCompleted = true;
		ToolResult = Result;
	});
	TestTrue(TEXT("tool completes inline for a non-yielding script"), bToolCompleted);
	TestTrue(TEXT("tool table return succeeds"), ToolResult.bSuccess);
	TestEqual(TEXT("tool output includes canonical structured return"),
		ToolResult.Output, FString(TEXT("[return] {\"a\":1,\"b\":2}\n")));

	const TSharedPtr<FJsonObject> EmptyArgs = MakeShared<FJsonObject>();
	EmptyArgs->SetStringField(TEXT("script"), TEXT("return ''"));
	FToolResult EmptyToolResult;
	Tool->Execute(EmptyArgs, [&EmptyToolResult](const FToolResult& Result)
	{
		EmptyToolResult = Result;
	});
	TestEqual(TEXT("tool preserves an explicitly returned empty string"),
		EmptyToolResult.Output, FString(TEXT("[return] \n")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
