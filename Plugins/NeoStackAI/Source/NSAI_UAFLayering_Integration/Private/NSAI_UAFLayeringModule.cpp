// Copyright 2026 Betide Studio. All Rights Reserved.
#ifndef WITH_NSAI_UAFLAYERING_INTEGRATION
#define WITH_NSAI_UAFLAYERING_INTEGRATION 0
#endif
#if WITH_NSAI_UAFLAYERING_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "UAFLayeringExtensionBinding.h"

namespace
{
	const TCHAR* UAFLayeringExtensionId = TEXT("neostack.uaf_layering");

	TMap<FString, FString> BuildUAFLayeringAssetAliases()
	{
		return {
			{ TEXT("uaflayerstack"), TEXT("/Script/UAFLayering.UAFLayerStack") },
			{ TEXT("uaf_layer_stack"), TEXT("/Script/UAFLayering.UAFLayerStack") }
		};
	}

	TArray<FString> BuildUAFLayeringAssetAliasNames()
	{
		return { TEXT("uaflayerstack"), TEXT("uaf_layer_stack") };
	}

	FNeoStackExtensionDescriptor BuildUAFLayeringDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = UAFLayeringExtensionId;
		Descriptor.DisplayName = TEXT("UAF Layering");
		Descriptor.ModuleName = TEXT("NSAI_UAFLayering_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Author UAF Layer Stack assets (layers, weights, blend times), bind them to actors and drive layer enable/disable/weight events at runtime (UE 5.8, experimental).");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("uaf"), TEXT("animation"), TEXT("layering") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_UAFLayeringModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// create_asset(path, "UAFLayerStack") already reaches UUAFLayerStackFactory through the
		// core factory scan; the aliases make the lower-case / snake_case spellings resolve too.
		NeoAssetTypeAliases::RegisterAliases(BuildUAFLayeringAssetAliases());

		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildUAFLayeringDescriptor());
		Registrar.RegisterAssetCapability(
			UAFLayeringExtensionId,
			TEXT("UAFLayerStack"),
			TEXT("_enrich_uaf_layerstack"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass()->GetName() == TEXT("UAFLayerStack");
			});
		Registrar.RegisterLuaBinding(
			UAFLayeringExtensionId,
			TEXT("UAFLayering"),
			TArray<FLuaFunctionDoc>(NSAIUAFLayeringExtension::GetUAFLayeringLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIUAFLayeringExtension::BindUAFLayeringLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(UAFLayeringExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildUAFLayeringAssetAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_UAFLayeringModule, NSAI_UAFLayering_Integration)

#else
#include "Modules/ModuleManager.h"
// UE < 5.8 or UAFLayering plugin unavailable: empty stub. The Lua suite skips when
// uaf_layerstack_support is not a function.
class FNSAIUAFLayeringIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIUAFLayeringIntegrationUnavailableModule, NSAI_UAFLayering_Integration)
#endif
