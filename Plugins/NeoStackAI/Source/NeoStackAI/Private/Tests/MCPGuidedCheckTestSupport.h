// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "MCPGuidedCheck.h"
#include "MCPToolUseObservation.h"
#include "Tools/NeoStackToolBase.h"
#include "Dom/JsonObject.h"
namespace NeoStackGuidedCheck
{
class FGuidedStateTestAccess
{
public:
	static void Start(const TSharedRef<FService>& Service, const FConnection& Authority, TFunction<bool(const FConnection&)> Current)
	{ Service->Start(Authority.ServerGeneration, Authority.EditorInstanceId, Authority.CanonicalProject, Authority.PluginVersion, MoveTemp(Current)); }
	static bool Reserve(const TSharedRef<FService>& Service, const FGuid& Request, const TSharedPtr<FJsonObject>& Args, const FMCPToolUseContext& Context, FString& Error)
	{ return Service->Reserve(Request, Args, Context, Error); }
	static TSharedPtr<const FProof> Complete(const TSharedRef<FService>& Service, const FGuid& Request, const FToolResult& Result)
	{ return Service->Complete(Request, Result); }
	static void Fail(const TSharedRef<FService>& Service, const FGuid& Request, const FString& Message)
	{ Service->Fail(Request, Message); }
	static void ExpireAt(const TSharedRef<FService>& Service, double Time) { Service->ExpireAt(Time); }
	static TSharedRef<FJsonObject> Arguments(const FGuid& Challenge, EOperation Operation = EOperation::VerifyConnection)
	{
		auto Args = MakeShared<FJsonObject>(); Args->SetNumberField(TEXT("schemaVersion"), 1);
		Args->SetStringField(TEXT("challengeId"), Challenge.ToString(EGuidFormats::DigitsWithHyphens));
		Args->SetStringField(TEXT("operation"), OperationName(Operation)); return Args;
	}
	static FMCPToolUseContext Context(const FConnection& Connection)
	{
		FMCPToolUseContext C; C.Transport = EMCPToolUseTransport::StreamableHTTP; C.SessionId = Connection.SessionId;
		C.bBridgeContextReported = true; C.bGuidedCheckNegotiated = true; C.BridgeConnectionNonce = Connection.ConnectionNonce;
		C.ReportedClientName = Connection.ClientName; C.ReportedClientVersion = Connection.ClientVersion; C.ReportedFamily = Connection.Family; return C;
	}
};
}
#endif
