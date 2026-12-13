// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/MCPGuidedCheckTestSupport.h"
#include "Misc/AutomationTest.h"
#include "HAL/PlatformTime.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
namespace
{
NeoStackGuidedCheck::FConnection GuidedAuthority()
{
	NeoStackGuidedCheck::FConnection C; C.ServerGeneration = FGuid::NewGuid(); C.EditorInstanceId = FGuid::NewGuid();
	FGuid::Parse(TEXT("12345678-1234-4234-8234-123456789abc"), C.ConnectionNonce);
	C.SessionId = TEXT("ABCDEF1234567890ABCDEF1234567890"); C.CanonicalProject = TEXT("C:/owned/project");
	C.PluginVersion = TEXT("fixture"); C.ClientName = TEXT("codex-mcp-client"); C.ClientVersion = TEXT("1"); C.Family = NeoStackGuidedCheck::EClientFamily::Codex; return C;
}
NeoStackGuidedCheck::FIssue GuidedIssue(const NeoStackGuidedCheck::FConnection& C)
{
	NeoStackGuidedCheck::FIssue I; I.OwnerId = FGuid::NewGuid(); I.JourneyIdentity = FGuid::NewGuid(); I.Generation = 1;
	I.CanonicalProject = C.CanonicalProject; I.ExpectedFamily = C.Family; I.IsCurrent = [] { return true; }; return I;
}
FToolResult GuidedSuccess(const FGuid& Challenge)
{
	auto E = MakeShared<NeoStackGuidedCheck::FToolEvidence>(); E->ChallengeId = Challenge; E->Checks = {TEXT("Lua 5.4"), true, true};
	auto R = FToolResult::Ok(TEXT("fixed result")); R.GuidedEvidence = E; return R;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPGuidedStateTest, "NeoStack.MCP.GuidedChecks.OwnershipAndCompletion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPGuidedStateTest::RunTest(const FString&)
{
	using namespace NeoStackGuidedCheck;
	const auto S = MakeShared<FService>(); auto C = GuidedAuthority(); bool Current = true;
	FGuidedStateTestAccess::Start(S, C, [&](const FConnection& Candidate) { return Current && Candidate.Matches(C); });
	FString Error; int32 Changes = 0; auto I = GuidedIssue(C);
	const auto A = S->Issue(I, [&](const FStatus&) { ++Changes; }, Error);
	if (!TestTrue(TEXT("Issue is inert Waiting with a fresh challenge and no callback"), A && A->GetChallengeId().IsValid() && Changes == 0 && A->GetStatus().State == EState::Waiting)) return false;
	const FGuid Request = FGuid::NewGuid(); const auto Args = FGuidedStateTestAccess::Arguments(A->GetChallengeId());
	TestTrue(TEXT("Exact current session reserves actual request"), FGuidedStateTestAccess::Reserve(S, Request, Args, FGuidedStateTestAccess::Context(C), Error));
	TestFalse(TEXT("Same challenge cannot be reserved twice"), FGuidedStateTestAccess::Reserve(S, FGuid::NewGuid(), Args, FGuidedStateTestAccess::Context(C), Error));
	const auto R = GuidedSuccess(A->GetChallengeId()); const auto Proof = FGuidedStateTestAccess::Complete(S, Request, R);
	TestTrue(TEXT("Once-only completion preserves server request and exact binding"), Proof && Proof->RequestId == Request && Proof->Connection.Matches(C) && Changes == 2 && A->GetStatus().State == EState::Succeeded);
	TestFalse(TEXT("Duplicate completion cannot publish another proof"), FGuidedStateTestAccess::Complete(S, Request, R).IsValid());
	I = GuidedIssue(C); I.Operation = EOperation::InspectOpenLevel;
	TestFalse(TEXT("First task cannot be issued without the verified binding"), S->Issue(I, {}, Error).IsValid());
	I.RequiredConnection = C; const auto B = S->Issue(I, {}, Error);
	TestTrue(TEXT("First task can use the still-current full binding"), B.IsValid()); if (B) B->Retire();
	const FString OldSession = C.SessionId; C.SessionId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	TestFalse(TEXT("HTTP reconnect invalidates original proof even with same stdio nonce"), S->IsConnectionCurrent(Proof->Connection));
	TestFalse(TEXT("First task cannot reuse a prior HTTP session"), S->Issue(I, {}, Error).IsValid()); C.SessionId = OldSession;
	for (int32 Case = 0; Case < 5; ++Case)
	{
		auto J = GuidedIssue(C); bool OwnerCurrent = true; J.IsCurrent = [&] { return OwnerCurrent; };
		const auto Pending = S->Issue(J, {}, Error); const FGuid Id = FGuid::NewGuid();
		if (!Pending) return false;
		TestTrue(TEXT("Negative fixture reserves its own challenge"), FGuidedStateTestAccess::Reserve(S, Id, FGuidedStateTestAccess::Arguments(Pending->GetChallengeId()), FGuidedStateTestAccess::Context(C), Error));
		auto Result = GuidedSuccess(Pending->GetChallengeId());
		if (Case == 0) Result = FToolResult::Fail(TEXT("The editor level is unavailable."));
		if (Case == 1) Result = FToolResult::Cancelled();
		if (Case == 2) FGuidedStateTestAccess::Fail(S, Id, TEXT("The check timed out. Copy a new check to retry."));
		if (Case == 3) OwnerCurrent = false;
		if (Case == 4) Current = false;
		TestFalse(TEXT("Failure/cancellation/deadline/stale owner/stale connection never succeeds"), FGuidedStateTestAccess::Complete(S, Id, Result).IsValid());
		TestFalse(TEXT("Late real-shaped evidence cannot resurrect negative settlement"), FGuidedStateTestAccess::Complete(S, Id, GuidedSuccess(Pending->GetChallengeId())).IsValid());
		Pending->Retire(); Current = true;
	}
	I = GuidedIssue(C); I.IsCurrent = [S] { S->Shutdown(); return true; };
	TestFalse(TEXT("Reentrant current callback cannot admit after Stop"), S->Issue(I, {}, Error).IsValid());
	FGuidedStateTestAccess::Start(S, C, [C](const FConnection& Other) { return C.Matches(Other); });
	const auto Retired = S->Issue(GuidedIssue(C), [S](const FStatus& Status) { if (Status.State == EState::Running) S->Shutdown(); }, Error);
	TestFalse(TEXT("Reentrant Running listener Stop prevents tool admission"), FGuidedStateTestAccess::Reserve(S, FGuid::NewGuid(), FGuidedStateTestAccess::Arguments(Retired->GetChallengeId()), FGuidedStateTestAccess::Context(C), Error));
	TestTrue(TEXT("Stopped attempt is retired with actionable text"), Retired->GetStatus().State == EState::Retired && !Error.IsEmpty());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPGuidedBoundsTest, "NeoStack.MCP.GuidedChecks.CapacityExpiryAndScope", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPGuidedBoundsTest::RunTest(const FString&)
{
	using namespace NeoStackGuidedCheck;
	const auto S = MakeShared<FService>(); const auto C = GuidedAuthority(); FString Error;
	FGuidedStateTestAccess::Start(S, C, [C](const FConnection& Other) { return C.Matches(Other); });
	TArray<TSharedPtr<FAttempt>> Attempts;
	for (int32 Index = 0; Index < 8; ++Index) Attempts.Add(S->Issue(GuidedIssue(C), {}, Error));
	TestTrue(TEXT("Eight independently owned attempts are admitted"), Attempts.Num() == 8 && Attempts.Last().IsValid());
	TestFalse(TEXT("Ninth active attempt is refused without eviction"), S->Issue(GuidedIssue(C), {}, Error).IsValid());
	FGuidedStateTestAccess::ExpireAt(S, FPlatformTime::Seconds() + 121);
	for (const auto& A : Attempts) TestTrue(TEXT("Finite expiry retires waiting interest"), A && A->GetStatus().State == EState::Expired);
	for (int32 Case = 0; Case < 6; ++Case)
	{
		const auto A = S->Issue(GuidedIssue(C), {}, Error); auto Context = FGuidedStateTestAccess::Context(C);
		if (Case == 0) Context.Transport = EMCPToolUseTransport::StatelessHTTP;
		if (Case == 1) Context.ReportedFamily = EClientFamily::Unknown;
		if (Case == 2) Context.ReportedFamily = EClientFamily::Claude;
		if (Case == 3) Context.SessionId.ToLowerInline();
		if (Case == 4) Context.BridgeConnectionNonce = FGuid::NewGuid();
		if (Case == 5) Context.bGuidedCheckNegotiated = false;
		TestFalse(TEXT("Unattributed/wrong-family/session-alias/nonce cannot claim the challenge"), FGuidedStateTestAccess::Reserve(S, FGuid::NewGuid(), FGuidedStateTestAccess::Arguments(A->GetChallengeId()), Context, Error));
		A->Retire();
	}
	auto WrongProject = GuidedIssue(C); WrongProject.CanonicalProject.ToLowerInline();
	WrongProject.CanonicalProject += TEXT("/different"); TestFalse(TEXT("Selected other project cannot issue"), S->Issue(WrongProject, {}, Error).IsValid());
	S->Shutdown(); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPGuidedProtocolTest, "NeoStack.MCP.GuidedChecks.StrictProtocol", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPGuidedProtocolTest::RunTest(const FString&)
{
	using namespace NeoStackGuidedCheck;
	TestTrue(TEXT("Only sourced exact client names classify"), ClassifyReportedClient(TEXT("codex-mcp-client")) == EClientFamily::Codex && ClassifyReportedClient(TEXT("claude-code")) == EClientFamily::Claude);
	for (const TCHAR* Name : {TEXT("Codex-MCP-Client"), TEXT("Codex"), TEXT("claude-ai"), TEXT("copilot"), TEXT("antigravity"), TEXT("neostack-connect")})
		TestTrue(TEXT("Friendly/guessed/case-variant names remain unknown"), ClassifyReportedClient(Name) == EClientFamily::Unknown);
	TestTrue(TEXT("Bounded unique envelope preserves quoted braces and arrays"), IsUniqueEnvelope(TEXT(R"json({"a":[{"x":"braces{} and \"quotes\""}],"b":1})json")));
	for (const TCHAR* Raw : {TEXT("{\"x\":1,\"x\":2}"), TEXT("{\"x\":1,\"X\":2}"), TEXT("{\"a\":{\"x\":1,\"x\":2}}"), TEXT("[]"), TEXT("{not-json}")})
		TestFalse(TEXT("Duplicate/colliding/malformed envelopes cannot establish proof"), IsUniqueEnvelope(Raw));
	TestFalse(TEXT("Special envelope storage is bounded"), IsUniqueEnvelope(FString::ChrN(16385, TEXT(' '))));
	FGuid Id; EOperation Op; const auto Args = FGuidedStateTestAccess::Arguments(FGuid::NewGuid());
	TestTrue(TEXT("Fixed typed arguments parse"), ParseArguments(Args, Id, Op)); Args->SetStringField(TEXT("schemaVersion"), TEXT("1"));
	TestFalse(TEXT("Numeric string version is not coerced"), ParseArguments(Args, Id, Op)); Args->SetNumberField(TEXT("schemaVersion"), 1); Args->SetStringField(TEXT("script"), TEXT("return 1"));
	TestFalse(TEXT("No arbitrary script or extra arguments"), ParseArguments(Args, Id, Op));
	auto E = MakeShared<FToolEvidence>(); E->ChallengeId = FGuid::NewGuid(); E->Checks = {FString::ChrN(MaxLuaVersionChars, TEXT('x')), true, true};
	TestTrue(TEXT("Exact Lua bound is usable"), ValidateEvidence(*E)); E->Checks.LuaVersion.AppendChar(TEXT('x')); TestFalse(TEXT("Lua bound never truncates into success"), ValidateEvidence(*E));
	E->Operation = EOperation::InspectOpenLevel; E->Level.WorldPackage = TEXT("/Game/World"); E->Level.CurrentLevelPackage = TEXT("/Game/World"); E->Level.ActorSlotsTotal = 1000; E->Level.SlotsScanned = MaxActorSlots; E->Level.bSampleTruncated = true;
	TestTrue(TEXT("Large world explicitly states bounded slot coverage"), ValidateEvidence(*E)); E->Level.bSampleTruncated = false;
	TestFalse(TEXT("Incomplete sample cannot claim complete coverage"), ValidateEvidence(*E)); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPGuidedShutdownTest, "NeoStack.MCP.GuidedChecks.ShutdownLifetime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPGuidedShutdownTest::RunTest(const FString&)
{
	using namespace NeoStackGuidedCheck;
	// A never-started or already-stopped service must not call AsWeak from its
	// destructor after the last shared reference is released.
	{
		TSharedPtr<FService> Service = MakeShared<FService>(); const TWeakPtr<FService> Weak = Service;
		Service.Reset(); TestFalse(TEXT("Never-started service releases its final owner safely"), Weak.IsValid());
	}
	const auto C = GuidedAuthority(); FString Error;
	for (bool bRunning : {false, true})
	{
		int32 Changes = 0, OwnerReads = 0;
		TSharedPtr<FService> Service = MakeShared<FService>(); const TWeakPtr<FService> Weak = Service;
		FGuidedStateTestAccess::Start(Service.ToSharedRef(), C, [C](const FConnection& Other) { return C.Matches(Other); });
		auto Issue = GuidedIssue(C); Issue.IsCurrent = [&OwnerReads] { ++OwnerReads; return true; };
		const auto Attempt = Service->Issue(MoveTemp(Issue), [&Changes](const FStatus&) { ++Changes; }, Error);
		if (!TestTrue(TEXT("Owned pending attempt exists before final release"), Attempt.IsValid())) return false;
		if (bRunning && !TestTrue(TEXT("Owned running attempt reserves before final release"), FGuidedStateTestAccess::Reserve(Service.ToSharedRef(), FGuid::NewGuid(),
			FGuidedStateTestAccess::Arguments(Attempt->GetChallengeId()), FGuidedStateTestAccess::Context(C), Error))) return false;
		const int32 BeforeChanges = Changes, BeforeReads = OwnerReads;
		Service.Reset();
		TestFalse(TEXT("A retained attempt does not keep the service alive"), Weak.IsValid());
		TestTrue(TEXT("Final release silently retires waiting and running attempts without proof"), Attempt->GetStatus().State == EState::Retired && !Attempt->GetStatus().Proof);
		TestEqual(TEXT("Destruction invokes no status callback"), Changes, BeforeChanges);
		TestEqual(TEXT("Destruction invokes no current-owner predicate"), OwnerReads, BeforeReads);
		Attempt->Retire();
		TestEqual(TEXT("Retiring the retained attempt after service destruction remains silent"), Changes, BeforeChanges);
	}
	{
		int32 Changes = 0; bool bKeptAlive = false;
		TSharedPtr<FService> Service = MakeShared<FService>(); const TWeakPtr<FService> Weak = Service;
		FGuidedStateTestAccess::Start(Service.ToSharedRef(), C, [C](const FConnection& Other) { return C.Matches(Other); });
		const auto Attempt = Service->Issue(GuidedIssue(C), [&](const FStatus& Status)
		{
			++Changes; TestTrue(TEXT("Explicit shutdown reports Retired"), Status.State == EState::Retired);
			Service.Reset();
			const auto DuringCallback = Weak.Pin(); bKeptAlive = DuringCallback.IsValid();
			if (DuringCallback) DuringCallback->Shutdown();
		}, Error);
		if (!TestTrue(TEXT("Reentrant shutdown fixture owns an attempt"), Attempt.IsValid())) return false;
		Service->Shutdown();
		TestTrue(TEXT("Explicit shutdown keeps itself alive while a listener releases its owner"), bKeptAlive);
		TestFalse(TEXT("Service is destroyed after its shutdown callback returns"), Weak.IsValid());
		TestEqual(TEXT("Nested shutdown and subsequent destruction never duplicate retirement"), Changes, 1);
		TestTrue(TEXT("Retained attempt remains retired after reentrant owner release"), Attempt->GetStatus().State == EState::Retired);
	}
	return true;
}

#endif
