// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonValue.h"

struct FACPModelInfo;
struct FChatModelInfo;

namespace NeoStackNativeChat
{
enum class EOptionSource : uint8 { Generic, RuntimeConfig, RuntimeReasoning, GatewayModel, GatewayReasoning };
struct FOptionChoice
{
	FString Value, Name, Description, Group;
};
struct FAgentOption
{
	FString Id, Name, Description, Category, Current;
	bool bBoolean = false;
	EOptionSource Source = EOptionSource::Generic;
	TArray<FOptionChoice> Choices;
	bool IsModel() const { return !bBoolean && (Category == TEXT("model") || Id == TEXT("model")); }
	bool IsReasoning() const { return !bBoolean && (Category == TEXT("thought_level") || Id == TEXT("thinking") || Id == TEXT("effort")); }
	bool IsMode() const { return !bBoolean && (Category == TEXT("mode") || Id == TEXT("mode")); }
	FString CurrentLabel() const;
};
TArray<FAgentOption> ParseConfigOptions(const TArray<TSharedPtr<FJsonValue>>& Values);
TArray<FAgentOption> ReadAgentOptions(const FString& SessionId, const FString& AgentName);
bool ApplyAgentOption(const FString& SessionId, const FString& AgentName, const FString& OptionId,
	const FString& Value, FString& Error);
void PersistConfirmedOption(const FString& AgentName, const FAgentOption& Option);
/** Readable name for a chat's recorded model id: the live adapter's name, then the registry display name, then the id itself. */
FString ModelLabel(const FString& ModelId, const TArray<FACPModelInfo>& LiveModels, const TArray<FChatModelInfo>& RegistryModels);
/** History rail caption: "Agent · Model", or whichever half is known. */
FText SessionSourceLabel(const FString& AgentName, const FString& ModelLabel);
}
