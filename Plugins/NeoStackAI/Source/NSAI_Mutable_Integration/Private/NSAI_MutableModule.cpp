#ifndef WITH_NSAI_MUTABLE_INTEGRATION
#define WITH_NSAI_MUTABLE_INTEGRATION 0
#endif
#if WITH_NSAI_MUTABLE_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "MutableExtensionBinding.h"
#include "MutableJobs.h"

namespace
{
	const TCHAR* MutableExtensionId = TEXT("neostack.mutable");

	TMap<FString, FString> BuildMutableAssetAliases()
	{
		// Lets core create_asset(path, "customizableobject") reach UCustomizableObjectFactory
		// without touching BlueprintUtils.cpp.
		return {
			{ TEXT("customizableobject"), TEXT("/Script/CustomizableObject.CustomizableObject") },
			{ TEXT("customizableobjectinstance"), TEXT("/Script/CustomizableObject.CustomizableObjectInstance") }
		};
	}

	TArray<FString> BuildMutableAssetAliasNames()
	{
		return { TEXT("customizableobject"), TEXT("customizableobjectinstance") };
	}

	FNeoStackExtensionDescriptor BuildMutableDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = MutableExtensionId;
		Descriptor.DisplayName = TEXT("Mutable");
		Descriptor.ModuleName = TEXT("NSAI_Mutable_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Create, compile, instance and bake Mutable Customizable Objects — character customization assets whose parameters generate skeletal meshes, materials and textures.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("mutable"), TEXT("customizable-object"), TEXT("character") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_MutableModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildMutableAssetAliases());

		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildMutableDescriptor());
		Registrar.RegisterAssetCapability(
			MutableExtensionId,
			TEXT("CustomizableObject"),
			TEXT("_enrich_customizable_object"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass()->GetName() == TEXT("CustomizableObject");
			});
		Registrar.RegisterAssetCapability(
			MutableExtensionId,
			TEXT("CustomizableObjectInstance"),
			TEXT("_enrich_customizable_object_instance"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass()->GetName() == TEXT("CustomizableObjectInstance");
			});
		Registrar.RegisterLuaBinding(
			MutableExtensionId,
			TEXT("Mutable"),
			TArray<FLuaFunctionDoc>(NSAIMutableExtension::GetMutableLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIMutableExtension::BindMutableLua));
		Registrar.RegisterLuaBinding(
			MutableExtensionId,
			TEXT("CustomizableObjectInstance"),
			TArray<FLuaFunctionDoc>(),
			FLuaBindingFunc::CreateStatic(&NSAIMutableExtension::BindMutableInstanceLua));
	}

	virtual void ShutdownModule() override
	{
		NSAIMutableJobs::Shutdown();
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(MutableExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildMutableAssetAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_MutableModule, NSAI_Mutable_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIMutableIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIMutableIntegrationUnavailableModule, NSAI_Mutable_Integration)
#endif
