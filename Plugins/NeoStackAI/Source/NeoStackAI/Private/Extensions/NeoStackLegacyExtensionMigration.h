#pragma once

#include "CoreMinimal.h"

struct FNeoStackIntegrationDescriptor;

class FNeoStackLegacyExtensionMigration
{
public:
	bool DetectAndStage(const TArray<FNeoStackIntegrationDescriptor>& Integrations, FString& OutMessage);
	bool PrepareForCoreUpdate(
		const TArray<FNeoStackIntegrationDescriptor>& Integrations,
		TArray<FString>& OutLegacyDirectories,
		FString& OutQuarantineRoot,
		FString& OutError) const;

	/** Explicit-path seams used by updater preparation and migration fixtures. */
	static bool FindLegacyInstallsInProject(
		const FString& ProjectDirectory,
		const TArray<FNeoStackIntegrationDescriptor>& Integrations,
		TArray<FString>& OutDirectories,
		FString& OutError);
	static bool RemoveLegacyProjectReferencesFromFile(
		const FString& ProjectFile,
		const TSet<FString>& LegacyPluginNames,
		bool& bOutChanged,
		FString& OutError);

private:
	bool FindLegacyInstalls(const TArray<FNeoStackIntegrationDescriptor>& Integrations, TArray<FString>& OutDirectories, FString& OutError) const;
	bool RemoveLegacyProjectReferences(const TSet<FString>& LegacyPluginNames, FString& OutError) const;
	bool WriteCleanupArtifacts(const TArray<FString>& LegacyDirectories, FString& OutError) const;
};
