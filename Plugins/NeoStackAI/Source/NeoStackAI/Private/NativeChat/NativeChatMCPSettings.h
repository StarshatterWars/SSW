// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatOnboarding.h"
class SWidget;

namespace NeoStackNativeChat
{
enum class ENativeMCPClient : uint8 { Cursor, VSCode, CopilotCLI };
struct FNativeMCPEndpoint
{
    bool bRunning = false;
    int32 Port = 0;
    FString PrimaryUrl, LocalhostUrl, LegacySseUrl; FText Status;
};
struct FNativeMCPClientInfo
{
    FString Title; FText ConfigPath; FString DocsUrl; FText Instructions;
};

// Pure presentation helpers: never read user config, start a process, connect a
// client, write files or put credentials into an endpoint/status snapshot.
FNativeMCPEndpoint ResolveNativeMCPEndpoint(bool Running, int32 LivePort, int32 ConfiguredPort);
FNativeMCPClientInfo NativeMCPClientInfo(ENativeMCPClient Client);
bool BuildNativeMCPClientConfig(ENativeMCPClient Client, const FNativeMCPEndpoint& Endpoint,
    const FString& BearerToken, FString& OutConfig, FString& OutError);
bool BuildNativeMCPClientPreview(ENativeMCPClient Client, const FNativeMCPEndpoint& Endpoint,
    bool IncludeAuthentication, FString& OutConfig, FString& OutError);

class FNativeOnboardingJourney;
// Omitted journey is temporary. Production settings explicitly supplies the
// shared per-user/project persistence binding.
TSharedRef<SWidget> BuildNativeMCPSettings(FSimpleDelegate UseNativeChat = FSimpleDelegate(), TSharedPtr<FNativeOnboardingJourney> Journey = {},
    FSimpleDelegate ReviewSkills = FSimpleDelegate(), FSimpleDelegate OpenUpdates = FSimpleDelegate());
void ShutdownNativeMCPSettings(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
// Creates the real panel using only supplied dummy data, including on refresh.
TSharedRef<SWidget> BuildNativeMCPSettingsForTest(const FNativeMCPEndpoint& Endpoint, FOnNativeOnboardingAgent UseNativeAgent = {});
#endif
}
