// Copyright 2026 Betide Studio. All Rights Reserved.
#ifndef WITH_NSAI_VEGETATION_INTEGRATION
#define WITH_NSAI_VEGETATION_INTEGRATION 0
#endif
#include "VegetationGenerationJobs.h"

#if WITH_NSAI_VEGETATION_INTEGRATION

#include "NSAIPCGStandaloneGeneration.h"
#include "VegetationExtensionBinding.h"

#include "DataTypes/PVData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Interfaces/IPluginManager.h"
#include "PCGData.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGSettings.h"
#include "ProceduralVegetation.h"

namespace NSAIVegetationJobs
{
	bool IsSupported(FString& OutReason)
	{
		if (!NSAIPCGStandalone::IsSupported())
		{
			OutReason = TEXT("vegetation generation requires UE 5.8+ (PCG execution sources)");
			return false;
		}
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ProceduralVegetationEditor"));
		if (!Plugin.IsValid() || !Plugin->IsEnabled())
		{
			OutReason = TEXT("the ProceduralVegetationEditor plugin is not enabled");
			return false;
		}
		return true;
	}

	int32 Start(UProceduralVegetationInterface* Vegetation, int32 Seed, bool bInspect, FString& OutError)
	{
		if (!IsSupported(OutError))
		{
			return 0;
		}
		if (!Vegetation)
		{
			OutError = TEXT("vegetation asset required");
			return 0;
		}
		UPCGGraphInterface* GraphInterface = Vegetation->GetGraph();
		if (!GraphInterface || !GraphInterface->GetGraph())
		{
			OutError = TEXT("the vegetation asset has no graph (CreateGraph was never called on it)");
			return 0;
		}

		NSAIPCGStandalone::FStartOptions Options;
		Options.Seed = Seed;
		Options.Kind = TEXT("vegetation");
		// UProceduralVegetationGraph forces bIsStandaloneGraph=false (ProceduralVegetation.h:19); the registry
		// only honours this flag for that class (NonStandaloneAllowedGraphClassPath).
		Options.bAllowNonStandaloneGraph = true;
		Options.bEnableInspection = bInspect;
		if (bInspect)
		{
			UClass* ExportClass = FindObject<UClass>(nullptr, NSAIVegetationExtension::ExportSettingsClassPath());
			Options.InspectNodeFilter = [ExportClass](const UPCGNode* Node) -> bool
			{
				const UPCGSettings* Settings = Node ? Node->GetSettings() : nullptr;
				return Settings && ExportClass && Settings->GetClass()->IsChildOf(ExportClass);
			};
			// Mirrors FPVEditor::OnExport (PVEditor.cpp:799-815): the export node input must be a UPVMeshData
			// whose collection carries a Foliage group for foliage export. UPVMeshData is not exported, so the
			// class is matched by name; UPVData (exported) gives the collection.
			Options.InspectDataExtra = [](const UPCGData* Data, TArray<TPair<FString, FString>>& OutExtra)
			{
				const UPVData* PVData = Cast<UPVData>(Data);
				if (!PVData)
				{
					return;
				}
				OutExtra.Add(TPair<FString, FString>(TEXT("data_class"), PVData->GetClass()->GetName()));
				if (PVData->GetClass()->GetName() == TEXT("PVMeshData"))
				{
					OutExtra.Add(TPair<FString, FString>(TEXT("mesh_data"), TEXT("true")));
				}
				const TSharedPtr<FManagedArrayCollection>& Collection = PVData->GetSharedCollection();
				if (!Collection.IsValid())
				{
					OutExtra.Add(TPair<FString, FString>(TEXT("collection"), TEXT("none")));
					return;
				}
				for (const FName& Group : Collection->GroupNames())
				{
					OutExtra.Add(TPair<FString, FString>(FString::Printf(TEXT("group:%s"), *Group.ToString()), FString::FromInt(Collection->NumElements(Group))));
				}
				if (Collection->HasGroup(FName(TEXT("Foliage"))))
				{
					OutExtra.Add(TPair<FString, FString>(TEXT("has_foliage"), TEXT("true")));
				}
			};
		}
		return NSAIPCGStandalone::Start(GraphInterface, Options, OutError);
	}
}

#else // !WITH_NSAI_VEGETATION_INTEGRATION

namespace NSAIVegetationJobs
{
	bool IsSupported(FString& OutReason)
	{
		OutReason = TEXT("vegetation integration requires UE 5.8+ and the ProceduralVegetationEditor plugin");
		return false;
	}

	int32 Start(UProceduralVegetationInterface* /*Vegetation*/, int32 /*Seed*/, bool /*bInspect*/, FString& OutError)
	{
		IsSupported(OutError);
		return 0;
	}
}

#endif // WITH_NSAI_VEGETATION_INTEGRATION
