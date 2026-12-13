#ifndef WITH_NSAI_DYNAMICMATERIAL_INTEGRATION
#define WITH_NSAI_DYNAMICMATERIAL_INTEGRATION 0
#endif
#if WITH_NSAI_DYNAMICMATERIAL_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "DMTextureSet.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Material/DynamicMaterialInstance.h"

namespace
{
	const TCHAR* DynamicMaterialExtensionId = TEXT("neostack.dynamic_material");

	FNeoStackExtensionDescriptor BuildDynamicMaterialDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = DynamicMaterialExtensionId;
		Descriptor.DisplayName = TEXT("Dynamic Material");
		Descriptor.ModuleName = TEXT("NSAI_DynamicMaterial_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("vfx");
		Descriptor.Description = TEXT("Author Material Designer assets from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("vfx"), TEXT("material-designer"), TEXT("dynamic-material") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAIDynamicMaterialModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar::Get().RegisterExtension(BuildDynamicMaterialDescriptor());
		FNeoStackExtensionRegistrar::Get().RegisterAssetCapability(
			DynamicMaterialExtensionId,
			TEXT("DynamicMaterial"),
			TEXT("_enrich_dynamic_material"),
			[](UObject* Asset)
			{
				return Asset && Asset->IsA<UDynamicMaterialInstance>();
			});
		FNeoStackExtensionRegistrar::Get().RegisterAssetCapability(
			DynamicMaterialExtensionId,
			TEXT("DMTextureSet"),
			TEXT("_enrich_dm_texture_set"),
			[](UObject* Asset)
			{
				return Asset && Asset->IsA<UDMTextureSet>();
			});

		NeoAssetTypeAliases::RegisterAliases({
			{ TEXT("dynamicmaterial"), TEXT("/Script/DynamicMaterial.DynamicMaterialInstance") },
			{ TEXT("materialdesigner"), TEXT("/Script/DynamicMaterial.DynamicMaterialInstance") },
			{ TEXT("dmtextureset"), TEXT("/Script/DynamicMaterialTextureSet.DMTextureSet") },
		});
	}

	virtual void ShutdownModule() override
	{
		NeoAssetTypeAliases::UnregisterAliases({
			TEXT("dynamicmaterial"),
			TEXT("materialdesigner"),
			TEXT("dmtextureset"),
		});
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(DynamicMaterialExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAIDynamicMaterialModule, NSAI_DynamicMaterial_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIDynamicMaterialIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIDynamicMaterialIntegrationUnavailableModule, NSAI_DynamicMaterial_Integration)
#endif
