// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatOnboardingTestSupport.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatOnboardingVerification.h"
#include "NativeChat/Tests/NativeChatOnboardingVerificationTestSupport.h"
#include "HAL/PlatformTime.h"
#include "NativeChat/NativeChatClipboard.h"
#include "Misc/AutomationTest.h"

namespace
{
struct FClipboardOpsFixture
{
	FString Calls;
	TArray<uint8> Bytes;
	int32 FailAt = 0;
	bool bOwner = true, bTransferred = false, bFreed = false;
	bool HasOwner() const { return bOwner; }
	void* Allocate(SIZE_T Count) { Calls += TEXT("A"); if (FailAt == 1) return nullptr; Bytes.SetNumUninitialized(int32(Count)); return Bytes.GetData(); }
	void* Lock(void* Memory) { Calls += TEXT("L"); return FailAt == 2 ? nullptr : Memory; }
	bool Unlock(void*) { Calls += TEXT("U"); return FailAt != 3; }
	bool Open() { Calls += TEXT("O"); return FailAt != 4; }
	bool Empty() { Calls += TEXT("E"); return FailAt != 5; }
	bool Publish(void*) { Calls += TEXT("P"); bTransferred = FailAt != 6; return bTransferred; }
	bool Close() { Calls += TEXT("C"); return FailAt != 7; }
	void Free(void*) { Calls += TEXT("F"); bFreed = true; }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingHandoffTest, "NeoStack.NativeChat.Onboarding.VerificationHandoff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeOnboardingHandoffTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace NeoStackNativeChat::OnboardingTests;
	using namespace NeoStackGuidedCheck;
	// Exercise the actual bounded transaction with injected OS calls, never the
	// desktop clipboard. Every failure preserves correct HGLOBAL ownership.
	const FString ClipboardText = TEXT("return { project = 'caf\u00e9\u754c' }\n");
	{
		FClipboardOpsFixture Ops;
		TestTrue(TEXT("A successful native copy transfers exact NUL-terminated bytes once"), ClipboardPrivate::TryCopyText(ClipboardText, Ops)
			&& Ops.Calls == TEXT("ALUOEPC") && Ops.bTransferred && !Ops.bFreed
			&& Ops.Bytes.Num() == (ClipboardText.Len() + 1) * sizeof(TCHAR)
			&& FMemory::Memcmp(Ops.Bytes.GetData(), *ClipboardText, Ops.Bytes.Num()) == 0);
	}
	const TCHAR* ExpectedCalls[] = {TEXT(""), TEXT("A"), TEXT("ALF"), TEXT("ALUF"), TEXT("ALUOF"), TEXT("ALUOECF"), TEXT("ALUOEPCF"), TEXT("ALUOEPC")};
	for (int32 Failure = 1; Failure <= 7; ++Failure)
	{
		FClipboardOpsFixture Ops; Ops.FailAt = Failure;
		TestFalse(FString::Printf(TEXT("Native clipboard failure stage %d is never reported as copied"), Failure), ClipboardPrivate::TryCopyText(ClipboardText, Ops));
		TestEqual(TEXT("Single-try failure closes only an opened clipboard and releases only owned memory"), Ops.Calls, FString(ExpectedCalls[Failure]));
		TestEqual(TEXT("Published memory remains OS-owned even when close fails"), Ops.bTransferred, Failure == 7);
		TestEqual(TEXT("Failed allocation is not freed; transferred allocation is never freed"), Ops.bFreed, Failure > 1 && Failure < 7);
	}
	{
		FClipboardOpsFixture Ops; Ops.bOwner = false;
		TestFalse(TEXT("Missing editor HWND cannot start an ownerless clipboard transaction"), ClipboardPrivate::TryCopyText(ClipboardText, Ops));
		TestTrue(TEXT("Missing owner never allocates or opens clipboard"), Ops.Calls.IsEmpty());
		Ops.bOwner = true;
		TestFalse(TEXT("Empty text cannot erase clipboard"), ClipboardPrivate::TryCopyText(FString(), Ops));
		TestFalse(TEXT("Oversized prompt is rejected before allocation or clipboard access"), ClipboardPrivate::TryCopyText(FString::ChrN(ClipboardPrivate::MaxTextCharacters + 1, TEXT('x')), Ops));
		FString EmbeddedNull = TEXT("ab"); EmbeddedNull[1] = 0;
		TestFalse(TEXT("Embedded NUL cannot publish a truncated instruction"), ClipboardPrivate::TryCopyText(EmbeddedNull, Ops));
		TestTrue(TEXT("Invalid input has no OS effects"), Ops.Calls.IsEmpty());
	}
	const auto J = CreateNativeOnboardingJourney(Key()); J->Choose(ENativeOnboardingRoute::ClaudeCodeDesktop, J->Target());
	auto Target = J->Target(); Target.Project.CanonicalProject = TEXT("C:/Owned Project/Editor&Maps");
	const FGuid Challenge = FGuid::NewGuid(); FString Prompt, URL;
	TestTrue(TEXT("Prompt contains the exact current challenge, fixed tool, operation and intended project"),
		BuildNativeOnboardingCheckPrompt(Target, Challenge, EOperation::VerifyConnection, Prompt)
		&& Prompt.Contains(Challenge.ToString(EGuidFormats::DigitsWithHyphensLower)) && Prompt.Contains(TEXT("neostack_guided_check"))
		&& Prompt.Contains(TEXT("\"operation\":\"verify_connection\"")) && Prompt.Contains(Target.Project.CanonicalProject));
	TestTrue(TEXT("Desktop Code draft preserves exact folder and encodes query delimiters"), BuildNativeOnboardingDraftLink(Target, Prompt, URL)
		&& URL.StartsWith(TEXT("claude://code/new?q=")) && URL.Contains(TEXT("&folder=C%3A%2FOwned%20Project%2FEditor%26Maps"))
		&& !URL.Contains(TEXT("&Maps")) && !URL.Contains(TEXT("schemaVersion\":")));
	Target.Route = ENativeOnboardingRoute::ClaudeCodeCLI;
	TestTrue(TEXT("CLI optional draft pins cwd and never adds a send flag"), BuildNativeOnboardingDraftLink(Target, Prompt, URL)
		&& URL.StartsWith(TEXT("claude-cli://open?cwd=C%3A%2FOwned%20Project%2FEditor%26Maps&q=")) && !URL.Contains(TEXT("send=")));
	Target.Project.CanonicalProject = TEXT("//server/owned-project");
	TestFalse(TEXT("CLI draft refuses unsupported network folder"), BuildNativeOnboardingDraftLink(Target, Prompt, URL));
	Target.Project.CanonicalProject = Key().CanonicalProject;
	for (const auto Route : {ENativeOnboardingRoute::ClaudeDesktopChat, ENativeOnboardingRoute::CodexDesktop, ENativeOnboardingRoute::CodexCLI,
		ENativeOnboardingRoute::CopilotDesktop, ENativeOnboardingRoute::CopilotCLI, ENativeOnboardingRoute::AntigravityDesktop, ENativeOnboardingRoute::AntigravityCLI})
	{
		Target.Route = Route;
		TestFalse(TEXT("Unsupported exact-local-project draft routes keep copy-only handoff"), BuildNativeOnboardingDraftLink(Target, Prompt, URL));
	}
	Target.Route = ENativeOnboardingRoute::CodexDesktop;
	TestTrue(TEXT("First task asks for the bounded current-level sample, with its own operation"),
		BuildNativeOnboardingCheckPrompt(Target, Challenge, EOperation::InspectOpenLevel, Prompt)
		&& Prompt.Contains(TEXT("\"operation\":\"inspect_open_level\"")) && Prompt.Contains(TEXT("bounded sample")) && Prompt.Contains(TEXT("Read only")));
	TestFalse(TEXT("Missing challenge cannot become a reusable generic request"), BuildNativeOnboardingCheckPrompt(Target, FGuid(), EOperation::VerifyConnection, Prompt));
	Target.Project.CanonicalProject += TEXT("\nother request");
	TestFalse(TEXT("Control-bearing path cannot inject a second instruction"), BuildNativeOnboardingCheckPrompt(Target, Challenge, EOperation::VerifyConnection, Prompt));
	Target.Project.CanonicalProject = TEXT("C:/") + FString::ChrN(1900, TEXT('a'));
	TestFalse(TEXT("Overlong prompt is refused rather than truncating its exact project identity"), BuildNativeOnboardingCheckPrompt(Target, Challenge, EOperation::VerifyConnection, Prompt));
	TestTrue(TEXT("Failed bounded generation leaves no stale prompt"), Prompt.IsEmpty());
	Target.Project.CanonicalProject = Key().CanonicalProject;
	for (const auto Route : {ENativeOnboardingRoute::ClaudeDesktopChat, ENativeOnboardingRoute::CopilotDesktop, ENativeOnboardingRoute::CopilotCLI,
		ENativeOnboardingRoute::AntigravityDesktop, ENativeOnboardingRoute::AntigravityCLI})
	{
		Target.Route = Route;
		TestTrue(TEXT("Unconfirmed aliases get the canonical read-only procedure without a skill assumption or challenge"),
			NativeOnboardingCheckMode(Route) == ENativeOnboardingCheckMode::Manual && BuildNativeOnboardingManualCheck(Target, Prompt)
			&& Prompt.Contains(Target.Project.CanonicalProject) && Prompt.Contains(TEXT("unreal_status")) && Prompt.Contains(TEXT("connectionReceipt"))
			&& Prompt.Contains(TEXT("execute_script")) && Prompt.Contains(TEXT("lua_version = _VERSION"))
			&& Prompt.Contains(TEXT("help_available = type(help) == \"function\"")) && Prompt.Contains(TEXT("asset_read_available = type(open_asset) == \"function\""))
			&& !Prompt.Contains(TEXT("neostack-hello")) && !Prompt.Contains(TEXT("challengeId")) && !Prompt.Contains(TEXT("neostack_guided_check")));
		TestFalse(TEXT("A guessed challenge cannot enable the unsupported guided route"), BuildNativeOnboardingCheckPrompt(Target, Challenge, EOperation::VerifyConnection, Prompt));
	}
	Target.Project.CanonicalProject += TEXT("\nother project");
	TestFalse(TEXT("Manual copy refuses control-bearing project identity without retaining prior content"), BuildNativeOnboardingManualCheck(Target, Prompt));
	TestTrue(TEXT("Manual prompt failure clears stale output"), Prompt.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingVerificationLifecycleTest, "NeoStack.NativeChat.Onboarding.VerificationLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeOnboardingVerificationLifecycleTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace NeoStackNativeChat::OnboardingTests;
	using namespace NeoStackGuidedCheck;
	using namespace OnboardingVerificationTests;
	{
		FCase C; const auto VerifyTarget = C.Journey->Target();
		bool bRepeatReadyAtFirstWaiting = false; int32 CopiesAtWaiting = -1;
		const auto WaitingListener = C.Journey->Changed.AddLambda([&]
		{
			if (C.Journey->View().Check == ENativeOnboardingCheck::Waiting)
			{ bRepeatReadyAtFirstWaiting = C.Helper->CanRequest(VerifyTarget); CopiesAtWaiting = C.Copies; }
		});
		TestTrue(TEXT("Copy issues a waiting request, without connection or task success"), C.Helper->Copy(VerifyTarget)
			&& C.Copies == 1 && C.Journey->View().Check == ENativeOnboardingCheck::Waiting && !C.Journey->View().bProjectVerified && !C.Journey->View().bCanContinue);
		C.Journey->Changed.Remove(WaitingListener);
		TestTrue(TEXT("The first Waiting notification already exposes repeat Copy before any clipboard effect"), bRepeatReadyAtFirstWaiting && CopiesAtWaiting == 0);
		const FGuid First = C.Challenge;
		TestTrue(TEXT("Repeated copy reuses the same current challenge"), C.Helper->Copy(VerifyTarget) && C.Copies == 2 && C.Challenge == First);
		TestTrue(TEXT("Actual service reservation changes the native state to Running"), C.Reserve() && C.Journey->View().Check == ENativeOnboardingCheck::Running);
		TestFalse(TEXT("A running check cannot issue another request"), C.Helper->Copy(VerifyTarget));
		TestTrue(TEXT("Only the successful exact typed completion passes verification"), C.Complete().IsValid()
			&& C.Journey->View().Check == ENativeOnboardingCheck::Passed && C.Journey->View().bProjectVerified && !C.Journey->View().bFirstTaskSucceeded);
		TestTrue(TEXT("First-task issuance requires explicit Continue with current connection"), C.Helper->Continue(VerifyTarget)
			&& C.Journey->View().Step == ENativeOnboardingStep::FirstTask && C.Journey->View().bProjectVerified);
		TestFalse(TEXT("Old verification target cannot act after Continue"), C.Helper->Copy(VerifyTarget));
		TestTrue(TEXT("First task issues a distinct challenge on the retained binding"), C.Helper->Copy(C.Journey->Target())
			&& C.Operation == EOperation::InspectOpenLevel && C.Challenge != First && C.Reserve());
		const auto Result = C.Complete();
		TestTrue(TEXT("An empty loaded level is valid actual service evidence, on the exact verified connection"), Result
			&& Result->Connection.Matches(C.Connection) && Result->SlotsScanned == 0 && C.Journey->View().bFirstTaskSucceeded);
		TestFalse(TEXT("A completed first task cannot issue duplicate work"), C.Helper->Copy(C.Journey->Target()));
	}
	{
		FCase C; const auto Target = C.Journey->Target(); C.Helper->Copy(Target); const FGuid First = C.Challenge;
		C.bCopySucceeds = false;
		TestFalse(TEXT("A failed repeat copy reports its actual outcome"), C.Helper->Copy(Target));
		TestTrue(TEXT("Failed repeat retires the old challenge and publishes useful retry without proof"), C.Copies == 2
			&& C.Journey->View().Check == ENativeOnboardingCheck::Failed && !C.Journey->View().bPending
			&& C.Journey->View().Failure == ENativeOnboardingFailure::Copy
			&& C.Journey->View().Status.ToString() == TEXT("The check could not be copied") && C.Journey->View().Detail.ToString().Contains(TEXT("could not be copied")) && C.Helper->CanRequest(Target)
			&& !C.Journey->View().bProjectVerified && !C.Journey->View().bFirstTaskSucceeded && !C.Reserve());
		C.bCopySucceeds = true;
		TestTrue(TEXT("Explicit retry creates a fresh waiting challenge after failed repeat"), C.Helper->Copy(Target)
			&& C.Challenge != First && C.Copies == 3 && C.Journey->View().Check == ENativeOnboardingCheck::Waiting
			&& C.Journey->View().Failure == ENativeOnboardingFailure::None);
	}
	for (bool OpenApp : {false, true})
	{
		FCase C(true, ENativeOnboardingRoute::ClaudeCodeCLI); C.bCopySucceeds = C.bOpenSucceeds = false;
		const auto Target = C.Journey->Target();
		TestFalse(TEXT("Initial local handoff failure is returned without waiting for an external check"), OpenApp ? C.Helper->Open(Target) : C.Helper->Copy(Target));
		TestTrue(TEXT("Structured cause distinguishes clipboard/app failure from a client tool failure"),
			C.Journey->View().Failure == (OpenApp ? ENativeOnboardingFailure::OpenApp : ENativeOnboardingFailure::Copy)
			&& C.Journey->View().Status.ToString() == (OpenApp ? TEXT("The app could not be opened") : TEXT("The check could not be copied"))
			&& !C.Request.IsValid() && !C.Journey->View().bProjectVerified);
	}
	for (bool bRepeat : {false, true}) for (bool bComplete : {false, true})
	{
		FCase C; const auto Target = C.Journey->Target(); if (bRepeat) C.Helper->Copy(Target);
		C.bCopySucceeds = false; bool bReserved = false, bCompleted = false;
		C.AfterCopy = [&] { bReserved = C.Reserve(); if (bComplete && bReserved) bCompleted = C.Complete().IsValid(); };
		TestFalse(TEXT("Initial/repeat copy failure stays false when actual tool work advances during its effect"), C.Helper->Copy(Target));
		TestTrue(TEXT("Handoff failure cannot overwrite actual Running/Passed state or retire executing work"), bReserved
			&& C.Journey->View().Check == (bComplete ? ENativeOnboardingCheck::Passed : ENativeOnboardingCheck::Running)
			&& C.Journey->View().Failure == ENativeOnboardingFailure::None
			&& !C.Helper->CanRequest(Target) && (bComplete ? bCompleted : C.Complete().IsValid()) && C.Journey->View().bProjectVerified);
	}
	{
		FCase C; C.Helper->Copy(C.Journey->Target()); C.Reserve();
		TestFalse(TEXT("Generic successful output cannot masquerade as guided proof"), FGuidedStateTestAccess::Complete(C.Service, C.Request, FToolResult::Ok(TEXT("Connected; Lua succeeded"))).IsValid());
		TestTrue(TEXT("Missing fixed evidence paints failure with retry, never success"), C.Journey->View().Failure == ENativeOnboardingFailure::Check && C.Journey->View().Status.ToString() == TEXT("The check did not pass") && C.Journey->View().Check == ENativeOnboardingCheck::Failed && !C.Journey->View().bProjectVerified && C.Helper->CanRequest(C.Journey->Target()));
	}
	for (int32 Field = 0; Field < 4; ++Field)
	{
		FCase C; TestTrue(TEXT("Reconnect fixture first establishes actual owned-service proof"), C.Verify());
		if (Field == 0) C.Connection.ServerGeneration = FGuid::NewGuid();
		if (Field == 1) C.Connection.EditorInstanceId = FGuid::NewGuid();
		if (Field == 2) C.Connection.ConnectionNonce = FGuid::NewGuid();
		if (Field == 3) C.Connection.SessionId = FGuid::NewGuid().ToString(EGuidFormats::Digits); // Same stdio nonce, new HTTP session.
		TestFalse(TEXT("Changed server, editor, stdio process or HTTP session refuses Continue"), C.Helper->Continue(C.Journey->Target()));
		TestTrue(TEXT("Revalidation failure clears proof and offers a fresh connection check"), C.Journey->View().Step == ENativeOnboardingStep::Verify
			&& !C.Journey->View().bProjectVerified && C.Journey->View().Check == ENativeOnboardingCheck::Failed);
	}
	{
		FCase C; C.Verify(); C.Helper->Continue(C.Journey->Target()); C.Helper->Copy(C.Journey->Target());
		C.Connection.SessionId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		TestFalse(TEXT("A new HTTP session with the same stdio nonce cannot take over a pending first task"), C.Reserve());
		TestFalse(TEXT("Rejected first-task ownership never becomes task success"), C.Journey->View().bFirstTaskSucceeded);
	}
	{
		FCase A, B; const auto Old = A.Journey->Target();
		TestFalse(TEXT("Equal project, route and generation from another journey is rejected"), B.Helper->Copy(Old));
		TestEqual(TEXT("Foreign journey caused no handoff"), B.Copies, 0);
		A.Helper->Copy(Old); A.Journey->Back(Old);
		TestFalse(TEXT("Back retires a pending challenge at the actual service"), A.Reserve());
		TestFalse(TEXT("Retained old action cannot restart it"), A.Helper->Copy(Old));
		B.Helper->Copy(B.Journey->Target()); B.Journey->Skip(B.Journey->Target());
		TestFalse(TEXT("Skip retires the owned pending attempt"), B.Reserve());
		TestTrue(TEXT("Skipped check offers a connection-first recovery instead of first-task proof"), !B.Helper->CanRequest(B.Journey->Target()) && !B.Journey->View().bProjectVerified);
	}
	{
		FCase C; C.Helper->Copy(C.Journey->Target()); const FGuid Old = C.Challenge;
		FGuidedStateTestAccess::ExpireAt(C.Service, FPlatformTime::Seconds() + 121.0);
		TestTrue(TEXT("Finite service expiry reaches the live native state"), C.Journey->View().Check == ENativeOnboardingCheck::Expired && !C.Journey->View().bPending);
		TestTrue(TEXT("Retry creates a new one-use challenge"), C.Helper->Copy(C.Journey->Target()) && C.Challenge != Old);
		const auto Target = C.Journey->Target(); C.Helper->Shutdown();
		TestFalse(TEXT("Closing the view retires only its request"), C.Reserve());
		TestFalse(TEXT("Retained closed helper cannot copy or open"), C.Helper->Copy(Target) || C.Helper->Open(Target));
	}
	{
		FCase C; C.bCopySucceeds = false;
		TestFalse(TEXT("A failed clipboard handoff stays unsuccessful"), C.Helper->Copy(C.Journey->Target()));
		TestTrue(TEXT("Clipboard failure becomes actionable failure, not pending forever"), C.Journey->View().Check == ENativeOnboardingCheck::Failed && !C.Journey->View().bPending && !C.Journey->View().bProjectVerified);
		TestFalse(TEXT("Failed handoff also retires its service challenge"), C.Reserve());
	}
	{
		FCase C(true, ENativeOnboardingRoute::ClaudeCodeDesktop);
		TestTrue(TEXT("Supported exact-project draft handoff stays Waiting"), C.Helper->Open(C.Journey->Target())
			&& C.Opens == 1 && C.Copies == 0 && C.URL.StartsWith(TEXT("claude://code/new?"))
			&& C.Journey->View().Check == ENativeOnboardingCheck::Waiting && !C.Journey->View().bProjectVerified);
	}
	{
		FCase C(false); FNativeOnboardingVerificationIO NoEffects;
		C.Helper = FNativeOnboardingVerification::Create(C.Journey, true, MoveTemp(NoEffects));
		TestFalse(TEXT("Engaged empty fixture does not fall through to real server or clipboard"), C.Helper->Copy(C.Journey->Target()));
		TestTrue(TEXT("Missing Copy capability is explicit before any service admission"), !C.Helper->HasCopySupport()
			&& C.Journey->View().Check == ENativeOnboardingCheck::Idle && !C.Journey->View().bPending && !C.Journey->View().bProjectVerified);
	}
	{
		FCase C(false); FNativeOnboardingVerificationIO NoService; int32 ServiceAccesses = 0, Copies = 0;
		NoService.Copy = [&](const FString&) { ++Copies; return true; };
		NoService.GetService = [&]() -> TSharedPtr<FService> { ++ServiceAccesses; return nullptr; };
		C.Helper = FNativeOnboardingVerification::Create(C.Journey, true, MoveTemp(NoService));
		TestTrue(TEXT("The unavailable-service fixture has a checked copy implementation"), C.Helper->HasCopySupport());
		TestFalse(TEXT("A missing service prevents the handoff before Copy runs"), C.Helper->Copy(C.Journey->Target()));
		const auto View = C.Journey->View();
		TestEqual(TEXT("Missing-service admission calls its getter exactly once"), ServiceAccesses, 1);
		TestEqual(TEXT("Missing service prevents every clipboard effect"), Copies, 0);
		TestEqual(TEXT("Missing service sets the failed state"), int32(View.Check), int32(ENativeOnboardingCheck::Failed));
		TestFalse(TEXT("Missing service does not leave a pending attempt"), View.bPending);
		TestFalse(TEXT("Missing service cannot establish project verification"), View.bProjectVerified);
		TestEqual(TEXT("Missing service keeps the failure title separate from its reason"), View.Status.ToString(), FString(TEXT("The check could not start")));
		TestTrue(FString::Printf(TEXT("Service Detail identifies unavailability (actual: %s)"), *View.Detail.ToString()),
			View.Detail.ToString().Contains(TEXT("unavailable")));
	}
	for (const auto Route : {ENativeOnboardingRoute::ClaudeDesktopChat, ENativeOnboardingRoute::CopilotDesktop, ENativeOnboardingRoute::CopilotCLI,
		ENativeOnboardingRoute::AntigravityDesktop, ENativeOnboardingRoute::AntigravityCLI})
	{
		FManualCase C(Route); const auto Target = C.Journey->Target();
		TestTrue(TEXT("Manual route is useful immediately even with no service and no client-use proof"), C.Helper->CanRequest(Target)
			&& C.Journey->View().bCanContinue && C.ServiceAccesses == 0 && !C.Journey->View().bProjectVerified);
		TestTrue(TEXT("Copy has only an ephemeral clipboard result, with no pending/running/expiry state"), C.Helper->Copy(Target)
			&& C.Copies == 1 && C.ServiceAccesses == 0 && C.Journey->View().ManualCopy == ENativeOnboardingManualCopy::Copied
			&& C.Journey->View().Check == ENativeOnboardingCheck::Idle && !C.Journey->View().bPending
			&& !C.Journey->View().bProjectVerified && !C.Journey->View().bFirstTaskSucceeded);
		TestFalse(TEXT("Typed model fixture cannot bypass the unsupported guided capability"), FNativeOnboardingProofTestAccess::Publish(C.Journey, Target, Proof(Target)));
		TestFalse(TEXT("Manual route cannot silently open or submit to an app"), C.Helper->Open(Target));
		C.bCopySucceeds = false;
		TestFalse(TEXT("Manual clipboard failure is an honest failure"), C.Helper->Copy(Target));
		TestTrue(TEXT("Copy failure offers another manual copy without issuing a timed retry"), C.Journey->View().ManualCopy == ENativeOnboardingManualCopy::Failed
			&& C.Journey->View().Check == ENativeOnboardingCheck::Idle && C.Helper->CanRequest(Target));
		C.bCopySucceeds = true; TestTrue(TEXT("Manual copy can recover"), C.Helper->Copy(Target));
		TestTrue(TEXT("Continue in app defers setup without entering a fake first-task loop"), C.Helper->Continue(Target)
			&& C.Journey->View().bPaused && C.Journey->View().Step == ENativeOnboardingStep::Verify
			&& !C.Journey->View().bProjectVerified && !C.Journey->View().bFirstTaskSucceeded && C.ServiceAccesses == 0 && C.Opens == 0);
		TestFalse(TEXT("A retained manual action cannot use its old visit after Continue"), C.Helper->Copy(Target));
		C.Journey->Resume();
		TestTrue(TEXT("Resuming does not carry a copied result into the new visit"), C.Journey->View().ManualCopy == ENativeOnboardingManualCopy::Ready);
		TestTrue(TEXT("Skip manual check also defers instead of entering guided first-task recovery"), C.Journey->Skip(C.Journey->Target()) && C.Journey->View().bPaused
			&& C.Journey->View().Step == ENativeOnboardingStep::Verify);
		const auto Intent = C.Journey->SaveIntent(); C.Journey->RestoreIntent(Intent);
		TestTrue(TEXT("Restored intent starts with setup facts unknown and no clipboard/proof result"), C.Journey->View().Step == ENativeOnboardingStep::Connect
			&& C.Journey->View().ManualCopy == ENativeOnboardingManualCopy::Ready && !C.Journey->View().bProjectVerified && !C.Journey->View().bFirstTaskSucceeded);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingVerificationReentryTest, "NeoStack.NativeChat.Onboarding.VerificationReentry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeOnboardingVerificationReentryTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace NeoStackNativeChat::OnboardingTests;
	using namespace NeoStackGuidedCheck;
	using namespace OnboardingVerificationTests;
	{
		FCase C; bool bRetired = false; const auto Target = C.Journey->Target();
		const auto Listener = C.Journey->Changed.AddLambda([&]
		{
			if (!bRetired && C.Journey->View().bPending) { bRetired = true; FNativeOnboardingProofTestAccess::RetireCurrentOwner(C.Journey); }
		});
		TestFalse(TEXT("Begin's subscriber may retire the same-target owner before handoff"), C.Helper->Copy(Target));
		TestTrue(TEXT("Same target remains current but no retired challenge was copied"), bRetired && C.Journey->IsCurrent(Target) && C.Copies == 0 && !C.Journey->View().bPending);
		C.Journey->Changed.Remove(Listener);
	}
	{
		FCase C; C.Helper->Copy(C.Journey->Target()); C.Reserve(); const auto Target = C.Journey->Target(); bool bRetired = false;
		C.BeforeCurrent = [&] { if (!bRetired) { bRetired = true; FNativeOnboardingProofTestAccess::RetireCurrentOwner(C.Journey); } };
		// Fail goes directly to the owned status callback. Its admission predicate
		// clears the helper's Attempt while still returning true for this target.
		FGuidedStateTestAccess::Fail(C.Service, C.Request, TEXT("Owned failure"));
		TestTrue(TEXT("Status callback survives predicate-triggered same-target retirement without publishing stale state"), bRetired
			&& C.Journey->IsCurrent(Target) && C.Journey->View().Check == ENativeOnboardingCheck::Idle && !C.Journey->View().bPending && !C.Journey->View().bProjectVerified);
	}
	{
		FCase C; C.Helper->Copy(C.Journey->Target()); int32 Predicates = 0;
		C.BeforeCurrent = [&]
		{
			// First predicate admits the visible repeat action; the second guards
			// its actual effect. Retiring at that boundary must prevent stale copy.
			if (++Predicates == 2) FNativeOnboardingProofTestAccess::RetireCurrentOwner(C.Journey);
		};
		TestFalse(TEXT("Repeat copy refuses retirement during its final effect admission"), C.Helper->Copy(C.Journey->Target()));
		TestEqual(TEXT("No second clipboard effect for the retired challenge"), C.Copies, 1);
	}
	{
		FCase C; const auto Target = C.Journey->Target(); C.Helper->Copy(Target);
		C.bCopySucceeds = false;
		C.AfterCopy = [&] { FNativeOnboardingProofTestAccess::RetireCurrentOwner(C.Journey); };
		TestFalse(TEXT("Failed repeat completing after same-target owner retirement cannot publish stale feedback"), C.Helper->Copy(Target));
		TestTrue(TEXT("Retired owner remains idle without stale failure or success"), C.Journey->IsCurrent(Target)
			&& C.Journey->View().Check == ENativeOnboardingCheck::Idle && C.Journey->View().Detail.IsEmpty() && !C.Journey->View().bProjectVerified);
	}
	{
		FCase C; bool bNested = true;
		C.AfterCopy = [&] { bNested = C.Helper->Copy(C.Journey->Target()); };
		TestTrue(TEXT("An explicitly requested handoff may reenter safely"), C.Helper->Copy(C.Journey->Target()));
		TestTrue(TEXT("Reentry cannot recursively copy or issue another challenge"), !bNested && C.Copies == 1 && C.Journey->View().Check == ENativeOnboardingCheck::Waiting);
	}
	{
		FCase C; TestTrue(TEXT("Continue ownership fixture establishes service proof first"), C.Verify());
		int32 Predicates = 0; bool bReplaced = false;
		C.BeforeCurrent = [&]
		{
			if (++Predicates != 3) return;
			FNativeOnboardingProofTestAccess::RetireCurrentOwner(C.Journey);
			bReplaced = FNativeOnboardingProofTestAccess::Publish(C.Journey, C.Journey->Target(), Proof(C.Journey->Target()));
		};
		TestFalse(TEXT("Continue refuses a different proof owner installed during its final current-visit predicate"), C.Helper->Continue(C.Journey->Target()));
		TestTrue(TEXT("Replacement proof remains on Verify for its own explicit continuation"), bReplaced && C.Journey->View().Step == ENativeOnboardingStep::Verify);
	}
	{
		FCase C(false); TSharedPtr<SWidget> Widget;
		FNativeOnboardingActions A; A.IsCurrent = C.CurrentAttribute(); A.VerificationForTest = C.IO();
		A.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>();
		Widget = BuildNativeOnboarding(C.Journey, MoveTemp(A));
		C.BeforeCurrent = [&] { if (Widget) ShutdownNativeOnboarding(Widget.ToSharedRef()); };
		C.Journey->SetPersistenceNotice(FText::FromString(TEXT("Owned status refresh")));
		TestTrue(TEXT("Status refresh survives current-predicate teardown of the actual view and its action members"), !Widget->IsEnabled() && C.Copies == 0 && C.Opens == 0);
		C.BeforeCurrent = nullptr; ShutdownNativeOnboarding(Widget.ToSharedRef());
	}
	{
		FManualCase C(ENativeOnboardingRoute::CopilotCLI); const auto Target = C.Journey->Target(); int32 Predicates = 0;
		C.BeforeCurrent = [&] { if (++Predicates == 2) C.Helper->Shutdown(); };
		TestFalse(TEXT("Manual final effect admission refuses a helper closed by its current-owner predicate"), C.Helper->Copy(Target));
		TestTrue(TEXT("Retirement before manual copy has no effect or service access"), C.Copies == 0 && C.ServiceAccesses == 0
			&& C.Journey->View().ManualCopy == ENativeOnboardingManualCopy::Ready);
	}
	{
		FManualCase C(ENativeOnboardingRoute::AntigravityCLI); bool Nested = true;
		C.AfterCopy = [&] { Nested = C.Helper->Copy(C.Journey->Target()); };
		TestTrue(TEXT("Manual effect can reenter without recursive copying"), C.Helper->Copy(C.Journey->Target()) && !Nested && C.Copies == 1 && C.ServiceAccesses == 0);
		C.AfterCopy = [&] { C.Journey->Back(C.Journey->Target()); };
		TestFalse(TEXT("A manual effect completing after Back cannot publish into the new step"), C.Helper->Copy(C.Journey->Target()));
		TestTrue(TEXT("New step has no stale clipboard outcome or proof"), C.Journey->View().Step == ENativeOnboardingStep::Connect
			&& C.Journey->View().ManualCopy == ENativeOnboardingManualCopy::Ready && !C.Journey->View().bProjectVerified);
	}
	{
		FManualCase C(ENativeOnboardingRoute::ClaudeDesktopChat, false); TSharedPtr<SWidget> Widget;
		FNativeOnboardingActions A; A.IsCurrent = C.CurrentAttribute(); A.VerificationForTest = C.IO();
		A.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>(); Widget = BuildNativeOnboarding(C.Journey, MoveTemp(A));
		const auto Copy = Button(Widget.ToSharedRef(), TEXT("NativeOnboarding.ManualCheck"));
		TestTrue(TEXT("Actual manual page has no guided handoff or first-task recovery action"), Copy.IsValid()
			&& !Find(Widget.ToSharedRef(), TEXT("NativeOnboarding.Verify")) && !Find(Widget.ToSharedRef(), TEXT("NativeOnboarding.RestartCheck")));
		C.AfterCopy = [&] { ShutdownNativeOnboarding(Widget.ToSharedRef()); };
		if (Copy) { Copy->SimulateClick(); Copy->SimulateClick(); }
		TestTrue(TEXT("Retained actual button refuses another copy after reentrant page teardown"), C.Copies == 1 && C.ServiceAccesses == 0
			&& !Widget->IsEnabled() && C.Journey->View().ManualCopy == ENativeOnboardingManualCopy::Ready && !C.Journey->View().bProjectVerified);
		C.AfterCopy = nullptr; ShutdownNativeOnboarding(Widget.ToSharedRef());
	}
	return true;
}
#endif
