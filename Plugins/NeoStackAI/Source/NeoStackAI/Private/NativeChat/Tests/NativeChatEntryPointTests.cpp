// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatPreview.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatEntryPointTest, "NeoStack.NativeChat.EntryPoint.LegacyLayout",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatEntryPointTest::RunTest(const FString&)
{
    const auto Manager = FGlobalTabmanager::Get();
    const FName Native = NeoStackNativeChat::GetTabName();
    TestEqual(TEXT("Saved AgentChat layouts resolve to the native workspace"),
        Manager->GetTabTypeForPotentiallyLegacyTab(TEXT("AgentChat")), Native);
    const bool BrowserWasLoaded = FModuleManager::Get().IsModuleLoaded(TEXT("WebBrowser"));
    const auto Existing = Manager->FindExistingLiveTab(Native);
    const auto Tab = Manager->TryInvokeTab(Native);
    if (!TestTrue(TEXT("Main entry point opens a native workspace"), Tab.IsValid())) return false;
    TestTrue(TEXT("Repeated entry keeps the same workspace and drafts"), Manager->TryInvokeTab(Native) == Tab);
    TestEqual(TEXT("Opening NeoStack does not load an embedded browser"),
        FModuleManager::Get().IsModuleLoaded(TEXT("WebBrowser")), BrowserWasLoaded);
    if (!Existing) Tab->RequestCloseTab();
    return true;
}
#endif
