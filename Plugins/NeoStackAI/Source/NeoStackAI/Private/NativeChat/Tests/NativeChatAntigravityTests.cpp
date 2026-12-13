// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatAntigravityTestFixture.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/Event.h"
#include "Misc/AutomationTest.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAntigravityRoute, "NeoStack.NativeChat.ClientConnections.AntigravityRoute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAntigravityRoute::RunTest(const FString&)
{
	using namespace AntigravityTest; using namespace NeoStackClientReadiness; using namespace NeoStackClientConnection; using namespace NeoStackClientConnectionInstall;
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
	NeoStackClientReadiness::FKey Key; Key.Environment = EEnvironment::Windows; Key.Client = EClient::Antigravity;
	Key.Surface = ESurface::CLI; Key.CanonicalProject = TEXT("C:/owned/exact project"); FContext Context;
	TestTrue(TEXT("CLI route uses no app/account evidence"), ConfigureNativeClientProjectRoute(Key, Context));
	TestEqual(TEXT("Separate route captured"), Context.Route, ERoute::AntigravityProject);
	TestEqual(TEXT("Exact project retained"), Context.ProjectDirectory, Key.CanonicalProject);
	Key.Surface = ESurface::Desktop; TestTrue(TEXT("Standalone app uses documented local plugin route"), ConfigureNativeClientProjectRoute(Key, Context));
	TestEqual(TEXT("App does not receive raw workspace config route"), Context.Route, ERoute::AntigravityPlugin);
	Key.Surface = ESurface::CLI; Key.Environment = EEnvironment::Remote;
	TestFalse(TEXT("Remote workspace not configured locally"), ConfigureNativeClientProjectRoute(Key, Context));
	Key.Environment = EEnvironment::Windows; Key.CanonicalProject = TEXT("relative");
	TestFalse(TEXT("No implicit workspace"), ConfigureNativeClientProjectRoute(Key, Context));
#endif
	return true;
}

