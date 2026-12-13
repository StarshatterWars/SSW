// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatWorkspace.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatWorkspaceOwnershipTest, "NeoStack.NativeChat.Workspace.PaneOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatWorkspaceOwnershipTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	struct FProbe { TSharedPtr<SEditableTextBox> Draft; bool bActive = false; int32 Closed = 0; };
	FProbe First, Second, Studio, Terminal;
	int32 Chats = 0, Studios = 0, Terminals = 0;
	auto Make = [](FProbe& Probe)
	{
		FNativeWorkspacePane Pane; Pane.Widget = SAssignNew(Probe.Draft, SEditableTextBox);
		Pane.SetActive = [&Probe](bool Value) { Probe.bActive = Value; };
		Pane.Shutdown = FSimpleDelegate::CreateLambda([&Probe] { ++Probe.Closed; });
		return Pane;
	};
	FNativeWorkspaceFactories Factories;
		Factories.PreferencesForTest = FNativeChatPreferences();
	Factories.Chat = [&](bool bPrimary) { ++Chats; return Make(bPrimary ? First : Second); };
	Factories.Studio = [&] { ++Studios; return Make(Studio); };
	Factories.Terminal = [&] { ++Terminals; return Make(Terminal); };
	const auto Workspace = BuildNativeChatWorkspace(MoveTemp(Factories));
	TestEqual(TEXT("Initial construction creates only one chat"), Chats, 1);
	TestEqual(TEXT("No Studio reads from hidden construction"), Studios, 0);
	TestEqual(TEXT("No PTY from hidden construction"), Terminals, 0);
	TestTrue(TEXT("First chat starts active"), First.bActive);
	First.Draft->SetText(FText::FromString(TEXT("primary draft")));
	SetNativeWorkspaceSplitForTest(Workspace, true);
	Second.Draft->SetText(FText::FromString(TEXT("independent second draft")));
	TestTrue(TEXT("Both visible chats are active"), First.bActive && Second.bActive);
	SelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Studio);
	TestTrue(TEXT("Only Studio is active after navigation"), Studio.bActive && !First.bActive && !Second.bActive);
	SelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Terminal);
	TestTrue(TEXT("Terminal activation releases Studio interest"), Terminal.bActive && !Studio.bActive);
	SelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Chat);
	SetNativeWorkspaceSplitForTest(Workspace, false);
	TestFalse(TEXT("Hiding split pauses the second chat"), Second.bActive);
	TestEqual(TEXT("Hiding split does not shut down its session view"), Second.Closed, 0);
	TestTrue(TEXT("Explicit result navigation restores hidden second pane"), RevealNativeWorkspacePane(Workspace, Second.Draft.ToSharedRef()));
	TestTrue(TEXT("Restored second pane is active"), Second.bActive);
	TestEqual(TEXT("Second view was reused"), Chats, 2);
	TestEqual(TEXT("Primary draft remains independent"), First.Draft->GetText().ToString(), FString(TEXT("primary draft")));
	TestEqual(TEXT("Secondary draft survives hide and switch"), Second.Draft->GetText().ToString(), FString(TEXT("independent second draft")));
	for (int32 I = 0; I < 12; ++I)
	{
		SelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Studio);
		SelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Terminal);
		SelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Chat);
	}
	TestEqual(TEXT("Studio view constructed once"), Studios, 1);
	TestEqual(TEXT("Terminal view constructed once"), Terminals, 1);
	TestEqual(TEXT("Retained panes remain bounded"), NativeWorkspacePaneCountForTest(Workspace), 4);
	Studio.Draft->SetText(FText::FromString(TEXT("kept Studio work")));
	Terminal.Draft->SetText(FText::FromString(TEXT("kept terminal output")));
	SelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Terminal);
	FNativeChatPreferences Hidden; Hidden.bShowStudio = false; Hidden.bShowTerminal = false;
	ApplyNativeWorkspacePreferencesForTest(Workspace, Hidden);
	TestEqual(TEXT("Hiding active Terminal returns to visible Chat"), NativeWorkspaceSurfaceForTest(Workspace), ENativeWorkspaceSurface::Chat);
	TestTrue(TEXT("Only the visible Chat panes retain interest"), First.bActive && Second.bActive && !Studio.bActive && !Terminal.bActive);
	TestFalse(TEXT("Hidden Studio cannot be selected by a retained action"), TrySelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Studio));
	TestFalse(TEXT("Hidden Terminal cannot accept a new UI command route"), TrySelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Terminal));
	TestEqual(TEXT("Hide does not shut down existing terminal work"), Terminal.Closed, 0);
	TestEqual(TEXT("Hide does not shut down existing Studio work"), Studio.Closed, 0);
	ApplyNativeWorkspacePreferencesForTest(Workspace, FNativeChatPreferences());
	TestTrue(TEXT("Re-enabling Terminal opens the retained output and Stop surface"), TrySelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Terminal));
	TestEqual(TEXT("Re-enabling uses the same Terminal view"), Terminals, 1);
	TestEqual(TEXT("Re-enabled Terminal output remains exact"), Terminal.Draft->GetText().ToString(), FString(TEXT("kept terminal output")));
	TestTrue(TEXT("Studio reopens its retained work"), TrySelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Studio));
	TestEqual(TEXT("Studio work preserved"), Studio.Draft->GetText().ToString(), FString(TEXT("kept Studio work")));
	SelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Chat);
	ShutdownNativeChatWorkspace(Workspace); ShutdownNativeChatWorkspace(Workspace);
	for (const FProbe* Probe : {&First, &Second, &Studio, &Terminal})
	{ TestFalse(TEXT("Shutdown releases active interest"), Probe->bActive); TestEqual(TEXT("Each pane shut down exactly once"), Probe->Closed, 1); }
	SelectNativeWorkspaceSurface(Workspace, ENativeWorkspaceSurface::Terminal); SetNativeWorkspaceSplitForTest(Workspace, false);
	TestEqual(TEXT("Shutdown workspace does not restart factories"), NativeWorkspaceSurfaceForTest(Workspace), ENativeWorkspaceSurface::Chat);
	return true;
}
#endif
