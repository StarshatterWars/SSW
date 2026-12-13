// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatOnboardingTestSupport.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "NativeChat/NativeChatFirstUse.h"
#include "NativeChat/NativeChatSettings.h"
#include "Widgets/SNullWidget.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingEvidence, "NeoStack.NativeChat.Onboarding.ReadinessAndEvidence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeOnboardingEvidence::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace NeoStackNativeChat::OnboardingTests;
	using namespace NeoStackClientReadiness;
	const auto J = CreateNativeOnboardingJourney(Key()); const auto Initial = J->Target();
	auto Desktop = Found(Initial, ENativeOnboardingRoute::ClaudeDesktopChat);
	int32 Publications = 0; J->Changed.AddLambda([&] { ++Publications; });
	TestTrue(TEXT("Observed desktop files publish to the chooser"), J->ObserveAvailableInstallation(Desktop) && Publications == 1);
	TestTrue(TEXT("One Claude desktop installation offers distinct Chat and Code experiences"), J->InstalledChoices().Contains(ENativeOnboardingRoute::ClaudeDesktopChat) && J->InstalledChoices().Contains(ENativeOnboardingRoute::ClaudeCodeDesktop));
	TestFalse(TEXT("Desktop observation does not invent CLI installation"), J->InstalledChoices().Contains(ENativeOnboardingRoute::ClaudeCodeCLI));
	TestTrue(TEXT("Choose exact project route"), J->Choose(ENativeOnboardingRoute::CodexDesktop, Initial)); const auto T = J->Target();
	auto S = Found(T, T.Route); S.Registration = ERegistrationEvidence::Configured; S.Connection = EConnectionEvidence::VerifiedProject;
	TestTrue(TEXT("Current file observation admitted"), J->ObserveReadiness(T, S));
	TestTrue(TEXT("Unknown account stays unknown"), J->View().Authentication == EAuthEvidence::Unknown);
	TestFalse(TEXT("File/registration/reachability flags never manufacture selected-client tool proof"), J->View().bProjectVerified || J->View().bSetupPrepared);
	auto R = Ready(); R.bSkillsReady = false; J->ObserveSetup(T, R, false);
	TestFalse(TEXT("Incomplete required skill is not prepared"), J->View().bCanContinue);
	R = Ready(); J->ObserveSetup(T, R, true); TestFalse(TEXT("Pending local operation cannot advance"), J->View().bCanContinue);
	J->ObserveSetup(T, R, false); TestTrue(TEXT("Exact local receipt allows host verification step"), J->View().bSetupPrepared && J->View().bCanContinue);
	TestFalse(TEXT("Local receipt is not actual project use"), J->View().bProjectVerified);
	J->Continue(T); const auto Verify = J->Target();
	auto WrongProof = Proof(Verify); WrongProof.Connection.CanonicalProject = TEXT("C:/other");
	TestFalse(TEXT("Different project's typed result cannot verify"), FNativeOnboardingProofTestAccess::Publish(J, Verify, WrongProof));
	WrongProof = Proof(Verify); WrongProof.Connection.ClientName = TEXT("client\t");
	TestFalse(TEXT("Control-bearing proof rejected"), FNativeOnboardingProofTestAccess::Publish(J, Verify, WrongProof));
	WrongProof = Proof(Verify); WrongProof.Checks.bAssetReadAvailable = false;
	TestFalse(TEXT("A false actual Lua check cannot verify"), FNativeOnboardingProofTestAccess::Publish(J, Verify, WrongProof));
	const auto Verified = Proof(Verify);
	TestTrue(TEXT("Exact armed typed result verifies this project"), FNativeOnboardingProofTestAccess::Publish(J, Verify, Verified));
	TestTrue(TEXT("Verify can now advance"), J->Continue(Verify)); const auto Task = J->Target();
	auto TaskProof = Proof(Task, NeoStackGuidedCheck::EOperation::InspectOpenLevel, Verified.Connection);
	WrongProof = TaskProof; WrongProof.Connection.EditorInstanceId = FGuid::NewGuid();
	TestFalse(TEXT("Other editor cannot complete first task"), FNativeOnboardingProofTestAccess::Publish(J, Task, WrongProof));
	WrongProof = TaskProof; WrongProof.Connection.SessionId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	TestFalse(TEXT("Same stdio nonce with new HTTP session cannot complete first task"), FNativeOnboardingProofTestAccess::Publish(J, Task, WrongProof));
	TestTrue(TEXT("Exact same-connection empty-level inspection completes task"), FNativeOnboardingProofTestAccess::Publish(J, Task, TaskProof));
	R.Installation.State = NeoStackClientConnectionInstall::EState::RecoveryRequired; J->ObserveSetup(Task, R, false);
	TestTrue(TEXT("Later failed setup invalidates prior success and exposes recovery"), J->View().bNeedsRecovery && !J->View().bProjectVerified && !J->View().bFirstTaskSucceeded);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingVisit, "NeoStack.NativeChat.Onboarding.ExactVisit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeOnboardingVisit::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace NeoStackNativeChat::OnboardingTests;
	using namespace NeoStackClientReadiness;
	const auto J = CreateNativeOnboardingJourney(Key()); J->Choose(ENativeOnboardingRoute::CodexDesktop, J->Target()); const auto A = J->Target();
	J->Back(A); J->Choose(ENativeOnboardingRoute::ClaudeCodeDesktop, J->Target()); const auto B = J->Target();
	J->Back(B); J->Choose(ENativeOnboardingRoute::CodexDesktop, J->Target()); const auto Again = J->Target();
	TestFalse(TEXT("A-B-A cannot revive setup from first visit"), J->ObserveSetup(A, Ready(), false));
	TestFalse(TEXT("A-B-A cannot revive old file observation"), J->ObserveReadiness(A, Found(A, A.Route)));
	TestFalse(TEXT("A-B-A cannot revive old successful tool result"), FNativeOnboardingProofTestAccess::Publish(J, A, Proof(A)));
	auto Wrong = Again; ++Wrong.Project.ConfigurationRevision; TestFalse(TEXT("Project revision participates in target identity"), J->IsCurrent(Wrong));
	Wrong = Again; Wrong.Project.CanonicalProject.ToLowerInline(); TestFalse(TEXT("Exact project identity is not FString case-insensitive equality"), J->IsCurrent(Wrong));
	auto Latest = Found(Again, Again.Route); Latest.Generation = 5; J->ObserveReadiness(Again, Latest);
	Latest.Generation = 4; TestFalse(TEXT("Older same-operation readiness rejected"), J->ObserveReadiness(Again, Latest));
	Latest.Generation = 6; Latest.Key.Surface = ESurface::CLI; TestFalse(TEXT("Desktop target cannot accept CLI discovery"), J->ObserveReadiness(Again, Latest));
	TestTrue(TEXT("Current visit can prepare normally"), J->ObserveSetup(Again, Ready(), false));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingResumeTest, "NeoStack.NativeChat.Onboarding.ResumeAndRoutes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeOnboardingResumeTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace NeoStackNativeChat::OnboardingTests;
	using namespace NeoStackClientReadiness;
	const auto J = CreateNativeOnboardingJourney(Key());
	for (uint8 I = 0; I < static_cast<uint8>(ENativeOnboardingRoute::Count); ++I)
	{
		const auto R = DescribeNativeOnboardingRoute(static_cast<ENativeOnboardingRoute>(I));
		TestTrue(TEXT("Every supported choice explains where/account/host steps"), !R.Name.IsEmpty() && !R.Description.IsEmpty() && !R.Where.IsEmpty() && !R.Account.IsEmpty() && !R.HostStep.IsEmpty());
	}
	J->Choose(ENativeOnboardingRoute::ClaudeCodeDesktop, J->Target());
	TestTrue(TEXT("Claude GUI Code discovers desktop, never requires separate CLI"), NativeOnboardingDiscoveryKey(J->Target()).Surface == ESurface::Desktop);
	J->Skip(J->Target()); J->Skip(J->Target());
	TestTrue(TEXT("Skip reaches useful first-task instructions without faking prior steps"), J->View().Step == ENativeOnboardingStep::FirstTask && !J->View().bSetupPrepared && !J->View().bProjectVerified);
	const auto BeforePause = J->Target(); J->Pause(BeforePause); J->Resume();
	TestTrue(TEXT("Resume keeps intended route and retires old callbacks"), !J->View().bPaused && J->View().Route == ENativeOnboardingRoute::ClaudeCodeDesktop && !J->IsCurrent(BeforePause));
	const auto Saved = J->SaveIntent(); J->RestoreIntent(Saved);
	TestTrue(TEXT("Persisted navigation intent rechecks setup, not persisted success"), J->View().Step == ENativeOnboardingStep::Connect && !J->View().bProjectVerified);
	J->Choose(ENativeOnboardingRoute::ClaudeDesktopChat, J->Target()); NeoStackClaudeDesktop::FResult Package; Package.bPackageVerified = true;
	J->ObserveDesktopPackage(J->Target(), Package, false);
	TestTrue(TEXT("MCPB package preparation is explicitly distinct from Claude installation or tool use"), J->View().bSetupPrepared && !J->View().bProjectVerified && J->View().Detail.ToString().Contains(TEXT("approve")));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingActionsTest, "NeoStack.NativeChat.Onboarding.RetainedActions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeOnboardingActionsTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace NeoStackNativeChat::OnboardingTests;
	using namespace NeoStackClientReadiness;
	const auto J = CreateNativeOnboardingJourney(Key()); bool Current = true; int32 Builds = 0, Stops = 0, Native = 0;
	FNativeClientGuidance LastGuidance;
	FNativeOnboardingActions A; A.InstallationsForTest = TArray<FSnapshot>{Found(J->Target(), ENativeOnboardingRoute::CodexDesktop)};
	A.IsCurrent = TAttribute<bool>::CreateLambda([&] { return Current; }); A.UseNativeChat = FSimpleDelegate::CreateLambda([&] { ++Native; });
	A.ConnectionStepForTest = [&](const FNativeOnboardingTarget&, FNativeClientGuidance G) -> TSharedRef<SWidget>
	{ ++Builds; LastGuidance = MoveTemp(G); return SNew(STextBlock).Text(FText::FromString(TEXT("Owned setup fixture"))); };
	A.StopConnectionStepForTest = [&](const TSharedRef<SWidget>&) { ++Stops; };
	const auto W = BuildNativeOnboarding(J, MoveTemp(A)); W->SlatePrepass();
	TestEqual(TEXT("Viewing Choose does not construct setup"), Builds, 0);
	TestTrue(TEXT("Choose has one defer action using the stable Later tag"), Find(W, TEXT("NativeOnboarding.Later")).IsValid() && !Find(W, TEXT("NativeOnboarding.Skip")).IsValid());
	const auto Unsure = StaticCastSharedPtr<SCheckBox>(Find(W, TEXT("NativeOnboarding.Situation.3")));
	const auto HaveApp = StaticCastSharedPtr<SCheckBox>(Find(W, TEXT("NativeOnboarding.Situation.0")));
	if (!TestTrue(TEXT("Situation choices expose native checked state"), Unsure && HaveApp)) return false;
	TestTrue(TEXT("Default uncertain situation is visibly selected"), Unsure->GetCheckedState() == ECheckBoxState::Checked);
	HaveApp->ToggleCheckedState(); W->SlatePrepass();
	TestTrue(TEXT("Selecting a situation updates exactly one checked choice"), J->View().Situation == ENativeOnboardingSituation::InstalledApp && HaveApp->GetCheckedState() == ECheckBoxState::Checked && Unsure->GetCheckedState() == ECheckBoxState::Unchecked);
	TestFalse(TEXT("Welcome asks only about situation before exposing routes"), Find(W, TEXT("NativeOnboarding.Route.4")).IsValid());
	Button(W, TEXT("NativeOnboarding.FindSetup"))->SimulateClick();
	TestTrue(TEXT("Injected observed installation produces a useful recommendation"), StaticCastSharedPtr<STextBlock>(Find(W, TEXT("NativeOnboarding.Recommendation")))->GetText().ToString().Contains(TEXT("Codex app")));
	TestFalse(TEXT("Recommendation is not duplicated as a route list"), Find(W, TEXT("NativeOnboarding.Route.4")).IsValid());
	Button(W, TEXT("NativeOnboarding.ShowAlternatives"))->SimulateClick();
	const auto FamilyPicker = StaticCastSharedPtr<SComboBox<FName>>(Find(W, TEXT("NativeOnboarding.Family")));
	if (!TestTrue(TEXT("Alternatives starts with the detected family"), FamilyPicker && FamilyPicker->GetSelectedItem() == TEXT("Codex"))) return false;
	int32 TotalChoices = 0;
	for (const FName Family : {FName(TEXT("Claude")), FName(TEXT("Codex")), FName(TEXT("Copilot")), FName(TEXT("Antigravity")), FName(TEXT("NeoStack"))})
	{
		FamilyPicker->SetSelectedItem(Family); int32 VisibleChoices = 0;
		for (uint8 I = 0; I < static_cast<uint8>(ENativeOnboardingRoute::Count); ++I)
			if (Find(W, *FString::Printf(TEXT("NativeOnboarding.Route.%d"), I))) ++VisibleChoices;
		TestTrue(TEXT("Each family has one to three interface choices"), VisibleChoices > 0 && VisibleChoices <= 3);
		TotalChoices += VisibleChoices;
	}
	TestEqual(TEXT("Every supported route remains reachable through its family"), TotalChoices, static_cast<int32>(ENativeOnboardingRoute::Count));
	FamilyPicker->SetSelectedItem(TEXT("Codex"));
	const auto RetainedCodex = Button(W, TEXT("NativeOnboarding.Route.4"));
	FamilyPicker->SetSelectedItem(TEXT("Claude"));
	RetainedCodex->SimulateClick();
	TestFalse(TEXT("Retained hidden-family card cannot select a route"), Find(W, TEXT("NativeOnboarding.ChooseContinue")).IsValid());
	Button(W, TEXT("NativeOnboarding.Route.1"))->SimulateClick(); W->SlatePrepass();
	const auto OldContinue = Button(W, TEXT("NativeOnboarding.ChooseContinue"));
	if (!TestTrue(TEXT("Selecting an app opens review with one footer Back"), OldContinue && Button(W, TEXT("NativeOnboarding.BackToWelcome")) && !Find(W, TEXT("NativeOnboarding.ChangeApp")))) return false;
	TestTrue(TEXT("Local review hides the choices and preamble without committing a route"), !Find(W, TEXT("NativeOnboarding.Route.4")) && !Find(W, TEXT("NativeOnboarding.Recommendation")) && !J->View().bHasRoute && Builds == 0);
	RetainedCodex->SimulateClick(); Unsure->ToggleCheckedState();
	TestTrue(TEXT("Hidden list actions cannot replace the review or change its situation"), Button(W, TEXT("NativeOnboarding.ChooseContinue")) == OldContinue && J->View().Situation == ENativeOnboardingSituation::InstalledApp && Builds == 0);
	Button(W, TEXT("NativeOnboarding.BackToWelcome"))->SimulateClick();
	FamilyPicker->SetSelectedItem(TEXT("Codex"));
	TestTrue(TEXT("Footer Back restores choices without committing setup"), Button(W, TEXT("NativeOnboarding.Route.4")) == RetainedCodex && !Find(W, TEXT("NativeOnboarding.ChooseContinue")) && !J->View().bHasRoute && Builds == 0);
	OldContinue->SimulateClick();
	TestEqual(TEXT("Continue retired by Change app cannot start its old route"), Builds, 0);
	Button(W, TEXT("NativeOnboarding.Route.4"))->SimulateClick();
	const auto CurrentContinue = Button(W, TEXT("NativeOnboarding.ChooseContinue"));
	OldContinue->SimulateClick();
	TestTrue(TEXT("Old review controls cannot retire or commit a newer review"), CurrentContinue && Button(W, TEXT("NativeOnboarding.ChooseContinue")) == CurrentContinue && !Find(W, TEXT("NativeOnboarding.Route.4")) && !J->View().bHasRoute && Builds == 0);
	CurrentContinue->SimulateClick();
	TestTrue(TEXT("Explicit current route uses one owned setup builder"), Builds == 1 && J->View().Route == ENativeOnboardingRoute::CodexDesktop);
	const auto OldGuidance = LastGuidance; LastGuidance.Project.Changed(Ready(), false); W->SlatePrepass();
	TestTrue(TEXT("Actual setup callback updates current step without rebuilding it"), J->View().bSetupPrepared && Builds == 1);
	const auto Continue = Button(W, TEXT("NativeOnboarding.Continue")); Button(W, TEXT("NativeOnboarding.Back"))->SimulateClick();
	Continue->SimulateClick(); OldGuidance.Project.Changed(Ready(), false);
	TestTrue(TEXT("Back retires callbacks and owned step before old controls can act"), Stops == 1 && J->View().Step == ENativeOnboardingStep::Choose);
	J->Pause(J->Target()); W->SlatePrepass(); const auto Resume = Button(W, TEXT("NativeOnboarding.Resume"));
	if (!TestTrue(TEXT("Paused in-place settings exposes Resume"), Resume.IsValid())) return false;
	Current = false; Resume->SimulateClick(); TestTrue(TEXT("Hidden owner cannot resume"), J->View().bPaused);
	Current = true; W->SlatePrepass(); Resume->SimulateClick(); TestFalse(TEXT("Current owner resumes without starting setup"), J->View().bPaused);
	Button(W, TEXT("NativeOnboarding.FindSetup"))->SimulateClick();
	Button(W, TEXT("NativeOnboarding.ShowAlternatives"))->SimulateClick();
	StaticCastSharedPtr<SComboBox<FName>>(Find(W, TEXT("NativeOnboarding.Family")))->SetSelectedItem(TEXT("NeoStack"));
	Button(W, TEXT("NativeOnboarding.Route.0"))->SimulateClick(); Button(W, TEXT("NativeOnboarding.ChooseContinue"))->SimulateClick();
	const auto NativeAction = Button(W, TEXT("NativeOnboarding.NativeChat")); Current = false; NativeAction->SimulateClick();
	TestEqual(TEXT("Hidden native route cannot invoke agent navigation"), Native, 0);
	Current = true; ShutdownNativeOnboarding(W); NativeAction->SimulateClick(); Resume->SimulateClick();
	TestEqual(TEXT("Stopped retained controls have no routing side effect"), Native, 0);
	TestEqual(TEXT("One owned setup was shut down once"), Stops, 1);
	const auto ReentrantJourney = CreateNativeOnboardingJourney(Key()); TSharedPtr<SWidget> ReentrantWidget; bool RetireOnAdmission = false;
	FNativeOnboardingActions Reentrant; Reentrant.InstallationsForTest = TArray<FSnapshot>{};
	Reentrant.IsCurrent = TAttribute<bool>::CreateLambda([&]
	{ if (RetireOnAdmission && ReentrantWidget) ShutdownNativeOnboarding(ReentrantWidget.ToSharedRef()); return true; });
	ReentrantWidget = BuildNativeOnboarding(ReentrantJourney, MoveTemp(Reentrant)); ReentrantWidget->SlatePrepass();
	Button(ReentrantWidget.ToSharedRef(), TEXT("NativeOnboarding.FindSetup"))->SimulateClick();
	Button(ReentrantWidget.ToSharedRef(), TEXT("NativeOnboarding.ShowAlternatives"))->SimulateClick();
	Button(ReentrantWidget.ToSharedRef(), TEXT("NativeOnboarding.Route.0"))->SimulateClick();
	const auto ReentrantContinue = Button(ReentrantWidget.ToSharedRef(), TEXT("NativeOnboarding.ChooseContinue"));
	const auto BeforeReentry = ReentrantJourney->Target(); RetireOnAdmission = true; ReentrantContinue->SimulateClick();
	TestTrue(TEXT("Current-attribute callback can retire owner without admitting a stale route"), ReentrantJourney->Target().Generation == BeforeReentry.Generation && !ReentrantJourney->View().bHasRoute);
	ShutdownNativeOnboarding(ReentrantWidget.ToSharedRef());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingAccountRoute, "NeoStack.NativeChat.Onboarding.AccountRoute",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeOnboardingAccountRoute::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 using namespace NeoStackNativeChat::OnboardingTests;
 using namespace NeoStackClientReadiness;
 for (const auto RegistryId : {FString(TEXT("codex-acp")), FString(TEXT("claude-acp"))})
 {
  bool Current = true, Reject = true; int32 Handoffs = 0, Menus = 0; FString Selected;
  auto J = CreateNativeOnboardingJourney(Key());
  FNativeOnboardingActions A; A.InstallationsForTest = TArray<FSnapshot>{};
  A.UseNativeAgent = FOnNativeOnboardingAgent::CreateLambda([&](const FString& Id, FText& Error) { ++Handoffs; Selected = Id; if (Reject) { Error = FText::FromString(TEXT("Fixture selection could not be saved.")); return false; } return true; });
  const auto W = BuildNativeChatFirstUse(TAttribute<bool>::CreateLambda([&] { return Current; }), 320.f,
   [&](TAttribute<bool>) -> TSharedRef<SWidget> { ++Menus; return SNullWidget::NullWidget; }, FSimpleDelegate(), J, A);
  ON_SCOPE_EXIT { ShutdownNativeChatFirstUse(W); };
  W->SlatePrepass();
  auto Start = Button(W, TEXT("NativeChat.FirstUse.Start"));
  if (!TestTrue(TEXT("Actual first-use entry is present"), Start.IsValid())) return false;
  Start->SimulateClick(); W->SlatePrepass();
  const auto Account = StaticCastSharedPtr<SCheckBox>(Find(W, TEXT("NativeOnboarding.Situation.1")));
  if (!TestTrue(TEXT("Account choice present"), Account.IsValid())) return false;
  Account->ToggleCheckedState(); Button(W, TEXT("NativeOnboarding.FindSetup"))->SimulateClick(); W->SlatePrepass();
  auto Codex = Button(W, TEXT("NativeOnboarding.Account.ChatGPT"));
  auto Claude = Button(W, TEXT("NativeOnboarding.Account.Claude"));
  if (!TestTrue(TEXT("Both subscription paths available without any installed apps"), Codex && Claude)) return false;
  TestTrue(TEXT("Existing app alternative remains available"), Button(W, TEXT("NativeOnboarding.Account.External")).IsValid());
  const auto Choice = RegistryId == TEXT("codex-acp") ? Codex : Claude;
  Current = false; Choice->SimulateClick(); TestEqual(TEXT("Hidden account choice cannot hand off"), Handoffs, 0);
  Current = true; Choice->SimulateClick(); W->SlatePrepass();
  TestEqual(TEXT("Failed handoff attempted once"), Handoffs, 1);
  TestTrue(TEXT("Failure appears inline without leaving account choices"), Find(W,TEXT("NativeOnboarding.Account.Error")).IsValid());
  TestTrue(TEXT("Same account button stays enabled for retry"), Choice->IsEnabled());
  Reject = false; Choice->SimulateClick(); W->SlatePrepass();
  TestFalse(TEXT("Successful retry clears inline failure"), Find(W,TEXT("NativeOnboarding.Account.Error")).IsValid());
  TestEqual(TEXT("Exact registry identity survives actual first-use host"), Selected, RegistryId);
  TestEqual(TEXT("Retry hands off without Back or rebuilding the chooser"), Handoffs, 2);
  Codex->SimulateClick(); Claude->SimulateClick();
  TestEqual(TEXT("Retained duplicate account choices cannot repeat setup"), Handoffs, 2);
  TestEqual(TEXT("Account choice bypasses generic agent dropdown"), Menus, 0);
  TestFalse(TEXT("Native handoff never invents external setup proof"), J->View().bSetupPrepared || J->View().bProjectVerified);
  ShutdownNativeChatFirstUse(W); Choice->SimulateClick();
  TestEqual(TEXT("Destroyed host rejects retained account action"), Handoffs, 2);
 }
 return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSettingsAccountRoute,"NeoStack.NativeChat.Onboarding.SettingsAccountRoute",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FNativeSettingsAccountRoute::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 using namespace NeoStackNativeChat::OnboardingTests;
 using namespace NeoStackClientReadiness;
 int32 Calls=0; FString Id; bool Accept=false;
 const auto Settings=BuildNativeAccountSettingsRouteForTest(FOnNativeOnboardingAgent::CreateLambda([&](const FString& Registry,FText& Error)
 { ++Calls; Id=Registry; Error=FText::FromString(TEXT("Fixture preparation failed.")); return Accept; }));
 Settings->SlatePrepass();
 const auto Account=StaticCastSharedPtr<SCheckBox>(Find(Settings,TEXT("NativeOnboarding.Situation.1")));
 if (!TestTrue(TEXT("Actual Settings Connect apps hosts situation choice"),Account.IsValid())) return false;
 Account->ToggleCheckedState(); Button(Settings,TEXT("NativeOnboarding.FindSetup"))->SimulateClick(); Settings->SlatePrepass();
 const auto Codex=Button(Settings,TEXT("NativeOnboarding.Account.ChatGPT"));
 if (!TestTrue(TEXT("Settings subscription route presents shared ChatGPT choice"),Codex.IsValid())) return false;
 TestFalse(TEXT("Subscription path does not recommend external desktop"),Find(Settings,TEXT("NativeOnboarding.UseRecommended")).IsValid());
 Codex->SimulateClick(); Settings->SlatePrepass();
 TestTrue(TEXT("Settings handoff failure stays inline and retryable"),Find(Settings,TEXT("NativeOnboarding.Account.Error")).IsValid());
 Accept=true; Codex->SimulateClick();
 TestEqual(TEXT("Settings passes exact registry identity"),Id,FString(TEXT("codex-acp")));
 TestEqual(TEXT("Settings action retries without navigating elsewhere"),Calls,2);
 SelectNativeChatSettingsSectionForTest(Settings,TEXT("Help")); Codex->SimulateClick();
 TestEqual(TEXT("Leaving settings section retires account action"),Calls,2);
 return true;
}
#endif