namespace
{
struct FHeldSetup
{
	FEventRef Entered{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	std::atomic<int32> Connects{0}; std::atomic<bool> SawCancel{false};
	std::atomic<NeoStackClientConnectionInstall::ERoute> Route{NeoStackClientConnectionInstall::ERoute::ClaudeCodeProject};
	NeoStackClientConnection::FResult Work(const NeoStackClientConnection::FContext& Context, NeoStackClientConnectionInstall::EAction Action, TFunctionRef<bool()> Cancel)
	{
		using namespace AntigravityTest; using namespace NeoStackClientConnectionInstall;
		if (Action == EAction::Connect)
		{ ++Connects; Route.store(Context.Route); Entered->Trigger(); Release->Wait(5000); SawCancel.store(Cancel()); }
		return PreparedResult(Context);
	}
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAntigravityRoutedOwnership, "NeoStack.NativeChat.ClientConnections.AntigravityRoutedOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAntigravityRoutedOwnership::RunTest(const FString&)
{
	using namespace AntigravityTest; using namespace NeoStackClientReadiness; using namespace NeoStackClientConnection; using namespace NeoStackClientConnectionInstall;
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 8)) return false;
	const auto Held = MakeShared<FHeldSetup, ESPMode::ThreadSafe>();
	const auto Panel = BuildNativeClientConnectionsForTest(Inputs(Jobs,
		[Held](const FContext& C, EAction A, TFunctionRef<bool()> Cancel) { return Held->Work(C, A, Cancel); }));
	TestTrue(TEXT("Real CLI route settles"), Settle(Panel, Jobs));
	TestTrue(TEXT("Exact CLI title"), Text(Panel, TEXT("NativeConnect.Title")).Contains(TEXT("Antigravity CLI")));
	const FString Next = Text(Panel, TEXT("NativeConnect.NextStep"));
	TestTrue(TEXT("Client-owned tool permission and reload stay explicit"), Next.Contains(TEXT("/mcp")) && Next.Contains(TEXT("Approve tools")) && Next.Contains(TEXT("have not been verified")));
	TestTrue(TEXT("Shared skill removal impact visible"), Text(Panel, TEXT("NativeConnect.Scope")).Contains(TEXT("keeps shared skills")));
	const auto OldChild = ChildPanel(Panel); TestTrue(TEXT("Real connect button routes action"), Press(Panel, TEXT("NativeConnect.Connect")));
	TestTrue(TEXT("Worker entered"), Held->Entered->Wait(5000));
	SelectNativeClientForTest(Panel, EClient::Claude, ESurface::Desktop); Held->Release->Trigger();
	TestTrue(TEXT("Desktop fallback settles"), Settle(Panel, Jobs));
	TestTrue(TEXT("Replaced route worker sees cancellation"), Held->SawCancel.load());
	TestEqual(TEXT("Worker retains exact selected route"), Held->Route.load(), ERoute::AntigravityProject);
	TestFalse(TEXT("Unsupported desktop never receives raw-config Connect"), ChildPanel(Panel).IsValid());
	TestFalse(TEXT("Desktop fallback is actionable"), Text(Panel, TEXT("NativeSettings.Client.Recovery")).IsEmpty());
	if (OldChild) Press(OldChild.ToSharedRef(), TEXT("NativeConnect.Connect"));
	TestEqual(TEXT("Retired child cannot connect"), Held->Connects.load(), 1);
	SelectNativeClientForTest(Panel, EClient::Antigravity, ESurface::CLI); TestTrue(TEXT("CLI reselect settles"), Settle(Panel, Jobs));
	const auto LastChild = ChildPanel(Panel); ShutdownNativeClientConnectionsForTest(Panel);
	if (LastChild) Press(LastChild.ToSharedRef(), TEXT("NativeConnect.Connect"));
	TestEqual(TEXT("Stopped owner rejects retained actions"), Held->Connects.load(), 1);
	// An independently retained shared skill must not leave Remove enabled when
	// this route has no connection. This action only removes the MCP entry.
	FContext OnlySkill; OnlySkill.Route = ERoute::AntigravityProject;
	const auto SkillsPanel = BuildNativeClientConnectSettingsForTest(OnlySkill, Jobs, [](const FContext& C, EAction, TFunctionRef<bool()>)
	{ auto R = PreparedResult(C); R.Installation.bEntryPresent = R.Installation.bOwnedEntryUnchanged = R.Installation.bArtifactVerified = false; return R; });
	const double End = FPlatformTime::Seconds() + 5;
	while (!PollNativeClientConnectForTest(SkillsPanel) && FPlatformTime::Seconds() < End) FPlatformProcess::Sleep(.001f);
	TestFalse(TEXT("Shared skill alone does not authorize removal"), Control(SkillsPanel, TEXT("NativeConnect.Remove"))->IsEnabled());
	ShutdownNativeClientConnectSettings(SkillsPanel); Jobs.Shutdown();
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAntigravityAppRoutedOwnership, "NeoStack.NativeChat.ClientConnections.AntigravityAppRoutedOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAntigravityAppRoutedOwnership::RunTest(const FString&)
{
	using namespace AntigravityTest; using namespace NeoStackClientReadiness; using namespace NeoStackClientConnection; using namespace NeoStackClientConnectionInstall;
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 8)) return false;
	const auto Held = MakeShared<FHeldSetup, ESPMode::ThreadSafe>();
	auto Fixture = Inputs(Jobs, [Held](const FContext& C, EAction A, TFunctionRef<bool()> Cancel) { return Held->Work(C, A, Cancel); });
	Fixture.Input.Key.Surface = ESurface::Desktop;
	const auto Panel = BuildNativeClientConnectionsForTest(MoveTemp(Fixture));
	TestTrue(TEXT("Real app route settles"), Settle(Panel, Jobs));
	TestTrue(TEXT("Selected app title is exact"), Text(Panel, TEXT("NativeConnect.Title")).Contains(TEXT("Antigravity app")));
	TestTrue(TEXT("No CLI prerequisite"), Text(Panel, TEXT("NativeConnect.Scope")).Contains(TEXT("No separate CLI is required")));
	const FString Next = Text(Panel, TEXT("NativeConnect.NextStep"));
	TestTrue(TEXT("App workspace/customizations/permissions handoff is explicit"), Next.Contains(TEXT("app workspace")) && Next.Contains(TEXT("Customizations"))
		&& Next.Contains(TEXT("approve tools")) && Next.Contains(TEXT("have not been verified")));
	const auto Child = ChildPanel(Panel);
	TestTrue(TEXT("Connect goes through actual app route"), Press(Panel, TEXT("NativeConnect.Connect")));
	TestTrue(TEXT("App worker entered"), Held->Entered->Wait(5000));
	SelectNativeClientForTest(Panel, EClient::Antigravity, ESurface::CLI); Held->Release->Trigger();
	TestTrue(TEXT("CLI replacement settles"), Settle(Panel, Jobs));
	TestEqual(TEXT("Captured app route survives selection change"), Held->Route.load(), ERoute::AntigravityPlugin);
	TestTrue(TEXT("Replaced app operation cancelled"), Held->SawCancel.load());
	if (Child) Press(Child.ToSharedRef(), TEXT("NativeConnect.Connect"));
	TestEqual(TEXT("Retained app controls cannot write"), Held->Connects.load(), 1);
	ShutdownNativeClientConnectionsForTest(Panel); Jobs.Shutdown();
#endif
	return true;
}
}
#endif
