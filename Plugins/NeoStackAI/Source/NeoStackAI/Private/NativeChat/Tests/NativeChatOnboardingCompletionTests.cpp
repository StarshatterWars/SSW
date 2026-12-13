// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatOnboardingVerificationTestSupport.h"
#include "Framework/Application/SlateApplication.h"
#include "NativeChat/NativeChatFirstUse.h"
#include "Widgets/SNullWidget.h"
#include "Misc/AutomationTest.h"

namespace NeoStackNativeChat::OnboardingCompletionTests
{
template <typename TCase>
TSharedRef<SWidget> View(TCase& Case, int32& Returns, bool bCompletedCallback = false)
{
	FNativeOnboardingActions A; A.IsCurrent = Case.CurrentAttribute(); A.VerificationForTest = Case.IO();
	A.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>();
	A.ReturnLater = FSimpleDelegate::CreateLambda([&Returns] { ++Returns; });
	if (bCompletedCallback) A.Completed = FSimpleDelegate::CreateLambda([&Returns] { ++Returns; });
	return BuildNativeOnboarding(Case.Journey, MoveTemp(A));
}
bool Click(FAutomationTestBase& Test, const TSharedRef<SWidget>& Root, FName Tag)
{
	const auto Action = OnboardingTests::Button(Root, Tag);
	if (!Test.TestTrue(TEXT("The current action is visible and enabled"), Action && Action->IsEnabled())) return false;
	Action->SimulateClick(); return true;
}
bool CompleteTask(FAutomationTestBase& Test, OnboardingVerificationTests::FCase& Case, const TSharedRef<SWidget>& Root)
{
	if (!Click(Test, Root, TEXT("NativeOnboarding.Verify"))) return false;
	if (!Test.TestTrue(TEXT("The view observes actual owned service verification"), Case.Reserve() && Case.Complete().IsValid() && Case.Journey->View().bProjectVerified)) return false;
	if (!Click(Test, Root, TEXT("NativeOnboarding.Continue"))) return false;
	if (!Click(Test, Root, TEXT("NativeOnboarding.FirstTask"))) return false;
	return Test.TestTrue(TEXT("The separate owned inspection completes the actual first task"), Case.Operation == NeoStackGuidedCheck::EOperation::InspectOpenLevel
		&& Case.Reserve() && Case.Complete().IsValid() && Case.Journey->View().bFirstTaskSucceeded);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingCompletionActions, "NeoStack.NativeChat.Onboarding.CompletionActions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeOnboardingCompletionActions::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace OnboardingCompletionTests;
	using namespace OnboardingVerificationTests;
	using namespace OnboardingTests;
	if (!TestTrue(TEXT("The owned native widget fixture has Slate"), FSlateApplication::IsInitialized())) return false;
	for (bool CompletedCallback : {false, true})
	for (const auto Route : {ENativeOnboardingRoute::ClaudeCodeDesktop, ENativeOnboardingRoute::ClaudeCodeCLI,
		ENativeOnboardingRoute::CodexDesktop, ENativeOnboardingRoute::CodexCLI})
	{
		FCase Case(false, Route); int32 Returns = 0; const auto Root = View(Case, Returns, CompletedCallback);
		if (CompleteTask(*this, Case, Root))
		{
			const auto Done = Button(Root, TEXT("NativeOnboarding.Done"));
			TestTrue(TEXT("Successful inspection hides all obsolete handoff instructions"),
				!Find(Root, TEXT("NativeOnboarding.Prompt")) && !Find(Root, TEXT("NativeOnboarding.HostInstruction"))
				&& !Find(Root, TEXT("NativeOnboarding.Handoffs")) && !Find(Root, TEXT("NativeOnboarding.Consent")));
			const auto Target = Case.Journey->Target();
			if (Click(*this, Root, TEXT("NativeOnboarding.Done")))
			{
				TestEqual(TEXT("Done navigates exactly once after the successful task"), Returns, 1);
				TestTrue(TEXT("Done pauses the exact successor without persisting live readiness"), Case.Journey->View().bPaused
					&& Case.Journey->Target().Generation == Target.Generation + 1 && !Case.Journey->View().bProjectVerified);
				Done->SimulateClick(); TestEqual(TEXT("A retained Done cannot repeat navigation"), Returns, 1);
				Case.Journey->Resume();
				TestTrue(TEXT("Return to First task requires a new check"), Case.Journey->View().Step == ENativeOnboardingStep::FirstTask
					&& !Case.Journey->View().bFirstTaskSucceeded && !Find(Root, TEXT("NativeOnboarding.Done")));
				Done->SimulateClick(); TestEqual(TEXT("The prior visit cannot finish the resumed journey"), Returns, 1);
			}
		}
		ShutdownNativeOnboarding(Root);
	}
	// Use the real enclosing first-use host and actual owned service. Completing
	// the same route is visibly different from deferring, but never restored.
	{
		FCase Case(false, ENativeOnboardingRoute::ClaudeCodeCLI); FNativeOnboardingActions A;
		A.VerificationForTest = Case.IO(); A.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>();
		auto BuildFront = [&] { return BuildNativeChatFirstUse(Case.CurrentAttribute(), 320.f,
			[](TAttribute<bool>) -> TSharedRef<SWidget> { return SNullWidget::NullWidget; }, {}, Case.Journey, A); };
		const auto Front = BuildFront();
		if (Click(*this, Front, TEXT("NativeChat.FirstUse.Resume")) && CompleteTask(*this, Case, Front)
			&& Click(*this, Front, TEXT("NativeOnboarding.Done")))
		{
			TestTrue(TEXT("Real Done shows a completed visit with useful native/help actions, without Resume setup"),
				Find(Front, TEXT("NativeChat.FirstUse.Completed")) && !Find(Front, TEXT("NativeChat.FirstUse.Resume"))
				&& Button(Front, TEXT("NativeChat.FirstUse.NativeRoute")) && Button(Front, TEXT("NativeChat.FirstUse.Help")));
			const auto Heading = StaticCastSharedPtr<STextBlock>(Find(Front, TEXT("NativeChat.Design.Heading.Title")));
			TestTrue(TEXT("Completion leads back to the exact chosen app as instruction, not a fabricated opener"), Heading
				&& Heading->GetText().ToString() == TEXT("Continue in ") + DescribeNativeOnboardingRoute(Case.Journey->Target().Route).Name.ToString()
				&& !Find(Front, TEXT("NativeOnboarding.OpenCheck")));
			Click(*this, Front, TEXT("NativeChat.FirstUse.NativeRoute")); Click(*this, Front, TEXT("NativeChat.FirstUse.Back"));
			TestTrue(TEXT("Local navigation back retains the historical completed visit"), Find(Front, TEXT("NativeChat.FirstUse.Completed")).IsValid());
			TestFalse(TEXT("Completed presentation does not retain live project proof"), Case.Journey->View().bProjectVerified);
		}
		ShutdownNativeChatFirstUse(Front);
		const auto Reopened = BuildFront();
		TestTrue(TEXT("A reopened host restores intent only and requires a fresh check"), !Find(Reopened, TEXT("NativeChat.FirstUse.Completed"))
			&& Button(Reopened, TEXT("NativeChat.FirstUse.Resume")) && !Case.Journey->View().bFirstTaskSucceeded);
		ShutdownNativeChatFirstUse(Reopened);
	}
	// All navigation-producing pause actions must survive synchronous broadcast
	// reentry. Exercise both broadcasts, and the supplied current-owner predicate.
	for (int32 Action = 0; Action < 3; ++Action)
	for (int32 Reentry = 0; Reentry < 5; ++Reentry)
	{
		FCase Guided(false); FManualCase Manual(ENativeOnboardingRoute::ClaudeDesktopChat, false);
		int32 Returns = 0;
		const auto Journey = Action == 2 ? Guided.Journey : Manual.Journey;
		const auto Root = Action == 2 ? View(Guided, Returns, true) : View(Manual, Returns);
		if (Action == 2 && !CompleteTask(*this, Guided, Root)) { ShutdownNativeOnboarding(Root); continue; }
		const FName Tag = Action == 0 ? FName(TEXT("NativeOnboarding.ContinueInApp"))
			: Action == 1 ? FName(TEXT("NativeOnboarding.Later")) : FName(TEXT("NativeOnboarding.Done"));
		const auto Retained = Button(Root, Tag); bool Fired = false;
		auto Reenter = [&]
		{
			if (Fired || !Journey->View().bPaused) return; Fired = true;
			if (Reentry == 0 || Reentry == 3) ShutdownNativeOnboarding(Root);
			else { Journey->Resume(); if (Reentry == 2) Journey->Pause(Journey->Target()); }
		};
		FDelegateHandle IntentHandle, ChangeHandle;
		if (Reentry < 2) IntentHandle = Journey->IntentChanged.AddLambda([&](const FNativeOnboardingResume&) { Reenter(); });
		else if (Reentry == 2) ChangeHandle = Journey->Changed.AddLambda(Reenter);
		else if (Action == 2) Guided.BeforeCurrent = Reenter;
		else Manual.BeforeCurrent = Reenter;
		Click(*this, Root, Tag);
		TestTrue(TEXT("The supplied pause subscriber or owner predicate actually reentered"), Fired);
		TestEqual(TEXT("Retired or newer visits never receive the old navigation callback"), Returns, 0);
		if (Retained) Retained->SimulateClick();
		TestEqual(TEXT("The retained old action remains inert after reentry"), Returns, 0);
		Journey->IntentChanged.Remove(IntentHandle); Journey->Changed.Remove(ChangeHandle);
		Guided.BeforeCurrent = nullptr; Manual.BeforeCurrent = nullptr;
		ShutdownNativeOnboarding(Root);
	}
	return true;
}
#endif
