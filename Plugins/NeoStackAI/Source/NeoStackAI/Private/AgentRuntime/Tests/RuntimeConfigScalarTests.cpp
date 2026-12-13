// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentService.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRuntimeConfigScalarTest, "NeoStack.Runtime.ConfigScalarTransport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNativeRuntimeConfigScalarTest::RunTest(const FString&)
{
	auto& Bridge = FRuntimeHostSessionBridge::Get();
	if (!TestFalse(TEXT("No other request fixture owns the bridge"), static_cast<bool>(Bridge.ConfigRequestOverride))) return false;
	const FString SessionId = TEXT("config-scalar-") + FGuid::NewGuid().ToString();
	Bridge.Sessions.Add(SessionId, FRuntimeHostSessionBridge::FBridgeSession());
	TSharedPtr<FJsonObject> Sent;
	int32 Requests = 0;
	Bridge.ConfigRequestOverride = [&](const TSharedPtr<FJsonObject>& Params)
	{ Sent = Params; ++Requests; return true; };
	ON_SCOPE_EXIT { Bridge.ConfigRequestOverride = {}; Bridge.Sessions.Remove(SessionId); };
	const auto Send = [&](const FString& Value)
	{
		Sent.Reset();
		const auto Reply = FAgentService::Get().SetSessionConfigOption(SessionId, TEXT("fast-mode"), Value);
		TSharedPtr<FJsonObject> Result;
		const bool Parsed = FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Reply), Result);
		return Parsed && Result && Result->GetBoolField(TEXT("accepted")) && Sent.IsValid();
	};
	for (const auto* Literal : {TEXT("true"), TEXT("false")})
	{
		if (!TestTrue(TEXT("Boolean request admitted through service and bridge"), Send(Literal))) return false;
		TestTrue(TEXT("Wire scalar stays boolean for boolean-capable ACP adapters"), Sent->HasTypedField<EJson::Boolean>(TEXT("value")));
		TestEqual(TEXT("Boolean value survives"), Sent->GetBoolField(TEXT("value")), FString(Literal) == TEXT("true"));
		TestEqual(TEXT("Exact session retained"), Sent->GetStringField(TEXT("sessionId")), SessionId);
		TestEqual(TEXT("Adapter option identity retained"), Sent->GetStringField(TEXT("configId")), FString(TEXT("fast-mode")));
	}
	for (const auto* Literal : {TEXT("true"), TEXT("false"), TEXT("on"), TEXT("off")})
	{
		if (!TestTrue(TEXT("Select request admitted"), Send(FString(TEXT("\"")) + Literal + TEXT("\"")))) return false;
		TestTrue(TEXT("Select strings are never coerced into booleans"), Sent->HasTypedField<EJson::String>(TEXT("value")));
		TestEqual(TEXT("Select value survives"), Sent->GetStringField(TEXT("value")), FString(Literal));
	}
	TestFalse(TEXT("Numeric config rejected"), Send(TEXT("1")));
	TestEqual(TEXT("Rejected scalar never reaches transport"), Requests, 6);
	Bridge.Sessions.Remove(SessionId);
	TestFalse(TEXT("Closed session rejects typed boolean"), Bridge.SetSessionConfigBoolean(SessionId, TEXT("fast-mode"), true));
	TestEqual(TEXT("Closed session never sends"), Requests, 6);
	return true;
}
#endif
