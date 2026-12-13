// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatFirstUseTestSupport.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFirstUseOwnership, "NeoStack.NativeChat.FirstUse.RoutesAndOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeFirstUseOwnership::RunTest(const FString&)
{
	using namespace NeoStackNativeChat; using namespace NeoStackNativeChat::FirstUseTests;
	// The Help destination must be measured before its offscreen text is painted.
	// Exercise bound-width changes using only real Slate prepass, without a window
	// or fabricated cached geometry; the renderer fixture still checks reachability.
	float GuideWidth = 272.f;
	const auto Guide = BuildNativeChatChoiceGuide({}, {}, TAttribute<float>::CreateLambda([&GuideWidth] { return GuideWidth; }));
	Guide->SlatePrepass(1.f);
	const float NarrowHeight = Guide->GetDesiredSize().Y;
	GuideWidth = 560.f; Guide->Invalidate(EInvalidateWidgetReason::Layout); Guide->SlatePrepass(1.f);
	TestTrue(TEXT("Known-width guide measures wrapped lines before first paint"), NarrowHeight > Guide->GetDesiredSize().Y + 16.f);
	GuideWidth = 272.f; Guide->Invalidate(EInvalidateWidgetReason::Layout); Guide->SlatePrepass(1.f);
	TestTrue(TEXT("Authoritative resize returns to the original wrapped height without paint feedback"), FMath::IsNearlyEqual(NarrowHeight, float(Guide->GetDesiredSize().Y)));
	FNativeChatBackgroundJobs Jobs;
	if (!TestTrue(TEXT("Owned synthetic readiness queue starts"), Jobs.Start(1, 4))) return false;
	const auto F = MakeShared<FFixture>(); F->Jobs = &Jobs; F->Initialize();
	const auto Widget = F->Build();
	auto Button = [&](FName Tag) { return StaticCastSharedPtr<SButton>(FirstUseTests::Find(Widget, Tag)); };
	auto Click = [&](FName Tag)
	{
		const auto Control = Button(Tag);
		if (!TestTrue(TEXT("Current first-use action exists: ") + Tag.ToString(), Control.IsValid())) return false;
		Control->SimulateClick(); Widget->SlatePrepass(); return true;
	};
	Widget->SlatePrepass();
	const auto OldStart = Button("NativeChat.FirstUse.Start");
	const auto OldHelp = Button("NativeChat.FirstUse.Help");
	if (!TestTrue(TEXT("Welcome has one start, skip and optional help"), OldStart && OldHelp
		&& Button("NativeChat.FirstUse.Skip") && !FirstUseTests::Find(Widget, "NativeTutorial.Overview"))) return false;
	TestFalse(TEXT("Welcome does not present a flat route chooser"), FirstUseTests::Find(Widget, "NativeChat.FirstUse.Native").IsValid());
	TestEqual(TEXT("Viewing welcome reads no agents or app setup"), F->Reads + F->Menus + F->AppRoutes + F->ConnectionSteps, 0);
	if (!Click("NativeChat.FirstUse.Skip")) return false;
	TestTrue(TEXT("Skip preserves a resumable paused journey"), F->Journey->View().bPaused && Button("NativeChat.FirstUse.Resume") && Button("NativeChat.FirstUse.NativeRoute"));
	if (!Click("NativeChat.FirstUse.Resume")) return false;
	TestTrue(TEXT("Resume embeds the actual guided onboarding page"), FirstUseTests::Find(Widget, "NativeOnboarding.Journey") && !F->Journey->View().bPaused);
	TestEqual(TEXT("Deterministic fixture retains exact intended project"), F->Journey->Target().Project.CanonicalProject, FString(TEXT("C:/OwnedFirstUseProject")));
	TestTrue(TEXT("Empty installation observations do not invent a found app"), F->Journey->InstalledChoices().IsEmpty());
	OldHelp->SimulateClick(); OldStart->SimulateClick();
	TestTrue(TEXT("Retained welcome actions cannot replace the active journey"), FirstUseTests::Find(Widget, "NativeOnboarding.Journey").IsValid());
	if (!Click("NativeOnboarding.Later") || !Click("NativeChat.FirstUse.Help")) return false;
	TestTrue(TEXT("Help combines reusable tutorials and choice guidance"), FirstUseTests::Find(Widget, "NativeSettings.Content.Help")
		&& FirstUseTests::Find(Widget, "NativeTutorial.Overview") && FirstUseTests::Find(Widget, "NativeTutorial.ClaudeCode") && FirstUseTests::Find(Widget, "NativeSettings.Client.Choices"));
	TestEqual(TEXT("Help requests no app handoff, agent lookup or setup"), F->ExternalOpens + F->Reads + F->Starts + F->Setups, 0);
	const auto App = Button("NativeChat.FirstUse.App");
	if (!Click("NativeChat.FirstUse.App")) return false;
	if (!TestTrue(TEXT("Manage connections opens the existing settings shell"), F->Shell.IsValid())) return false;
	TestEqual(TEXT("Manage connections routes to actual app controls"), NativeChatSettingsSectionForTest(F->Shell.ToSharedRef()), FName("MCP"));
	TestTrue(TEXT("Only the synthetic owned readiness panel was created"), F->Connections.IsValid());
	F->CloseSettings();
	if (!Click("NativeChat.FirstUse.Back")) return false;
	App->SimulateClick();
	TestEqual(TEXT("Leaving Help retires its retained manage action"), F->AppRoutes, 1);
	if (!Click("NativeChat.FirstUse.Start")) return false;
	if (!Click("NativeOnboarding.FindSetup") || !Click("NativeOnboarding.ShowAlternatives") || !Click("NativeOnboarding.Route.0")) return false;
	TestFalse(TEXT("Selecting a route first explains it before committing"), F->Journey->View().bHasRoute);
	if (!Click("NativeOnboarding.ChooseContinue")) return false;
	TestTrue(TEXT("Explicit continue chooses native chat without starting a session"), F->Journey->View().Route == ENativeOnboardingRoute::NativeChat
		&& F->Journey->View().Step == ENativeOnboardingStep::Connect && F->Starts == 0);
	if (!Click("NativeOnboarding.NativeChat")) return false;
	const auto Native = StaticCastSharedPtr<SComboButton>(FirstUseTests::Find(Widget, "NativeChat.FirstUse.Native"));
	if (!TestTrue(TEXT("Native route exposes the existing agent combo"), Native.IsValid())) return false;
	// UE SMenuAnchor invokes the real content delegate before looking for a
	// parent window. This CPU check makes no popup/geometry claim; RHI routes keys.
	Native->SetIsOpen(true, false);
	if (!TestTrue(TEXT("Actual combo callback receives current visit admission"), F->LastMenu && F->LastMenuVisit.Get())) return false;
	const auto Local = MenuAction(F->LastMenu.ToSharedRef(), TEXT("Local & BYOK Chat"));
	const auto OldCloud = MenuAction(F->LastMenu.ToSharedRef(), TEXT("NeoStack Cloud"));
	TestTrue(TEXT("Ready and setup-needed agents remain actionable"), Local.CanExecute() && OldCloud.CanExecute());
	Local.Execute();
	if (!TestTrue(TEXT("Exact setup intent opens settings"), F->Shell.IsValid())) return false;
	TestEqual(TEXT("BYOK target routes to existing provider section"), NativeChatSettingsSectionForTest(F->Shell.ToSharedRef()), FName("Providers"));
	TestEqual(TEXT("Setup retains exact agent without starting"), F->Intent->GetView().AgentName, FString(TEXT("Local & BYOK Chat")));
	TestEqual(TEXT("Setup never silently starts"), F->Starts, 0);
	F->Intent->Cancel(); F->CloseSettings();
	if (!Click("NativeChat.FirstUse.Back")) return false;
	const int32 BeforeReads = F->Reads, BeforeMenus = F->Menus, BeforeSetups = F->Setups;
	Local.ExecuteAction.ExecuteIfBound(); OldCloud.ExecuteAction.ExecuteIfBound(); Native->SetIsOpen(true, false);
	TestFalse(TEXT("Leaving native choice retires its exact menu origin"), OldCloud.CanExecute());
	TestTrue(TEXT("Old menu/combo cannot read config or reopen setup on a different page"), F->Reads == BeforeReads && F->Menus == BeforeMenus && F->Setups == BeforeSetups);
	if (!Click("NativeOnboarding.NativeChat")) return false;
	const auto CurrentNative = StaticCastSharedPtr<SComboButton>(FirstUseTests::Find(Widget, "NativeChat.FirstUse.Native"));
	if (!TestTrue(TEXT("Returning constructs a new native visit"), CurrentNative && CurrentNative != Native)) return false;
	CurrentNative->SetIsOpen(true, false);
	const auto Cloud = MenuAction(F->LastMenu.ToSharedRef(), TEXT("NeoStack Cloud"));
	TestFalse(TEXT("Returning never revives the previous menu"), OldCloud.CanExecute());
	F->State.bHasSession = true;
	const int32 PriorReads = F->Reads;
	Cloud.ExecuteAction.ExecuteIfBound(); Widget->SlatePrepass();
	TestFalse(TEXT("Current/resumed empty chat owns the screen"), Widget->GetVisibility().IsVisible());
	TestFalse(TEXT("Active chat disables even this visit's retained menu"), Cloud.CanExecute());
	TestEqual(TEXT("Stale session actions refuse before configuration lookup"), F->Reads, PriorReads);
	F->State.bHasSession = false;
	Cloud.Execute();
	TestEqual(TEXT("Explicit ready-agent action starts exactly that agent"), F->StartedAgent, FString(TEXT("NeoStack Cloud")));
	TestEqual(TEXT("Native session starts once"), F->Starts, 1);
	F->State.bHasSession = false; F->Stop();
	App->SimulateClick(); Cloud.ExecuteAction.ExecuteIfBound();
	TestTrue(TEXT("Stopped owner cannot reopen setup or start another agent"), F->AppRoutes == 1 && F->Starts == 1);
	TestEqual(TEXT("Navigation never performs verification/tasks or external launches"), F->Verifications + F->Tasks + F->ExternalOpens + F->ConnectionSteps, 0);

	const auto Released = MakeShared<FFixture>(); Released->Initialize();
	TSharedPtr<SWidget> Disposable = Released->Build(); Disposable->SlatePrepass();
	const auto RetainedStart = StaticCastSharedPtr<SButton>(FirstUseTests::Find(Disposable.ToSharedRef(), "NativeChat.FirstUse.Start"));
	const auto RetainedHelp = StaticCastSharedPtr<SButton>(FirstUseTests::Find(Disposable.ToSharedRef(), "NativeChat.FirstUse.Help"));
	if (!TestTrue(TEXT("Welcome children can be retained for destruction check"), RetainedStart && RetainedHelp)) return false;
	RetainedHelp->SimulateClick();
	const auto RetainedApp = StaticCastSharedPtr<SButton>(FirstUseTests::Find(Disposable.ToSharedRef(), "NativeChat.FirstUse.App"));
	if (!TestTrue(TEXT("Help manage control exists before destruction"), RetainedApp.IsValid())) return false;
	Disposable.Reset();
	RetainedStart->SlatePrepass(); RetainedHelp->SlatePrepass(); RetainedApp->SlatePrepass();
	RetainedStart->SimulateClick(); RetainedHelp->SimulateClick(); RetainedApp->SimulateClick();
	TestEqual(TEXT("Destroyed owner cannot reopen settings through retained children"), Released->AppRoutes, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFirstUseVisibility, "NeoStack.NativeChat.FirstUse.Visibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeFirstUseVisibility::RunTest(const FString&)
{
	using namespace NeoStackNativeChat; using namespace NeoStackNativeChat::FirstUseTests;
	FNativeChatFirstUseState State;
	TestTrue(TEXT("Fresh settled empty chat has a front door"), ShouldShowNativeChatFirstUse(State));
	for (bool FNativeChatFirstUseState::* Flag : {&FNativeChatFirstUseState::bHasSession, &FNativeChatFirstUseState::bHasRows,
		&FNativeChatFirstUseState::bDemo, &FNativeChatFirstUseState::bLoading, &FNativeChatFirstUseState::bLoadFailed,
		&FNativeChatFirstUseState::bStored, &FNativeChatFirstUseState::bStopped})
	{
		State.*Flag = true; TestFalse(TEXT("Existing/loading/failed/stored/stopped content suppresses the first-use route"), ShouldShowNativeChatFirstUse(State)); State.*Flag = false;
	}
	State.bWorkspaceActive = false;
	TestFalse(TEXT("Hidden workspace cannot retain an active first-use action"), ShouldShowNativeChatFirstUse(State));
	return true;
}
#endif
