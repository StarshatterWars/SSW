#include "Extensions/NeoStackIntegrationManager.h"

#include "NeoStackAIModule.h"
#include "NeoTelemetry.h"
#include "Extensions/NeoStackExtensionRegistry.h"
#include "Extensions/NeoStackIntegrationSettings.h"
#include "Extensions/NeoStackLegacyExtensionMigration.h"
#include "Interfaces/IPluginManager.h"
#include "Modules/ModuleManager.h"

namespace
{
	FString ModuleLoadResultToString(EModuleLoadResult Result)
	{
		switch (Result)
		{
		case EModuleLoadResult::Success: return TEXT("Success");
		case EModuleLoadResult::FileNotFound: return TEXT("FileNotFound");
		case EModuleLoadResult::FileIncompatible: return TEXT("FileIncompatible");
		case EModuleLoadResult::CouldNotBeLoadedByOS: return TEXT("CouldNotBeLoadedByOS");
		case EModuleLoadResult::FailedToInitialize: return TEXT("FailedToInitialize");
		default: return TEXT("Unknown");
		}
	}
}

FNeoStackIntegrationManager& FNeoStackIntegrationManager::Get()
{
	static FNeoStackIntegrationManager Instance;
	return Instance;
}

void FNeoStackIntegrationManager::Initialize()
{
	if (bInitialized)
	{
		return;
	}
	bInitialized = true;

	FString Error;
	if (!Catalog.Load(Error))
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("Integration fold disabled: %s"), *Error);
		return;
	}

	Statuses.Reset();
	StatusIndexById.Reset();
	for (const FNeoStackIntegrationDescriptor& Descriptor : Catalog.GetIntegrations())
	{
		FNeoStackIntegrationRuntimeStatus& Status = Statuses.AddDefaulted_GetRef();
		Status.Descriptor = Descriptor;
		Status.bManifestValid = true;
		StatusIndexById.Add(Descriptor.ExtensionId, Statuses.Num() - 1);
	}

	FNeoStackLegacyExtensionMigration Migration;
	bMigrationPending = Migration.DetectAndStage(Catalog.GetIntegrations(), Error);
	if (bMigrationPending)
	{
		MarkAll(ENeoStackIntegrationState::MigrationPending, Error);
		UE_LOG(LogNeoStackAI, Warning, TEXT("Folded integrations withheld for legacy migration: %s"), *Error);
		SnapshotStartupVerdicts();
		return;
	}

	LoadIntegrations();
	SnapshotStartupVerdicts();
}

void FNeoStackIntegrationManager::SnapshotStartupVerdicts()
{
	StartupVerdicts.SetNum(Statuses.Num());
	for (int32 Index = 0; Index < Statuses.Num(); ++Index)
	{
		StartupVerdicts[Index].State = Statuses[Index].State;
		StartupVerdicts[Index].Message = Statuses[Index].FailureMessage;
	}
}

void FNeoStackIntegrationManager::Shutdown()
{
	bInitialized = false;
	bMigrationPending = false;
	Statuses.Reset();
	StatusIndexById.Reset();
	StartupVerdicts.Reset();
}

bool FNeoStackIntegrationManager::SetManualOverride(const FString& ExtensionId, bool bDisabled, FString* OutError)
{
	if (OutError) OutError->Reset();
	if (Catalog.Find(ExtensionId) == nullptr)
	{
		if (OutError) *OutError = TEXT("Integration is not in the installed catalog.");
		return false;
	}
	UNeoStackIntegrationUserSettings* Settings = GetMutableDefault<UNeoStackIntegrationUserSettings>();
	if (!Settings)
	{
		if (OutError) *OutError = TEXT("Integration settings are unavailable.");
		return false;
	}
	FString Error;
	const bool Saved = Settings->SetDisabledChecked(ExtensionId, bDisabled, Error);
	if (OutError) *OutError = MoveTemp(Error);
	if (Saved)
	{
		ApplyManualOverrideToStatus(ExtensionId, bDisabled);
	}
	return Saved;
}

