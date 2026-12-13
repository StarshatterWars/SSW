// Copyright 2026 Betide Studio. All Rights Reserved.

#include "MCPProtocol.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace
{
	TSharedPtr<FJsonObject> MakeModernRequest(
		const FString& Method,
		const FString& Version = UE::NeoStack::MCP::ModernProtocolVersion,
		bool bIncludeCapabilities = true)
	{
		TSharedPtr<FJsonObject> Request = MakeShared<FJsonObject>();
		Request->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
		Request->SetNumberField(TEXT("id"), 1);
		Request->SetStringField(TEXT("method"), Method);

		TSharedPtr<FJsonObject> Meta = MakeShared<FJsonObject>();
		Meta->SetStringField(UE::NeoStack::MCP::ProtocolVersionMetaKey, Version);
		if (bIncludeCapabilities)
		{
			Meta->SetObjectField(
				UE::NeoStack::MCP::ClientCapabilitiesMetaKey,
				MakeShared<FJsonObject>());
		}

		TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
		Params->SetObjectField(TEXT("_meta"), Meta);
		Request->SetObjectField(TEXT("params"), Params);
		return Request;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMCPModernEnvelopeTest,
	"NeoStack.MCP.Protocol.ModernEnvelope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMCPModernEnvelopeTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<FJsonObject> Request = MakeModernRequest(TEXT("server/discover"));
	const UE::NeoStack::MCP::FModernValidationResult Valid =
		UE::NeoStack::MCP::ValidateModernRequest(
			Request,
			UE::NeoStack::MCP::ModernProtocolVersion,
			TEXT("server/discover"),
			FString());
	TestTrue(TEXT("A fully enveloped request is classified as modern"), Valid.bIsModern);
	TestTrue(TEXT("A matching modern envelope and headers are valid"), Valid.bIsValid);

	const UE::NeoStack::MCP::FModernValidationResult MissingCapabilities =
		UE::NeoStack::MCP::ValidateModernRequest(
			MakeModernRequest(TEXT("server/discover"), UE::NeoStack::MCP::ModernProtocolVersion, false),
			UE::NeoStack::MCP::ModernProtocolVersion,
			TEXT("server/discover"),
			FString());
	TestTrue(TEXT("The modern claim is determinative even when malformed"), MissingCapabilities.bIsModern);
	TestFalse(TEXT("Client capabilities are required"), MissingCapabilities.bIsValid);
	TestEqual(TEXT("Malformed modern metadata uses invalid params"), MissingCapabilities.ErrorCode, -32602);

	const UE::NeoStack::MCP::FModernValidationResult WrongVersion =
		UE::NeoStack::MCP::ValidateModernRequest(
			MakeModernRequest(TEXT("server/discover"), TEXT("2099-01-01")),
			FString(),
			TEXT("server/discover"),
			FString());
	TestFalse(TEXT("Unsupported modern versions fail"), WrongVersion.bIsValid);
	TestEqual(TEXT("Unsupported modern versions use the corrective code"), WrongVersion.ErrorCode, -32022);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMCPModernHeadersTest,
	"NeoStack.MCP.Protocol.StandardHeaders",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMCPModernHeadersTest::RunTest(const FString& Parameters)
{
	TSharedPtr<FJsonObject> Request = MakeModernRequest(TEXT("tools/call"));
	Request->GetObjectField(TEXT("params"))->SetStringField(TEXT("name"), TEXT("execute_neostack_lua"));

	const UE::NeoStack::MCP::FModernValidationResult MissingMethod =
		UE::NeoStack::MCP::ValidateModernRequest(
			Request,
			UE::NeoStack::MCP::ModernProtocolVersion,
			FString(),
			TEXT("execute_neostack_lua"));
	TestFalse(TEXT("Mcp-Method is required"), MissingMethod.bIsValid);
	TestEqual(TEXT("Missing standard headers use the header mismatch code"), MissingMethod.ErrorCode, -32020);

	const UE::NeoStack::MCP::FModernValidationResult MissingName =
		UE::NeoStack::MCP::ValidateModernRequest(
			Request,
			UE::NeoStack::MCP::ModernProtocolVersion,
			TEXT("tools/call"),
			FString());
	TestFalse(TEXT("Mcp-Name is required for tools/call"), MissingName.bIsValid);

	const UE::NeoStack::MCP::FModernValidationResult Valid =
		UE::NeoStack::MCP::ValidateModernRequest(
			Request,
			UE::NeoStack::MCP::ModernProtocolVersion,
			TEXT("tools/call"),
			TEXT("execute_neostack_lua"));
	TestTrue(TEXT("Matching method and name headers pass"), Valid.bIsValid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMCPCompatibilityAndCapabilitiesTest,
	"NeoStack.MCP.Protocol.CompatibilityAndCapabilities",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMCPCompatibilityAndCapabilitiesTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("The previous stable revision remains supported"),
		UE::NeoStack::MCP::IsLegacyProtocolVersion(TEXT("2025-11-25")));
	TestFalse(TEXT("The modern revision is not accepted by legacy initialize"),
		UE::NeoStack::MCP::IsLegacyProtocolVersion(UE::NeoStack::MCP::ModernProtocolVersion));

	TSharedPtr<FJsonObject> Request = MakeModernRequest(TEXT("tools/call"));
	TestFalse(TEXT("Tasks are opt-in per request"), UE::NeoStack::MCP::HasTasksCapability(Request));

	TSharedPtr<FJsonObject> Extensions = MakeShared<FJsonObject>();
	Extensions->SetObjectField(UE::NeoStack::MCP::TasksExtensionId, MakeShared<FJsonObject>());
	Request->GetObjectField(TEXT("params"))
		->GetObjectField(TEXT("_meta"))
		->GetObjectField(UE::NeoStack::MCP::ClientCapabilitiesMetaKey)
		->SetObjectField(TEXT("extensions"), Extensions);
	TestTrue(TEXT("The official Tasks extension identifier enables task results"),
		UE::NeoStack::MCP::HasTasksCapability(Request));

	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	UE::NeoStack::MCP::AddModernResultFields(Result, TEXT("unreal-editor"), TEXT("test"), true, 0);
	TestEqual(TEXT("Modern complete results are typed"), Result->GetStringField(TEXT("resultType")), FString(TEXT("complete")));
	TestEqual(TEXT("Cacheable modern results carry an explicit scope"), Result->GetStringField(TEXT("cacheScope")), FString(TEXT("private")));
	TestTrue(TEXT("Server identity is attached through result metadata"),
		Result->GetObjectField(TEXT("_meta"))->HasTypedField<EJson::Object>(UE::NeoStack::MCP::ServerInfoMetaKey));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
