// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatPreferencesSettings.h"
class SWidget;

namespace NeoStackNativeChat
{
enum class ENativeWorkspaceSurface : uint8 { Chat, Studio, Terminal };

// Each pane owns its view state. Services and durable jobs remain module-owned.
struct FNativeWorkspacePane
{
	TSharedPtr<SWidget> Widget;
	TFunction<void(bool)> SetActive;
	FSimpleDelegate Shutdown, Focus, OpenSettings;
};
struct FNativeWorkspaceFactories
{
	TFunction<FNativeWorkspacePane(bool)> Chat;
	TFunction<FNativeWorkspacePane()> Studio, Terminal;
#if WITH_DEV_AUTOMATION_TESTS
	TOptional<FNativeChatPreferences> PreferencesForTest;
#endif
};
TSharedRef<SWidget> BuildNativeChatWorkspace(FNativeWorkspaceFactories Factories);
void ShutdownNativeChatWorkspace(const TSharedRef<SWidget>& Workspace);
bool IsNativeWorkspaceSurfaceAvailable(const TSharedRef<SWidget>& Workspace, ENativeWorkspaceSurface Surface);
bool TrySelectNativeWorkspaceSurface(const TSharedRef<SWidget>& Workspace, ENativeWorkspaceSurface Surface);
void SelectNativeWorkspaceSurface(const TSharedRef<SWidget>& Workspace, ENativeWorkspaceSurface Surface);
bool RevealNativeWorkspacePane(const TSharedRef<SWidget>& Workspace, const TSharedRef<SWidget>& Pane);
TSharedPtr<SWidget> NativeWorkspaceSurfaceWidget(const TSharedRef<SWidget>& Workspace, ENativeWorkspaceSurface Surface);
#if WITH_DEV_AUTOMATION_TESTS
void ApplyNativeWorkspacePreferencesForTest(const TSharedRef<SWidget>& Workspace, const FNativeChatPreferences& Preferences);
void SetNativeWorkspaceSplitForTest(const TSharedRef<SWidget>& Workspace, bool bSplit);
int32 NativeWorkspacePaneCountForTest(const TSharedRef<SWidget>& Workspace);
ENativeWorkspaceSurface NativeWorkspaceSurfaceForTest(const TSharedRef<SWidget>& Workspace);
#endif
}
