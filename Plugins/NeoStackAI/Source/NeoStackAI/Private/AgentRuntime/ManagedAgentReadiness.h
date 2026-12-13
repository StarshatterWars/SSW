// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class FJsonValue;
namespace NeoStackManagedReadiness
{
/** Snapshot-only updater feedback. Never represents authentication or session readiness. */
FText Describe(const TArray<TSharedPtr<FJsonValue>>& Rows, const FString& RegistryId);
}
