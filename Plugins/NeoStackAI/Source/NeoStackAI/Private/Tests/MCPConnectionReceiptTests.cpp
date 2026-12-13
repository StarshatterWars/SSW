// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "MCPServer.h"
#include "NeoStackAIModule.h"
#include "HttpServerResponse.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPConnectionReceiptTest, "NeoStack.NativeChat.Connect.LiveMCPReceipt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPConnectionReceiptTest::RunTest(const FString&)
{
	const FString Instance = TEXT("12345678-1234-5678-1234-567812345678");
	TestFalse(TEXT("Missing immutable instance cannot yield a receipt"), FMCPServer::BuildConnectionStatusResult({}, FPaths::ProjectDir(), TEXT("1.2.3")).IsValid());
	TestFalse(TEXT("Invalid/all-zero instance cannot yield a receipt"), FMCPServer::BuildConnectionStatusResult(TEXT("00000000-0000-0000-0000-000000000000"), FPaths::ProjectDir(), TEXT("1.2.3")).IsValid());
	TestFalse(TEXT("Unknown descriptor version is unavailable, not invented"), FMCPServer::BuildConnectionStatusResult(Instance, FPaths::ProjectDir(), TEXT("unknown")).IsValid());
	TestFalse(TEXT("Missing project cannot become the executable working directory"), FMCPServer::BuildConnectionStatusResult(Instance, {}, TEXT("1.2.3")).IsValid());
	const auto Built = FMCPServer::BuildConnectionStatusResult(Instance, FPaths::ProjectDir() / TEXT("."), TEXT("1.2.3"));
	if (!TestTrue(TEXT("Owned facts build a complete typed receipt"), Built.IsValid())) return false;
	TestEqual(TEXT("Receipt contains only four nonsecret facts"), Built->Values.Num(), 4);
	TestTrue(TEXT("Path is a normalized full directory"), !FPaths::IsRelative(Built->GetStringField(TEXT("projectPath")))
		&& !Built->GetStringField(TEXT("projectPath")).EndsWith(TEXT("/.")));

	// Isolated server object: no routes/ports, providers, prompts, or registered tools.
	// Both real protocol dispatch branches read the loaded module's immutable ID.
	FMCPServer Server;
	const auto* Module = FModuleManager::GetModulePtr<FNeoStackAIModule>(TEXT("NeoStackAI"));
	if (!TestNotNull(TEXT("Actual plugin module supplies live identity"), Module)) return false;
	for (const TSharedPtr<FJsonValue>& Id : TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueString>(TEXT("status-007")), MakeShared<FJsonValueNumber>(7), MakeShared<FJsonValueNull>()})
	{
		auto Request = MakeShared<FJsonObject>(); Request->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
		Request->SetField(TEXT("id"), Id); Request->SetStringField(TEXT("method"), TEXT("neostack/status"));
		Request->SetObjectField(TEXT("params"), MakeShared<FJsonObject>());
		const auto Legacy = Server.ProcessJsonRpcRequest(Request);
		TSharedPtr<FJsonObject> Modern;
		int32 Responses = 0;
		Server.HandleModernHTTPRequest(Request, [&](TUniquePtr<FHttpServerResponse>&& Response)
		{
			++Responses;
			const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Response->Body.GetData()), Response->Body.Num());
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Converted.Length(), Converted.Get())), Modern);
		}, false);
		TestEqual(TEXT("Modern status responds exactly once"), Responses, 1);
		for (const auto& Envelope : {Legacy, Modern})
		{
			if (!TestTrue(TEXT("Real handler returned an envelope"), Envelope.IsValid())) continue;
			const auto ReplyId = Envelope->TryGetField(TEXT("id"));
			if (!TestTrue(TEXT("Original MCP ID type survives both handlers"), ReplyId.IsValid() && ReplyId->Type == Id->Type)) continue;
			if (Id->Type == EJson::String) TestEqual(TEXT("String ID bytes retained"), ReplyId->AsString(), Id->AsString());
			if (Id->Type == EJson::Number) TestEqual(TEXT("Numeric ID retained"), ReplyId->AsNumber(), Id->AsNumber());
			const TSharedPtr<FJsonObject>* ResultObject = nullptr;
			if (!TestTrue(TEXT("Live module returned a result, not an unavailable error"), Envelope->TryGetObjectField(TEXT("result"), ResultObject)
				&& ResultObject && ResultObject->IsValid())) continue;
			const auto Result = *ResultObject;
			TestEqual(TEXT("Live receipt uses the actual module instance"), Result->GetStringField(TEXT("instanceId")), Module->GetProjectDiscoveryInstanceId());
			TestEqual(TEXT("Live receipt version uses the installed descriptor"), Result->GetStringField(TEXT("pluginVersion")), FNeoStackAIModule::GetCurrentPluginVersion());
			TestTrue(TEXT("Schema version remains numeric v1"), Result->HasTypedField<EJson::Number>(TEXT("schemaVersion")) && Result->GetNumberField(TEXT("schemaVersion")) == 1);
			TestEqual(TEXT("Live endpoint exposes no auth headers or tokens"), Result->Values.Num(), 4);
		}
	}
	auto Notification = MakeShared<FJsonObject>(); Notification->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
	Notification->SetStringField(TEXT("method"), TEXT("neostack/status"));
	TestFalse(TEXT("Legacy notification receives no JSON-RPC response"), Server.ProcessJsonRpcRequest(Notification).IsValid());
	int32 NotificationResponses = 0;
	Server.HandleModernHTTPRequest(Notification, [&](TUniquePtr<FHttpServerResponse>&& Response)
	{
		++NotificationResponses;
		TestTrue(TEXT("Modern notification receives only an empty accepted HTTP response"), Response->Body.IsEmpty()
			&& Response->Code == EHttpServerResponseCodes::Accepted);
	}, false);
	TestEqual(TEXT("Notification HTTP callback completes once"), NotificationResponses, 1);
	TestEqual(TEXT("Read-only receipt did not register or execute tools"), Server.GetRegisteredTools().Num(), 0);
	return true;
}
#endif