void FNeoStackIntegrationManager::ApplyManualOverrideToStatus(const FString& ExtensionId, bool bDisabled)
{
	const int32* IndexPtr = StatusIndexById.Find(ExtensionId);
	if (!IndexPtr || !StartupVerdicts.IsValidIndex(*IndexPtr))
	{
		return;
	}
	const int32 Index = *IndexPtr;
	FNeoStackIntegrationRuntimeStatus& Status = Statuses[Index];
	const FStartupVerdict& Startup = StartupVerdicts[Index];
	const bool bWasRestartRequired = Status.bRestartRequired;

	Status.bManuallyDisabled = bDisabled;

	// Decide the new verdict first; apply state and marker bookkeeping once below.
	ENeoStackIntegrationState NewState = Startup.State;
	FString NewMessage = Startup.Message;
	bool bRestartNow = false;

	switch (Startup.State)
	{
	// Startup checks these before the override, so a toggle cannot change them:
	// keep the actionable reason instead of hiding it.
	case ENeoStackIntegrationState::InvalidManifest:
	case ENeoStackIntegrationState::MigrationPending:
	case ENeoStackIntegrationState::DependencyUnavailable:
	case ENeoStackIntegrationState::BackingPluginMissing:
	case ENeoStackIntegrationState::BackingPluginDisabled:
		break;
	default:
		if (bDisabled)
		{
			// Modules cannot be unloaded mid-session; a loaded module only stops on restart.
			if (Status.bLoaded)
			{
				bRestartNow = true;
				NewState = ENeoStackIntegrationState::RestartRequired;
				NewMessage = TEXT("Disabled by this user's project override. Restart the editor to unload this integration.");
			}
			else
			{
				NewState = ENeoStackIntegrationState::DisabledByOverride;
				NewMessage = TEXT("Disabled by this user's project override.");
			}
		}
		else if (Status.bLoaded
			|| Startup.State == ENeoStackIntegrationState::LoadFailed
			|| Startup.State == ENeoStackIntegrationState::ModuleUnavailable)
		{
			// Loaded this session: back to the startup verdict. Never loaded because
			// startup already tried and failed, or the binary is missing: a restart
			// will not help, so keep saying why.
		}
		else
		{
			Status.bModuleBinaryPresent = FModuleManager::Get().ModuleExists(*Status.Descriptor.ModuleName.ToString());
			if (!Status.bModuleBinaryPresent)
			{
				NewState = ENeoStackIntegrationState::ModuleUnavailable;
				NewMessage = TEXT("Integration module is unavailable in this build.");
			}
			else
			{
				bRestartNow = true;
				NewState = ENeoStackIntegrationState::RestartRequired;
				NewMessage = TEXT("Restart the editor to activate this integration.");
			}
		}
		break;
	}

	Status.bRestartRequired = bRestartNow;
	Status.State = NewState;
	Status.FailureMessage = NewMessage;

	// Restart-marker bookkeeping: record a change that now needs a restart, and
	// withdraw the opposite change when the user reverts before restarting.
	const FString DisableKey = FString::Printf(TEXT("integration:%s:disable"), *ExtensionId);
	const FString EnableKey = FString::Printf(TEXT("integration:%s:enable"), *ExtensionId);
	if (bRestartNow && !bWasRestartRequired)
	{
		FNeoTelemetry::NoteRestartRequiredChange(bDisabled ? DisableKey : EnableKey);
	}
	else if (!bRestartNow && bWasRestartRequired)
	{
		FNeoTelemetry::ClearRestartRequiredChange(DisableKey);
		FNeoTelemetry::ClearRestartRequiredChange(EnableKey);
	}
}

const FNeoStackIntegrationRuntimeStatus* FNeoStackIntegrationManager::FindStatus(const FString& ExtensionId) const
{
	const int32* Index = StatusIndexById.Find(ExtensionId);
	return Index ? &Statuses[*Index] : nullptr;
}

void FNeoStackIntegrationManager::MarkAll(ENeoStackIntegrationState State, const FString& Message)
{
	for (FNeoStackIntegrationRuntimeStatus& Status : Statuses)
	{
		Status.State = State;
		Status.FailureMessage = Message;
	}
}

TArray<int32> FNeoStackIntegrationManager::BuildTopologicalOrder(TSet<int32>& OutCyclicNodes) const
{
	TMap<FString, int32> IndexById;
	TArray<int32> InDegree;
	TArray<TArray<int32>> Dependents;
	InDegree.Init(0, Statuses.Num());
	Dependents.SetNum(Statuses.Num());

	for (int32 Index = 0; Index < Statuses.Num(); ++Index)
	{
		IndexById.Add(Statuses[Index].Descriptor.ExtensionId, Index);
	}
	for (int32 Index = 0; Index < Statuses.Num(); ++Index)
	{
		for (const FString& DependencyId : Statuses[Index].Descriptor.RequiredIntegrations)
		{
			if (const int32* DependencyIndex = IndexById.Find(DependencyId))
			{
				++InDegree[Index];
				Dependents[*DependencyIndex].Add(Index);
			}
		}
	}

	TArray<int32> Ready;
	for (int32 Index = 0; Index < InDegree.Num(); ++Index)
	{
		if (InDegree[Index] == 0)
		{
			Ready.Add(Index);
		}
	}
	Ready.Sort([this](int32 A, int32 B)
	{
		return Statuses[A].Descriptor.ExtensionId < Statuses[B].Descriptor.ExtensionId;
	});

	TArray<int32> Order;
	while (!Ready.IsEmpty())
	{
		const int32 Index = Ready[0];
		Ready.RemoveAt(0, EAllowShrinking::No);
		Order.Add(Index);
		for (int32 Dependent : Dependents[Index])
		{
			if (--InDegree[Dependent] == 0)
			{
				Ready.Add(Dependent);
			}
		}
		Ready.Sort([this](int32 A, int32 B)
		{
			return Statuses[A].Descriptor.ExtensionId < Statuses[B].Descriptor.ExtensionId;
		});
	}

	for (int32 Index = 0; Index < InDegree.Num(); ++Index)
	{
		if (InDegree[Index] > 0)
		{
			OutCyclicNodes.Add(Index);
		}
	}
	return Order;
}

