// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
struct FACPAgentSettingsEntry;
struct FACPAgentConfig;
struct FACPCustomAgentDraft;
struct FACPRegistryAgent;
class FJsonValue;

namespace NeoStackCustomAgents
{
// Pure projection: no executable probing, authentication, persistence or launch.
bool BuildRuntimeConfig(const FACPAgentSettingsEntry& Entry, const FString& ProjectDirectory, FACPAgentConfig& Out);
TSharedPtr<FJsonObject> MakeRuntimeRow(const FACPAgentConfig& Config, const FString& ProviderId);
FString DescribeStoredOnlyFields(const FACPAgentSettingsEntry& Entry);
bool IsManagedProvider(const FString& RegistryId);
FString DescribePathOverride(const FString& RegistryId, bool bConfigured, const TOptional<bool>& bFileFound);
FString CustomProviderId(const FString& AgentName);
// Complete immutable inline snapshot. Missing required metadata/overrides and
// colliding IDs fail the entire projection; never reuses a previous file.
bool BuildApplyRows(const FACPCustomAgentDraft& Draft, const TArray<FACPAgentConfig>& Configs,
	const TArray<FString>& InstalledIds, const TArray<FACPRegistryAgent>& Registry, const FString& Platform,
	TFunctionRef<bool(const FString&)> FileExists, TArray<TSharedPtr<FJsonValue>>& OutRows,
	TArray<FString>& OutIds, FString& Error);
}
