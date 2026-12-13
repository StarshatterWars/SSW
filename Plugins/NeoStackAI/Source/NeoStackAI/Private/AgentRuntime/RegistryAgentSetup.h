// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "ACPTypes.h"
struct FACPRegistryAgent;
namespace NeoStackAgentSetup
{
/** Success means saved and runtime refresh queued, not provider authentication. */
bool SetRegistryAgentEnabled(const FString& Id, bool bEnabled, FString& Error);
bool IsRegistryAgentLaunchable(const FString& Id, const FACPRegistryAgent* Agent, const FString& Platform);
/** Build selected registry identities from the supplied snapshot only; never fetch or probe.
 * Missing managed entries stay startable through the runtime's built-in adapters;
 * this is not installation/authentication evidence. Reserved names protect
 * existing built-in/custom session routing from a fallback display-name collision. */
TArray<FACPAgentConfig> BuildSelectedRegistryAgentConfigs(const TArray<FString>& SelectedIds,
 TFunctionRef<const FACPRegistryAgent*(const FString&)> FindAgent, const FString& ProjectDirectory,
 const TSet<FString>& ReservedNames);
}
