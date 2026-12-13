// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatClientRecovery.h"
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Text/STextBlock.h"
#include <atomic>

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> RecoveryControl(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	for (int32 I = 0; I < Root->GetChildren()->Num(); ++I)
		if (auto Found = RecoveryControl(Root->GetChildren()->GetChildAt(I), Tag)) return Found;
	return {};
}
void ClickRecovery(const TSharedRef<SWidget>& Root, FName Tag)
{ if (const auto Button = RecoveryControl(Root, Tag)) StaticCastSharedPtr<SButton>(Button)->SimulateClick(); }
bool SettleRecovery(const TSharedRef<SWidget>& Panel)
{
	const double End = FPlatformTime::Seconds() + 5;
	while (NativeClientCheckPendingForTest(Panel) && FPlatformTime::Seconds() < End)
	{ PollNativeClientCheckForTest(Panel); FPlatformProcess::Sleep(0.001f); }
	return !NativeClientCheckPendingForTest(Panel);
}
struct FRecoveryLookup
{
	FEventRef Started{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	std::atomic<int32> Calls{0};
	bool Lookup(const FString&)
	{
		if (Calls.fetch_add(1) == 0) { Started->Trigger(); Release->Wait(5000); }
		return false;
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClientRecoveryProjectionTest, "NeoStack.NativeChat.ClientConnections.RecoveryProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeClientRecoveryProjectionTest::RunTest(const FString&)
{
	using namespace NeoStackClientReadiness;
	const TCHAR* Expected[][2] = {
		{TEXT("https://claude.com/download"), TEXT("https://code.claude.com/docs/en/installation")},
		{TEXT("https://learn.chatgpt.com/docs/app"), TEXT("https://learn.chatgpt.com/docs/codex/cli")},
		{TEXT("https://docs.github.com/en/copilot/get-started/quickstart-copilot-app"), TEXT("https://docs.github.com/en/copilot/get-started/cli-quickstart")},
		{TEXT("https://antigravity.google/download"), TEXT("https://antigravity.google/docs/cli/install/")}};
	int32 C = 0;
	for (EClient Client : {EClient::Claude, EClient::Codex, EClient::Copilot, EClient::Antigravity})
	{
		int32 S = 0;
		for (ESurface Surface : {ESurface::Desktop, ESurface::CLI})
		{
			NeoStackClientReadiness::FKey Key; Key.Client = Client; Key.Surface = Surface; Key.Environment = EEnvironment::Windows;
			FSnapshot Snapshot; Snapshot.Key = Key; Snapshot.Status = EStatus::Complete; Snapshot.Installation.State = EFileEvidence::NotFound;
			const auto Missing = FormatNativeClientRecovery(Key, Snapshot, true);
			TestEqual(TEXT("Each selected interface has its own verified official handoff"), Missing.OfficialUrl, FString(Expected[C][S++]));
			TestTrue(TEXT("Missing app has recovery and explicit external approval"), Missing.bShowOfficialAction && Missing.NextStep.ToString().Contains(TEXT("Recheck")) && Missing.Handoff.ToString().Contains(TEXT("You choose")));
			Snapshot.Installation.State = EFileEvidence::Found;
			TestFalse(TEXT("Located app with supported project setup uses existing Connect"), FormatNativeClientRecovery(Key, Snapshot, true).bShowOfficialAction);
			const auto Unsupported = FormatNativeClientRecovery(Key, Snapshot, false);
			TestTrue(TEXT("Unsupported setup retains an actionable and truthful fallback"), Unsupported.bShowOfficialAction && Unsupported.NextStep.ToString().Contains(TEXT("not available here yet")));
			Snapshot.Status = EStatus::Checking;
			TestFalse(TEXT("Active check does not offer an install as if absence were known"), FormatNativeClientRecovery(Key, Snapshot, true).bShowOfficialAction);
			Snapshot.Status = EStatus::Cancelled;
			TestTrue(TEXT("Unknown state offers a guide without claiming missing"), FormatNativeClientRecovery(Key, Snapshot, true).NextStep.ToString().Contains(TEXT("confirm this installation")));
			Snapshot.Status = EStatus::Complete; ++Key.ConfigurationRevision;
			TestTrue(TEXT("Old found evidence cannot hide current recovery"), FormatNativeClientRecovery(Key, Snapshot, true).bShowOfficialAction);
			Key.Environment = EEnvironment::Remote;
			TestTrue(TEXT("Remote guide does not claim local install or connection"), FormatNativeClientRecovery(Key, Snapshot, true).NextStep.ToString().Contains(TEXT("computer where this app runs")));
		}
		++C;
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClientRecoveryInteractionTest, "NeoStack.NativeChat.ClientConnections.RecoveryInteraction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeClientRecoveryInteractionTest::RunTest(const FString&)
{
	using namespace NeoStackClientReadiness;
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 4)) return false;
	const auto Gate = MakeShared<FRecoveryLookup, ESPMode::ThreadSafe>();
	FNativeClientConnectionsFixture Fixture;
	Fixture.Input.Key.Client = EClient::Codex; Fixture.Input.Key.Surface = ESurface::Desktop;
	Fixture.Input.Key.Environment = EEnvironment::Windows;
	Fixture.Input.Key.CanonicalProject = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	Fixture.Input.Candidates.Add({EClient::Codex, ESurface::Desktop, ECandidateSource::ExplicitPath, Fixture.Input.Key.CanonicalProject / TEXT("fictional-client.exe")});
	Fixture.Jobs = &Jobs; Fixture.FileExists = [Gate](const FString& Path) { return Gate->Lookup(Path); };
	Fixture.bProjectSetupAvailable = true;
	TArray<FString> Opened; int32 NativeCalls = 0;
	TSharedPtr<SWidget> Panel;
	Fixture.OpenOfficialPage = [&](const FString& Url) { Opened.Add(Url); };
	Fixture.UseNativeChat = FSimpleDelegate::CreateLambda([&] { ++NativeCalls; ShutdownNativeClientConnectionsForTest(Panel.ToSharedRef()); });
	Panel = BuildNativeClientConnectionsForTest(MoveTemp(Fixture));
	if (!TestTrue(TEXT("Owned lookup is held"), Gate->Started->Wait(5000)))
	{ Gate->Release->Trigger(); ShutdownNativeClientConnectionsForTest(Panel.ToSharedRef()); Jobs.Shutdown(); return false; }
	const auto Root = Panel.ToSharedRef();
	TestEqual(TEXT("Viewing a checking panel opens nothing"), Opened.Num(), 0);
	ClickRecovery(Root, "NativeSettings.Client.Official");
	TestEqual(TEXT("Retained hidden official action is guarded during check"), Opened.Num(), 0);
	const auto Details = StaticCastSharedPtr<SExpandableArea>(RecoveryControl(Root, "NativeSettings.Client.Details"));
	TestTrue(TEXT("Secondary recovery begins in one collapsed disclosure"), Details && !Details->IsExpanded());
	if (Details) Details->SetExpanded(true);
	Root->SlatePrepass(1);
	ClickRecovery(Root, "NativeSettings.Client.Choose");
	const auto Choices = RecoveryControl(Root, "NativeSettings.Client.Chooser");
	TestTrue(TEXT("Help chooser opens without invoking setup"), Choices && Choices->GetVisibility() == EVisibility::Visible);
	ClickRecovery(Root, "NativeSettings.Client.ChooseApp");
	TestTrue(TEXT("Choosing the app returns to the current selector"), Choices && Choices->GetVisibility() == EVisibility::Collapsed);
	TestEqual(TEXT("Choosing selected app does not start another check"), Gate->Calls.load(), 1);
	TestEqual(TEXT("Choosing selected app does not open a website"), Opened.Num(), 0);
	Gate->Release->Trigger(); TestTrue(TEXT("Missing evidence settles"), SettleRecovery(Root));
	ClickRecovery(Root, "NativeSettings.Client.Official");
	TestTrue(TEXT("Explicit desktop click opens only desktop setup"), Opened.Num() == 1 && Opened[0] == TEXT("https://learn.chatgpt.com/docs/app"));
	SelectNativeClientForTest(Root, EClient::Claude, ESurface::CLI); TestTrue(TEXT("New interface check settles"), SettleRecovery(Root));
	ClickRecovery(Root, "NativeSettings.Client.Official");
	TestTrue(TEXT("Action resolves current interface, never prior URL"), Opened.Num() == 2 && Opened[1] == TEXT("https://code.claude.com/docs/en/installation"));
	ClickRecovery(Root, "NativeSettings.Client.Choose");
	ClickRecovery(Root, "NativeSettings.Client.ChooseNative");
	TestEqual(TEXT("Native navigation invokes the existing delegate once"), NativeCalls, 1);
	ClickRecovery(Root, "NativeSettings.Client.Official"); ClickRecovery(Root, "NativeSettings.Client.NativeChat");
	SelectNativeClientForTest(Root, EClient::Antigravity, ESurface::Desktop);
	TestTrue(TEXT("Closed owner rejects retained external/native actions and rechecks"), Opened.Num() == 2 && NativeCalls == 1 && !NativeClientCheckPendingForTest(Root));
	Jobs.Shutdown();
	return true;
}
}
#endif