void FNeoStackIntegrationManager::LoadIntegrations()
{
	const UNeoStackIntegrationUserSettings* Settings = GetDefault<UNeoStackIntegrationUserSettings>();
	IPluginManager& PluginManager = IPluginManager::Get();
	FModuleManager& ModuleManager = FModuleManager::Get();

	TSet<int32> CyclicNodes;
	const TArray<int32> Order = BuildTopologicalOrder(CyclicNodes);
	for (int32 Index : CyclicNodes)
	{
		Statuses[Index].State = ENeoStackIntegrationState::InvalidManifest;
		Statuses[Index].FailureMessage = TEXT("Integration dependency graph contains a cycle.");
	}

	for (int32 Index : Order)
	{
		FNeoStackIntegrationRuntimeStatus& Status = Statuses[Index];
		const FNeoStackIntegrationDescriptor& Descriptor = Status.Descriptor;
		Status.bManuallyDisabled = Settings && Settings->IsDisabled(Descriptor.ExtensionId);

		bool bDependenciesReady = true;
		for (const FString& DependencyId : Descriptor.RequiredIntegrations)
		{
			const FNeoStackIntegrationRuntimeStatus* Dependency = FindStatus(DependencyId);
			if (!Dependency || Dependency->State != ENeoStackIntegrationState::Active)
			{
				bDependenciesReady = false;
				Status.FailureMessage = FString::Printf(TEXT("Required integration '%s' is not active."), *DependencyId);
				break;
			}
		}
		if (!bDependenciesReady)
		{
			Status.State = ENeoStackIntegrationState::DependencyUnavailable;
			continue;
		}

		Status.bBackingPluginsInstalled = true;
		Status.bBackingPluginsEnabled = true;
		TArray<FString> MissingPlugins;
		TArray<FString> DisabledPlugins;
		for (const FString& PluginName : Descriptor.RequiredPlugins)
		{
			const bool bInstalled = PluginManager.FindPlugin(PluginName).IsValid();
			const bool bEnabled = PluginManager.FindEnabledPlugin(PluginName).IsValid();
			Status.InstalledPlugins.Add(PluginName, bInstalled);
			Status.EnabledPlugins.Add(PluginName, bEnabled);
			Status.bBackingPluginsInstalled &= bInstalled;
			Status.bBackingPluginsEnabled &= bEnabled;
			if (!bInstalled)
			{
				MissingPlugins.Add(PluginName);
			}
			else if (!bEnabled)
			{
				DisabledPlugins.Add(PluginName);
			}
		}

		if (!Status.bBackingPluginsInstalled)
		{
			Status.State = ENeoStackIntegrationState::BackingPluginMissing;
			Status.FailureMessage = FString::Printf(TEXT("Required plugin(s) not installed: %s"), *FString::Join(MissingPlugins, TEXT(", ")));
			continue;
		}
		if (!Status.bBackingPluginsEnabled)
		{
			Status.State = ENeoStackIntegrationState::BackingPluginDisabled;
			Status.FailureMessage = FString::Printf(TEXT("Required plugin(s) disabled: %s"), *FString::Join(DisabledPlugins, TEXT(", ")));
			continue;
		}
		if (Status.bManuallyDisabled)
		{
			Status.State = ENeoStackIntegrationState::DisabledByOverride;
			Status.FailureMessage = TEXT("Disabled by this user's project override.");
			continue;
		}

		Status.bModuleBinaryPresent = ModuleManager.ModuleExists(*Descriptor.ModuleName.ToString());
		if (!Status.bModuleBinaryPresent)
		{
			Status.State = ENeoStackIntegrationState::ModuleUnavailable;
			Status.FailureMessage = TEXT("Integration module is unavailable in this build.");
			continue;
		}

		Status.bLoadAttempted = true;
		IModuleInterface* Module = ModuleManager.LoadModuleWithFailureReason(
			Descriptor.ModuleName,
			Status.LoadResult,
			ELoadModuleFlags::LogFailures);
		Status.bLoaded = Module != nullptr;
		if (!Status.bLoaded)
		{
			Status.State = ENeoStackIntegrationState::LoadFailed;
			Status.FailureMessage = FString::Printf(
				TEXT("Module '%s' failed to load: %s."),
				*Descriptor.ModuleName.ToString(),
				*ModuleLoadResultToString(Status.LoadResult));
			continue;
		}

		FNeoStackExtensionDescriptor RegisteredDescriptor;
		Status.bActive = FNeoStackExtensionRegistry::Get().FindExtension(Descriptor.ExtensionId, RegisteredDescriptor)
			&& RegisteredDescriptor.State == ENeoStackExtensionState::Active;
		Status.State = Status.bActive ? ENeoStackIntegrationState::Active : ENeoStackIntegrationState::LoadFailed;
		if (!Status.bActive)
		{
			Status.FailureMessage = FString::Printf(TEXT("Module '%s' loaded but did not register an active integration."), *Descriptor.ModuleName.ToString());
		}
	}
}
