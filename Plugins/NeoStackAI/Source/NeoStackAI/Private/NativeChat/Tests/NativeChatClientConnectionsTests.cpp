// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "NativeChat/Tests/NativeChatOnboardingTestSupport.h"
#include <atomic>

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindClientControl(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	FChildren* Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindClientControl(Children->GetChildAt(Index), Tag)) return Found;
	return nullptr;
}
FString ClientText(const TSharedRef<SWidget>& Root, FName Tag)
{
	const auto Control = FindClientControl(Root, Tag);
	return Control ? StaticCastSharedPtr<STextBlock>(Control)->GetText().ToString() : FString();
}
FNativeClientConnectionsFixture ClientFixture(FNativeChatBackgroundJobs& Jobs)
{
	using namespace NeoStackClientReadiness;
	FNativeClientConnectionsFixture Fixture;
	Fixture.Input.Key.Client = EClient::Claude;
	Fixture.Input.Key.Surface = ESurface::Desktop;
	Fixture.Input.Key.Environment = CurrentEnvironment();
	Fixture.Input.Key.CanonicalProject = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	Fixture.Input.Candidates.Add({EClient::Claude, ESurface::Desktop, ECandidateSource::ExplicitPath,
		Fixture.Input.Key.CanonicalProject / TEXT("never-open-this-test-path.exe")});
	Fixture.Jobs = &Jobs;
	return Fixture;
}
bool SettleClientPanel(const TSharedRef<SWidget>& Panel)
{
	const double Deadline = FPlatformTime::Seconds() + 5;
	while (NativeClientCheckPendingForTest(Panel) && FPlatformTime::Seconds() < Deadline)
	{ PollNativeClientCheckForTest(Panel); FPlatformProcess::Sleep(0.001f); }
	return !NativeClientCheckPendingForTest(Panel);
}
struct FClientLookupGate
{
	FEventRef Started{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	std::atomic<int32> Calls{0};
	std::atomic<bool> Returned{false}, OnGameThread{false};
	bool Lookup(const FString&)
	{
		OnGameThread.store(IsInGameThread());
		if (Calls.fetch_add(1) == 0)
		{ Started->Trigger(); Release->Wait(5000); Returned.store(true); return true; }
		return false;
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClientEvidencePresentationTest, "NeoStack.NativeChat.ClientConnections.EvidencePresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeClientEvidencePresentationTest::RunTest(const FString&)
{
	using namespace NeoStackClientReadiness;
	FSnapshot Snapshot;
	for (EStatus Status : {EStatus::NotChecked, EStatus::Checking, EStatus::Cancelled, EStatus::TimedOut,
		EStatus::UnsupportedEnvironment, EStatus::NoCandidates, EStatus::Unavailable, EStatus::InvalidInput})
	{
		Snapshot.Status = Status;
		Snapshot.Installation.State = EFileEvidence::Found;
		Snapshot.Installation.ExecutablePath = TEXT("stale-file-must-not-be-shown");
		Snapshot.Version = {EVersionEvidence::Observed, TEXT("stale-version")};
		const auto View = FormatNativeClientReadiness(Snapshot);
		TestTrue(TEXT("Every operation state has visible status"), !View.Status.IsEmpty() && !View.Detail.IsEmpty());
		TestEqual(TEXT("Only an active check is marked checking"), View.bChecking, Status == EStatus::Checking);
		TestTrue(TEXT("Nonterminal/failed state cannot present stale file/version evidence"), View.File.IsEmpty() && !View.Version.ToString().Contains(TEXT("stale-version")));
	}
	Snapshot = {}; Snapshot.Status = EStatus::Complete;
	TestEqual(TEXT("Unknown remains unknown even with a completed check"), FormatNativeClientReadiness(Snapshot).Status.ToString(), FString(TEXT("Installation is unknown")));
	Snapshot.Installation.State = EFileEvidence::Found;
	Snapshot.Installation.ExecutablePath = TEXT("fixture-app.exe");
	Snapshot.Version = {EVersionEvidence::Observed, TEXT("1.2.3.4")};
	const auto Found = FormatNativeClientReadiness(Snapshot);
	TestEqual(TEXT("File evidence is explicitly a file observation"), Found.Status.ToString(), FString(TEXT("App file found")));
	TestEqual(TEXT("Version origin is visible"), Found.Version.ToString(), FString(TEXT("File version: 1.2.3.4")));
	TestTrue(TEXT("Found executable is not presented as signed-in/connected"), Found.Account.ToString().Contains(TEXT("not been checked")) && Found.Connection.ToString().Contains(TEXT("not been checked")));
	for (EClient Client : {EClient::Claude, EClient::Codex, EClient::Copilot, EClient::Antigravity})
		TestTrue(TEXT("Desktop and CLI surfaces have distinct names"), !NativeClientName(Client, ESurface::Desktop).EqualTo(NativeClientName(Client, ESurface::CLI)));
	TestTrue(TEXT("Setup and transcript have distinct module-owned executors"), &GetClientSetupJobs() != &GetBackgroundJobs());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClientPanelOwnershipTest, "NeoStack.NativeChat.ClientConnections.PanelOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeClientPanelOwnershipTest::RunTest(const FString&)
{
	using namespace NeoStackClientReadiness;
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
	for (bool DesktopChat : {false, true})
	{
		FNativeChatBackgroundJobs GuidedJobs;
		if (!TestTrue(TEXT("Owned guided discovery and setup workers start"), GuidedJobs.Start(2, 4))) return false;
		const auto GuidedGate = MakeShared<FClientLookupGate, ESPMode::ThreadSafe>();
		auto GuidedFixture = ClientFixture(GuidedJobs);
		GuidedFixture.Input.Key.Surface = DesktopChat ? ESurface::Desktop : ESurface::CLI;
		GuidedFixture.Input.Candidates[0].Surface = GuidedFixture.Input.Key.Surface;
		GuidedFixture.FileExists = [GuidedGate](const FString& Path) { return GuidedGate->Lookup(Path); };
		if (DesktopChat)
		{
			GuidedFixture.Input.Key.Environment = EEnvironment::Windows;
			GuidedFixture.DesktopChatSetup = NeoStackClaudeDesktop::FContext();
			GuidedFixture.DesktopChatWorker = [](const auto&, auto, TFunctionRef<bool()>) { return NeoStackClaudeDesktop::FResult(); };
		}
		else
		{
			NeoStackClientConnection::FContext Context; Context.Route = NeoStackClientConnectionInstall::ERoute::ClaudeCodeProject;
			Context.ProjectDirectory = GuidedFixture.Input.Key.CanonicalProject;
			GuidedFixture.ProjectSetup = Context;
			GuidedFixture.SetupWorker = [](const auto&, auto, TFunctionRef<bool()>) { return OnboardingTests::Ready(); };
		}
		FNativeClientGuidance Guidance; Guidance.bGuided = true; Guidance.ContentWidth = 272.f;
		const auto Guided = BuildNativeClientConnectionsForTest(MoveTemp(GuidedFixture), Guidance);
		const FName NestedTag = DesktopChat ? FName("NativeConnect.DesktopChat.Status") : FName("NativeConnect.Status");
		const auto Nested = FindClientControl(Guided, NestedTag);
		if (TestTrue(TEXT("Held app check has an actual nested setup panel"), GuidedGate->Started->Wait(5000) && Nested.IsValid()))
		{
			Guided->SlatePrepass(1.f);
			TestTrue(TEXT("Initial guided lookup owns one status and hides both duplicate explanations"),
				ClientText(Guided, "NativeSettings.Client.Status").Contains(TEXT("Checking")) && !Nested->GetVisibility().IsVisible()
				&& !FindClientControl(Guided, "NativeSettings.Client.Detail")->GetVisibility().IsVisible());
			const auto Cancel = StaticCastSharedPtr<SButton>(FindClientControl(Guided, "NativeSettings.Client.Cancel"));
			TestTrue(TEXT("Cancel is visible outside collapsed app details while checking"), Cancel && Cancel->GetVisibility().IsVisible() && Cancel->IsEnabled());
			if (Cancel) Cancel->SimulateClick();
			Guided->SlatePrepass(1.f);
			TestTrue(TEXT("Actual Cancel immediately reveals the retained setup result without waiting for filesystem return"),
				!NativeClientCheckPendingForTest(Guided) && Nested->GetVisibility().IsVisible()
				&& ClientText(Guided, "NativeSettings.Client.Status") == TEXT("Check cancelled") && !GuidedGate->Returned.load());
		}
		GuidedGate->Release->Trigger(); ShutdownNativeClientConnectionsForTest(Guided); GuidedJobs.Shutdown();
	}
	FNativeChatBackgroundJobs Jobs;
	if (!TestTrue(TEXT("Isolated setup workers start"), Jobs.Start(2, 4))) return false;
	const auto Gate = MakeShared<FClientLookupGate, ESPMode::ThreadSafe>();
	auto Fixture = ClientFixture(Jobs);
	Fixture.FileExists = [Gate](const FString& Path) { return Gate->Lookup(Path); };
	Fixture.UseNativeChat = FSimpleDelegate::CreateLambda([] {});
	const auto Panel = BuildNativeClientConnectionsForTest(MoveTemp(Fixture));
	if (!TestTrue(TEXT("Automatic check runs on the worker"), Gate->Started->Wait(5000)))
	{ Gate->Release->Trigger(); ShutdownNativeClientConnectionsForTest(Panel); Jobs.Shutdown(); return false; }
	Panel->SlatePrepass(1);
	TestTrue(TEXT("Background work has explicit visible status"), ClientText(Panel, "NativeSettings.Client.Status").Contains(TEXT("Checking")));
	for (const FName Tag : {FName("NativeSettings.Client.App"), FName("NativeSettings.Client.Surface"), FName("NativeSettings.Client.NativeChat")})
	{
		const auto Control = FindClientControl(Panel, Tag);
		TestTrue(TEXT("Changing app/surface and native navigation remain enabled"), Control && Control->IsEnabled());
	}
	SelectNativeClientForTest(Panel, EClient::Codex, ESurface::CLI);
	TestFalse(TEXT("Switching apps does not join the old lookup"), Gate->Returned.load());
	TestTrue(TEXT("New app result settles while the old lookup is held"), SettleClientPanel(Panel));
	const FString Current = ClientText(Panel, "NativeSettings.Client.Status");
	TestTrue(TEXT("New app absence is visible"), Current.Contains(TEXT("not found")));
	Gate->Release->Trigger(); Jobs.Shutdown();
	PollNativeClientCheckForTest(Panel);
	TestEqual(TEXT("Late old success cannot replace current missing result"), ClientText(Panel, "NativeSettings.Client.Status"), Current);
	TestFalse(TEXT("File check never ran on game thread"), Gate->OnGameThread.load());
	CancelNativeClientCheckForTest(Panel);
	TestEqual(TEXT("Cancellation status is visible"), ClientText(Panel, "NativeSettings.Client.Status"), FString(TEXT("Check cancelled")));
	ShutdownNativeClientConnectionsForTest(Panel);
	SelectNativeClientForTest(Panel, EClient::Claude, ESurface::Desktop);
	TestFalse(TEXT("Closed panel cannot restart background work"), NativeClientCheckPendingForTest(Panel));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClientEmptyFixtureTest, "NeoStack.NativeChat.ClientConnections.EmptyFixtureIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeClientEmptyFixtureTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
	FNativeChatBackgroundJobs Jobs;
	if (!Jobs.Start(1, 1)) { AddError(TEXT("Fixture worker unavailable")); return false; }
	auto Fixture = ClientFixture(Jobs);
	// An omitted predicate must not fall back to real filesystem discovery.
	Fixture.Input.Candidates[0].ExecutablePath = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
	const auto Panel = BuildNativeClientConnectionsForTest(MoveTemp(Fixture));
	TestTrue(TEXT("Empty fixture predicate settles"), SettleClientPanel(Panel));
	TestTrue(TEXT("Fixture cannot turn a real project file into observed evidence"), ClientText(Panel, "NativeSettings.Client.Status").Contains(TEXT("not found")));
	ShutdownNativeClientConnectionsForTest(Panel); Jobs.Shutdown();
	return true;
}
}
#endif
