#pragma once

#include "CoreMinimal.h"
#include "Extensions/NeoStackIntegrationTypes.h"

class NEOSTACKAI_API FNeoStackIntegrationCatalog
{
public:
	// Must match the entry count in Resources/Integrations/Integrations.json;
	// a mismatch disables the integration fold at startup.
	bool Load(FString& OutError);
	bool Validate(FString& OutError) const;

	const TArray<FNeoStackIntegrationDescriptor>& GetIntegrations() const { return Integrations; }
	const FNeoStackIntegrationDescriptor* Find(const FString& ExtensionId) const;
	const FString& GetManifestPath() const { return ManifestPath; }

private:
	TArray<FNeoStackIntegrationDescriptor> Integrations;
	TMap<FString, int32> IntegrationIndexById;
	FString ManifestPath;
};
