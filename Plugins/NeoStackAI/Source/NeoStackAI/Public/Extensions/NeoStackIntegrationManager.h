#pragma once

#include "CoreMinimal.h"
#include "Extensions/NeoStackIntegrationCatalog.h"

class NEOSTACKAI_API FNeoStackIntegrationManager
{
public:
	static FNeoStackIntegrationManager& Get();

	void Initialize();
	void Shutdown();
	bool SetManualOverride(const FString& ExtensionId, bool bDisabled, FString* OutError = nullptr);

	const TArray<FNeoStackIntegrationRuntimeStatus>& GetStatuses() const { return Statuses; }
	const FNeoStackIntegrationRuntimeStatus* FindStatus(const FString& ExtensionId) const;
	const FNeoStackIntegrationCatalog& GetCatalog() const { return Catalog; }
	bool IsMigrationPending() const { return bMigrationPending; }

private:
	void LoadIntegrations();
	void SnapshotStartupVerdicts();
	void ApplyManualOverrideToStatus(const FString& ExtensionId, bool bDisabled);
	void MarkAll(ENeoStackIntegrationState State, const FString& Message);
	TArray<int32> BuildTopologicalOrder(TSet<int32>& OutCyclicNodes) const;

	FNeoStackIntegrationCatalog Catalog;
	/** State and message each integration had once startup loading finished; the
	 *  baseline an in-session override toggle restores or diverges from. */
	struct FStartupVerdict
	{
		ENeoStackIntegrationState State = ENeoStackIntegrationState::Unknown;
		FString Message;
	};
	TArray<FNeoStackIntegrationRuntimeStatus> Statuses;
	TArray<FStartupVerdict> StartupVerdicts;
	TMap<FString, int32> StatusIndexById;
	bool bInitialized = false;
	bool bMigrationPending = false;
};
