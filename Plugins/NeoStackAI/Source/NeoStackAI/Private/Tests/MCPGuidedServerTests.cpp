// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "MCPServer.h"
#include "MCPToolTimeoutScheduler.h"
#include "Tests/MCPGuidedCheckTestSupport.h"
#include "Tools/GuidedCheckTool.h"
#include "Tools/NeoStackToolRegistry.h"
#include "EntitlementClient.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformProcess.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
namespace
{
TSharedRef<FJsonObject> GuidedInit(const FString& Nonce, const FString& Name = TEXT("codex-mcp-client"))
{
	auto P = MakeShared<FJsonObject>(), Peer = MakeShared<FJsonObject>(), Cap = MakeShared<FJsonObject>(), Exp = MakeShared<FJsonObject>(), Version = MakeShared<FJsonObject>();
	Peer->SetStringField(TEXT("name"), TEXT("neostack-connect")); Peer->SetStringField(TEXT("version"), TEXT("fixture")); P->SetObjectField(TEXT("clientInfo"), Peer);
	P->SetStringField(TEXT("protocolVersion"), TEXT("2025-03-26")); Version->SetNumberField(TEXT("schemaVersion"), 1);
	Exp->SetObjectField(TEXT("com.neostack/client-context"), Version); Exp->SetObjectField(TEXT("com.neostack/guided-check"), Version); Cap->SetObjectField(TEXT("experimental"), Exp); P->SetObjectField(TEXT("capabilities"), Cap);
	auto Meta = MakeShared<FJsonObject>(), Context = MakeShared<FJsonObject>(), Reported = MakeShared<FJsonObject>();
	Context->SetNumberField(TEXT("schemaVersion"), 1); Context->SetStringField(TEXT("connectionNonce"), Nonce); Context->SetStringField(TEXT("source"), TEXT("reported-mcp-initialize"));
	Reported->SetStringField(TEXT("name"), Name); Reported->SetStringField(TEXT("version"), TEXT("fixture-client")); Context->SetObjectField(TEXT("reportedClient"), Reported);
	Meta->SetObjectField(TEXT("com.neostack/client-context"), Context); P->SetObjectField(TEXT("_meta"), Meta); return P;
}
FHttpServerRequest GuidedHttp(const FString& Method, const TSharedRef<FJsonObject>& Params, const FString& Session = {})
{
	auto J = MakeShared<FJsonObject>(); J->SetStringField(TEXT("jsonrpc"), TEXT("2.0")); J->SetNumberField(TEXT("id"), 1); J->SetStringField(TEXT("method"), Method); J->SetObjectField(TEXT("params"), Params);
	FString Json; FJsonSerializer::Serialize(J, TJsonWriterFactory<>::Create(&Json)); const FTCHARToUTF8 Bytes(*Json);
	FHttpServerRequest R; R.Verb = EHttpServerRequestVerbs::VERB_POST; R.Headers.Add(TEXT("Content-Type"), {TEXT("application/json")}); R.Headers.Add(TEXT("Accept"), {TEXT("application/json")});
	if (!Session.IsEmpty()) R.Headers.Add(TEXT("MCP-Session-Id"), {Session}); R.Body.Append(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length()); return R;
}
FString GuidedSession(const FHttpServerResponse& R)
{ for (const auto& H : R.Headers) if (H.Key.Equals(TEXT("MCP-Session-Id"), ESearchCase::IgnoreCase) && H.Value.Num() == 1) return H.Value[0]; return {}; }
TSharedPtr<FJsonObject> GuidedResponse(const FHttpServerResponse& R)
{ const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(R.Body.GetData()), R.Body.Num()); TSharedPtr<FJsonObject> J; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get())), J); return J; }
TSharedRef<FJsonObject> GuidedCall(const FGuid& Challenge, NeoStackGuidedCheck::EOperation Operation = NeoStackGuidedCheck::EOperation::VerifyConnection)
{ auto P = MakeShared<FJsonObject>(); P->SetStringField(TEXT("name"), UE::NeoStack::GuidedCheckToolName); P->SetObjectField(TEXT("arguments"), NeoStackGuidedCheck::FGuidedStateTestAccess::Arguments(Challenge, Operation)); return P; }
class FGuidedQueueBlocker final : public FNeoStackToolBase
{
public:
	explicit FGuidedQueueBlocker(FString InName) : Name(MoveTemp(InName)) {}
	FString GetName() const override { return Name; } FString GetDescription() const override { return TEXT("Owned guided queue fixture"); }
	TSharedPtr<FJsonObject> GetInputSchema() const override { return MakeShared<FJsonObject>(); }
	bool IsSynchronous() const override { return false; } bool IsReadOnly() const override { return true; }
	void Execute(const TSharedPtr<FJsonObject>&, const FResultCallback& C) override { Callback = C; }
	void Cancel() override { Finish(); }
	void Finish() { auto C = MoveTemp(Callback); if (C) C(FToolResult::Ok(TEXT("owned blocker settled"))); }
	FString Name; FResultCallback Callback;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPGuidedServerTest, "NeoStack.MCP.GuidedChecks.HTTPCompletionAndRetirement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPGuidedServerTest::RunTest(const FString&)
{
	using namespace NeoStackGuidedCheck;
	if (!TestTrue(TEXT("Existing registry admission is available without changing auth"), FEntitlementClient::Get().IsEntitled())) return false;
	auto& Registry = FNeoStackToolRegistry::Get(); FMCPServer Server;
	// Owned handler fixture only: never Start(), no port/routes/token/config/provider.
	// Lazy authority still reads the actual editor/module values as production does.
	Server.bIsRunning = true; const auto S = Server.GetGuidedChecks();
	if (!TestTrue(TEXT("Actual module identity can own guided service"), S.IsValid())) return false;
	FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()); FPaths::NormalizeDirectoryName(Project); FPaths::CollapseRelativeDirectories(Project);
	auto Issue = [&]() { FIssue I; I.OwnerId = FGuid::NewGuid(); I.JourneyIdentity = FGuid::NewGuid(); I.Generation = 1;
		I.CanonicalProject = Project; I.ExpectedFamily = EClientFamily::Codex; I.IsCurrent = [] { return true; }; return I; };
	const FString Nonce = TEXT("12345678-1234-4234-8234-123456789abc"); FString Session, Error;
	Server.HandleStreamableHTTPRequest(GuidedHttp(TEXT("initialize"), GuidedInit(Nonce)), [&](TUniquePtr<FHttpServerResponse>&& R)
	{
		Session = GuidedSession(*R); const auto Init = GuidedResponse(*R);
		const auto Capability = Init->GetObjectField(TEXT("result"))->GetObjectField(TEXT("capabilities"))->GetObjectField(TEXT("experimental"))->GetObjectField(TEXT("com.neostack/guided-check"));
		TestTrue(TEXT("Full capability pins the actual server generation before forwarding a check"), Capability->GetNumberField(TEXT("schemaVersion")) == 1
			&& Capability->GetStringField(TEXT("serverGeneration")).Equals(Server.GetToolUseGeneration().ToString(EGuidFormats::DigitsWithHyphens), ESearchCase::CaseSensitive));
	});
	TestTrue(TEXT("Production initialize captures reported family and immutable nonce"), !Session.IsEmpty() && Server.CaptureStreamableToolUseContext(Session).ReportedFamily == EClientFamily::Codex);
	for (int32 Case = 0; Case < 6; ++Case)
	{
		const auto P = GuidedInit(Nonce); const auto Meta = P->GetObjectField(TEXT("_meta"))->GetObjectField(TEXT("com.neostack/client-context"));
		if (Case == 0) Meta->SetStringField(TEXT("schemaVersion"), TEXT("1"));
		if (Case == 1) Meta->SetStringField(TEXT("connectionNonce"), TEXT("12345678-1234-1234-8234-123456789abc"));
		if (Case == 2) Meta->SetStringField(TEXT("connectionNonce"), Nonce.ToUpper());
		if (Case == 3) Meta->GetObjectField(TEXT("reportedClient"))->SetStringField(TEXT("name"), TEXT("codex-mcp-client\n"));
		if (Case == 4) Meta->GetObjectField(TEXT("reportedClient"))->SetNumberField(TEXT("version"), 1);
		if (Case == 5) P->GetObjectField(TEXT("clientInfo"))->SetStringField(TEXT("name"), TEXT("other-proxy"));
		TestFalse(TEXT("Malformed or unnegotiated bridge context cannot establish family identity"), FMCPServer::MakeStreamableToolUseContext(Session, P).bBridgeContextReported);
	}
	const auto PartialParams = GuidedInit(Nonce); PartialParams->GetObjectField(TEXT("capabilities"))->GetObjectField(TEXT("experimental"))->RemoveField(TEXT("com.neostack/guided-check"));
	const auto Partial = FMCPServer::MakeStreamableToolUseContext(Session, PartialParams);
	TestTrue(TEXT("Context-only bridge reports identity without claiming full guided readiness"), Partial.bBridgeContextReported && !Partial.bGuidedCheckNegotiated && Partial.ReportedFamily == EClientFamily::Codex);
	const auto Unknown = FMCPServer::MakeStreamableToolUseContext(Session, GuidedInit(Nonce, TEXT("friendly-client")));
	TestTrue(TEXT("Valid but unsourced client name remains explicitly unknown"), Unknown.bBridgeContextReported && Unknown.ReportedFamily == EClientFamily::Unknown);
	int32 Uses = 0, Replies = 0; TSharedPtr<const FProof> Observed; TSharedPtr<FJsonObject> Response;
	Server.OnToolUseObserved.AddLambda([&](const FMCPToolUseObservation& O) { ++Uses; Observed = O.GuidedProof; });
	const auto A = S->Issue(Issue(), {}, Error); if (!A) return false;
	const auto Call = GuidedCall(A->GetChallengeId());
	auto Reply = [&](TUniquePtr<FHttpServerResponse>&& R) { ++Replies; Response = GuidedResponse(*R); };
	Server.HandleStreamableHTTPRequest(GuidedHttp(TEXT("tools/call"), Call, Session), Reply);
	TestTrue(TEXT("Real fixed tool flows through HTTP completion gate and publishes typed proof"), Replies == 1 && Uses == 1 && Observed
		&& A->GetStatus().State == EState::Succeeded && Observed->Connection.SessionId.Equals(Session, ESearchCase::CaseSensitive));
	if (!TestTrue(TEXT("Wire response contains structured current proof"), Response && Response->HasTypedField<EJson::Object>(TEXT("result")) && Response->GetObjectField(TEXT("result"))->HasTypedField<EJson::Object>(TEXT("structuredContent")))) return false;
	const auto Structured = Response->GetObjectField(TEXT("result"))->GetObjectField(TEXT("structuredContent"));
	TestTrue(TEXT("Typed result preserves actual request/editor/project fields"), Structured->GetStringField(TEXT("requestId")).Equals(Observed->RequestId.ToString(EGuidFormats::DigitsWithHyphens), ESearchCase::CaseSensitive)
		&& Structured->GetStringField(TEXT("projectPath")).Equals(Project, ESearchCase::CaseSensitive));
	Server.HandleStreamableHTTPRequest(GuidedHttp(TEXT("tools/call"), Call, Session), Reply);
	TestTrue(TEXT("Replayed challenge replies with refusal and cannot publish twice"), Replies == 2 && Uses == 1 && Response->HasField(TEXT("error")));
	const auto VerifiedConnection = Observed->Connection; FString Reconnected;
	Server.HandleStreamableHTTPRequest(GuidedHttp(TEXT("initialize"), GuidedInit(Nonce)), [&](TUniquePtr<FHttpServerResponse>&& R) { Reconnected = GuidedSession(*R); });
	TestTrue(TEXT("Same-nonce HTTP reconnect retires prior verification but keeps ordinary old session"), !Reconnected.Equals(Session, ESearchCase::CaseSensitive)
		&& !S->IsConnectionCurrent(VerifiedConnection) && Server.StreamableSessions.Contains(Session)); Session = Reconnected;
	const auto Unobserved = S->Issue(Issue(), {}, Error); Server.OnToolUseObserved.Clear();
	Server.HandleStreamableHTTPRequest(GuidedHttp(TEXT("tools/call"), GuidedCall(Unobserved->GetChallengeId()), Session), Reply);
	TestTrue(TEXT("Guided service works without optional generic observer interest"), Unobserved->GetStatus().State == EState::Succeeded && Server.ToolUseRequests.IsEmpty());
	auto FirstIssue = Issue(); FirstIssue.Operation = EOperation::InspectOpenLevel;
	if (!TestTrue(TEXT("Current unobserved verification carries binding proof"), Unobserved->GetStatus().Proof.IsValid())) return false;
	FirstIssue.RequiredConnection = Unobserved->GetStatus().Proof->Connection;
	const auto FirstTask = S->Issue(FirstIssue, {}, Error); if (!FirstTask) return false;
	FLevel ExpectedLevel; FString LevelError; const bool HasEditorLevel = UE::NeoStack::InspectCurrentGuidedEditorLevel(ExpectedLevel, LevelError);
	if (!HasEditorLevel) AddExpectedMessagePlain(TEXT("[AIK] Tool 'neostack_guided_check' failed: ") + LevelError, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	Server.HandleStreamableHTTPRequest(GuidedHttp(TEXT("tools/call"), GuidedCall(FirstTask->GetChallengeId(), EOperation::InspectOpenLevel), Session), Reply);
	TestTrue(TEXT("Explicit first task reports actual editor availability, never a substitute PIE world"), HasEditorLevel
		? FirstTask->GetStatus().State == EState::Succeeded && FirstTask->GetStatus().Proof && FirstTask->GetStatus().Proof->WorldPackage.Equals(ExpectedLevel.WorldPackage, ESearchCase::CaseSensitive)
		: FirstTask->GetStatus().State == EState::Failed && !FirstTask->GetStatus().Proof);
	const auto Background = S->Issue(Issue(), {}, Error);
	Server.HandleModernToolsCallAsTask(MakeShared<FJsonValueNumber>(9), GuidedCall(Background->GetChallengeId()), Reply, false);
	TestTrue(TEXT("Tasks cannot consume or advance a guided challenge"), Response->HasField(TEXT("error")) && Background->GetStatus().State == EState::Waiting); Background->Retire();
	const FString Owner = TEXT("guided-blocker-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const auto Blocker = MakeShared<FGuidedQueueBlocker>(Owner); const auto Registration = Registry.RegisterOwned(Owner, Blocker);
	TArray<FNeoStackToolHandle> Blockers;
	ON_SCOPE_EXIT { Server.Stop(); Blocker->Finish(); for (const auto& H : Blockers) Registry.CancelExecute(H); Registry.Unregister(Registration.RegistrationId); };
	AddExpectedMessagePlain(TEXT("[AIK] Tool 'neostack_guided_check' failed: Tool execution was cancelled."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	for (int32 Case = 0; Case < 2; ++Case)
	{
		Blockers.Add(Registry.Execute(Owner, MakeShared<FJsonObject>(), [](const FToolResult&) {}));
		if (!TestTrue(TEXT("Owned blocker holds registry while guided request queues"), Blockers.Last().IsValid() && Registry.IsHandleInFlight(Blockers.Last()))) return false;
		const auto Pending = S->Issue(Issue(), {}, Error); if (!Pending) return false;
		if (Case == 0) Server.ToolTimeoutSecondsForTest = 0.005;
		const int32 Before = Replies;
		Server.HandleStreamableHTTPRequest(GuidedHttp(TEXT("tools/call"), GuidedCall(Pending->GetChallengeId()), Session), Reply);
		TestTrue(TEXT("Queue admission alone is not successful verification"), Pending->GetStatus().State == EState::Running && Replies == Before);
		if (Case == 0)
		{
			AddExpectedMessagePlain(TEXT("MCPServer: [TIMEOUT] Tool 'neostack_guided_check' timed out"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			const double Deadline = FPlatformTime::Seconds() + 3;
			while (!Server.ToolTimeouts->GetReadyCount() && FPlatformTime::Seconds() < Deadline) FPlatformProcess::Sleep(0.001f);
			TestEqual(TEXT("Actual deadline worker marks the owned queued request"), Server.ToolTimeouts->GetReadyCount(), 1);
			Server.ToolTimeouts->DrainReady(); Server.ToolTimeoutSecondsForTest.Reset();
			TestTrue(TEXT("Timeout owns one failure response and never returns proof"), Pending->GetStatus().State == EState::Failed && Replies == Before + 1 && !Pending->GetStatus().Proof);
		}
		else { Server.Stop(); TestTrue(TEXT("Stop retires pending challenge without a late HTTP response"), Pending->GetStatus().State == EState::Retired && Replies == Before); }
		Blocker->Finish(); TestFalse(TEXT("Retired queued work cannot succeed when the sibling releases queue"), Pending->GetStatus().Proof.IsValid());
	}
	return true;
}
#endif
