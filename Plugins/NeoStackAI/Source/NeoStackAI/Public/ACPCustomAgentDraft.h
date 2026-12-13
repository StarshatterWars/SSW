// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "ACPSettings.h"
#include "ACPCustomAgentDraft.generated.h"

/** Detached property-editor data. Editing this struct never edits the settings CDO. */
USTRUCT()
struct FACPCustomAgentDraft
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Custom adapters")
	TArray<FACPAgentSettingsEntry> CustomAgents;

	UPROPERTY(EditAnywhere, Category = "Executable overrides", meta = (DisplayName = "Registry ID to ACP executable",
		ToolTip = "For extra registry agents only. Managed claude-acp and codex-acp overrides are unsupported. Missing files use the registry distribution."))
	TMap<FString, FString> AgentPathOverrides;
};
