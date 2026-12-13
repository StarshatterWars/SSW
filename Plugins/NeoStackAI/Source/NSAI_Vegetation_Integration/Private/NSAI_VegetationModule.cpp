#ifndef WITH_NSAI_VEGETATION_INTEGRATION
#define WITH_NSAI_VEGETATION_INTEGRATION 0
#endif
#if WITH_NSAI_VEGETATION_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "VegetationExtensionBinding.h"

namespace
{
	const TCHAR* VegetationExtensionId = TEXT("neostack.vegetation");

	TMap<FString, FString> BuildVegetationAssetAliases()
	{
		return {
			{ TEXT("proceduralvegetation"), TEXT("/Script/ProceduralVegetation.ProceduralVegetation") },
			{ TEXT("vegetation"), TEXT("/Script/ProceduralVegetation.ProceduralVegetation") },
			{ TEXT("pve"), TEXT("/Script/ProceduralVegetation.ProceduralVegetation") },
			{ TEXT("proceduralvegetationpreset"), TEXT("/Script/ProceduralVegetation.ProceduralVegetationPreset") },
			{ TEXT("pvwindsettings"), TEXT("/Script/ProceduralVegetation.PVWindSettings") }
		};
	}

	TArray<FString> BuildVegetationAssetAliasNames()
	{
		return { TEXT("proceduralvegetation"), TEXT("vegetation"), TEXT("pve"), TEXT("proceduralvegetationpreset"), TEXT("pvwindsettings") };
	}

	FNeoStackExtensionDescriptor BuildVegetationDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = VegetationExtensionId;
		Descriptor.DisplayName = TEXT("Procedural Vegetation");
		Descriptor.ModuleName = TEXT("NSAI_Vegetation_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Author Procedural Vegetation Editor assets (UE 5.8+): inner PCG graph editing, export-node settings, generation jobs and the editor export command.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("vegetation"), TEXT("pcg"), TEXT("procedural"), TEXT("world") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_VegetationModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildVegetationAssetAliases());

		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildVegetationDescriptor());
		NSAIVegetationExtension::RegisterCapabilities(Registrar, VegetationExtensionId);
		Registrar.RegisterLuaBinding(
			VegetationExtensionId,
			TEXT("Vegetation"),
			TArray<FLuaFunctionDoc>(NSAIVegetationExtension::GetVegetationLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIVegetationExtension::BindVegetationLua));
	}

	virtual void ShutdownModule() override
	{
		// Generation jobs live in the shared NSAI_PCG_Integration registry and are cancelled by its shutdown.
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(VegetationExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildVegetationAssetAliasNames());
	}
};
IMPLEMENT_MODULE(FNSAI_VegetationModule, NSAI_Vegetation_Integration)

#else
#include "Modules/ModuleManager.h"
// UE 5.7 and older, or the ProceduralVegetationEditor plugin is absent: no vegetation verbs are
// bound; Lua suites skip on type(vegetation_support) ~= "function".
class FNSAIVegetationIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIVegetationIntegrationUnavailableModule, NSAI_Vegetation_Integration)
#endif
