// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class SWidget;
class UACPSettings;
class FChatModelRegistry;
namespace NeoStackNativeChat
{
TSharedRef<SWidget> BuildNativeChatProviderSettings();
#if WITH_DEV_AUTOMATION_TESTS
// Settings and registry are retained by the page; tests must not initialize discovery.
TSharedRef<SWidget> BuildNativeChatProviderSettingsForTest(UACPSettings* Settings, TSharedRef<FChatModelRegistry> Registry, FString ProviderId);
#endif
bool ValidateProviderEndpoint(const FString& Value, bool bAllowEmpty, FString& Error);
bool ValidateProviderEndpoint(const FString& Value, bool bAllowEmpty, FText& Error);
}
