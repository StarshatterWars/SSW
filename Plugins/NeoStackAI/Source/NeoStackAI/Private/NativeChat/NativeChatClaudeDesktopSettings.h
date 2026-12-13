// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatClientGuidance.h"
#include "AgentRuntime/ClaudeDesktopPackage.h"
class SWidget;
namespace NeoStackNativeChat
{
TSharedRef<SWidget> BuildNativeClaudeDesktopSettings(const NeoStackClaudeDesktop::FContext&, const FString& ProjectDirectory, FNativeDesktopSetupGuidance Guidance = {});
void SetNativeClaudeDesktopApp(const TSharedRef<SWidget>&, const FString& ExactDiscoveredExecutable, bool bChecking);
void ShutdownNativeClaudeDesktopSettings(const TSharedRef<SWidget>&);
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeClaudeDesktopForTest(const NeoStackClaudeDesktop::FContext&, const FString& ProjectDirectory,
	FNativeChatBackgroundJobs&, NeoStackClaudeDesktop::FWorker, FNativeDesktopSetupGuidance Guidance = {});
bool PollNativeClaudeDesktopForTest(const TSharedRef<SWidget>&);
bool NativeClaudeDesktopPendingForTest(const TSharedRef<SWidget>&);
#endif
}
