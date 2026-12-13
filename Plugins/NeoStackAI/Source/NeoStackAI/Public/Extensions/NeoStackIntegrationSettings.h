#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "NeoStackIntegrationSettings.generated.h"

UCLASS(Config=EditorPerProjectUserSettings)
class NEOSTACKAI_API UNeoStackIntegrationUserSettings : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(Config)
	TSet<FString> DisabledIntegrationIds;

	// Refresh desired state from disk without writing or replacing state on failure.
	bool ReloadChecked(FString& Error, const FString& OverridePath = FString());
	bool IsDisabled(const FString& ExtensionId) const;
	bool SetDisabled(const FString& ExtensionId, bool bDisabled);
	bool SetDisabledChecked(const FString& ExtensionId, bool bDisabled, FString& Error, const FString& OverridePath = FString());
};
