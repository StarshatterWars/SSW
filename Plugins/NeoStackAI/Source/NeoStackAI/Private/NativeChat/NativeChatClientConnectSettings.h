// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatClientGuidance.h"
#include "AgentRuntime/ClientConnectionOperation.h"
class SWidget;

namespace NeoStackNativeChat
{
TSharedRef<SWidget> BuildNativeClientConnectSettings(const NeoStackClientConnection::FContext& Context, FNativeProjectSetupGuidance Guidance = {});
void ShutdownNativeClientConnectSettings(const TSharedRef<SWidget>& Panel);
// Installation evidence changes presentation only; account state is not inferred.
void SetNativeClientConnectAppLocated(const TSharedRef<SWidget>& Panel, bool Located);
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeClientConnectSettingsForTest(const NeoStackClientConnection::FContext& Context,
	FNativeChatBackgroundJobs& Jobs, NeoStackClientConnection::FWorker Worker, FNativeProjectSetupGuidance Guidance = {});
void StartNativeClientConnectForTest(const TSharedRef<SWidget>& Panel, NeoStackClientConnectionInstall::EAction Action);
bool PollNativeClientConnectForTest(const TSharedRef<SWidget>& Panel);
void CancelNativeClientConnectForTest(const TSharedRef<SWidget>& Panel);
#endif
}
