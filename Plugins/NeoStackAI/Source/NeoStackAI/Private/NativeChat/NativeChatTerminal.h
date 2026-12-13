// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

class SWidget;
struct FSlateFontInfo;
namespace NeoStackNativeChat
{
// Module-owned worker. Start/stop on the game thread. Stop panels first, then
// this service, then TerminalManager::CloseAll, before unloading the module.
bool StartNativeTerminalService();
void ShutdownNativeTerminalService();
TSharedRef<SWidget> BuildNativeTerminalPanel(bool bStartInitialTerminal = true);
void ShutdownNativeTerminalPanel(const TSharedRef<SWidget>& Panel);
void SetNativeTerminalPanelActive(const TSharedRef<SWidget>& Panel, bool bActive);
void FocusNativeTerminalPanel(const TSharedRef<SWidget>& Panel);
// Opens a NEW terminal; never falls back to a different running shell. A bounded
// single line is sent after PTY creation. Enter is appended only when requested.
// Windows native tabs always use system Windows PowerShell -NoLogo -NoProfile;
// callers must use PowerShell quoting. There is no cmd fallback.
bool QueueNativeTerminalCommand(const TSharedRef<SWidget>& Panel, const FString& Command, bool bExecute, const FString& WorkingDirectory = FString());
#if WITH_DEV_AUTOMATION_TESTS
FSlateFontInfo NativeTerminalFontForTest(bool bCombining=false);
namespace Terminal { struct FSnapshot; struct FView; }
struct FNativeTerminalReadbackForTest
{
	FString ActiveId;
	int32 TabCount=0;
	TSharedPtr<const Terminal::FView,ESPMode::ThreadSafe> View;
};
// Read-only view of the production panel; does not create, modify or mock a PTY.
FNativeTerminalReadbackForTest ReadNativeTerminalPanelForTest(const TSharedRef<SWidget>& Panel);
// Pure screen fixture; never subscribes to the manager or creates a PTY.
TSharedRef<SWidget> BuildNativeTerminalScreenForTest(const Terminal::FSnapshot& Snapshot, TFunction<void(const FString&)> Input = {});
#endif
}
