#ifndef WITH_NSAI_DYNAMICWIND_INTEGRATION
#define WITH_NSAI_DYNAMICWIND_INTEGRATION 0
#endif
#if WITH_NSAI_DYNAMICWIND_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "DynamicWindExtensionBinding.h"
#include "DynamicWindBridge.h"

namespace
{
	const TCHAR* DynamicWindExtensionId = TEXT("neostack.dynamic_wind");

	FNeoStackExtensionDescriptor BuildDynamicWindDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = DynamicWindExtensionId;
		Descriptor.DisplayName = TEXT("Dynamic Wind");
		Descriptor.ModuleName = TEXT("NSAI_DynamicWind_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Convert Pivot Painter trees into wind-ready skeletal meshes, author Dynamic Wind skeletal data, drive the per-world wind subsystem and place wind-driven instanced foliage (UE 5.7+, experimental DynamicWind plugin).");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("wind"), TEXT("foliage"), TEXT("nanite"), TEXT("world") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_DynamicWindModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildDynamicWindDescriptor());
		Registrar.RegisterLuaBinding(
			DynamicWindExtensionId,
			TEXT("DynamicWind"),
			TArray<FLuaFunctionDoc>(NSAIDynamicWindExtension::GetDynamicWindLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIDynamicWindExtension::BindDynamicWindLua));
	}

	virtual void ShutdownModule() override
	{
		// The per-world wind parameter cache holds no UObject references
		// (FObjectKey + FSoftObjectPath) but must not outlive the module.
		NSAIDynamicWind::ClearWindCache();
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(DynamicWindExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_DynamicWindModule, NSAI_DynamicWind_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIDynamicWindIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIDynamicWindIntegrationUnavailableModule, NSAI_DynamicWind_Integration)
#endif
