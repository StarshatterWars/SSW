// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "ACPRegistryClient.h"
class SWidget;
namespace NeoStackNativeChat
{
struct FNativeAgentChoice
{
 FString AgentName, RegistryId; FText Description;
 bool bRegistry = false;
};
// Snapshot-only: no discovery, settings writes, account checks or installer work.
TArray<FNativeAgentChoice> NativeAgentChoices(const TArray<FACPAgentConfig>& Configs,
 const TArray<FACPRegistryAgent>& Catalog, const FString& Platform);
using FNativeAgentChoiceAction = TFunction<bool(const FNativeAgentChoice&, FString&)>;
TSharedRef<SWidget> BuildNativeAgentChoice(TArray<FNativeAgentChoice> Choices,
 FNativeAgentChoiceAction Action, TAttribute<bool> IsCurrent, TAttribute<float> ContentWidth = 0.f);
#if WITH_DEV_AUTOMATION_TESTS
bool SelectNativeAgentChoiceForTest(const TSharedRef<SWidget>& Widget,const FString& RegistryId);
#endif
}
