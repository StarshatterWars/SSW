#ifndef WITH_NSAI_MOVER_INTEGRATION
#define WITH_NSAI_MOVER_INTEGRATION 0
#endif
#if WITH_NSAI_MOVER_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "MoverExtensionBinding.h"

namespace
{
	const TCHAR* MoverExtensionId = TEXT("neostack.mover");

	FNeoStackExtensionDescriptor BuildMoverDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = MoverExtensionId;
		Descriptor.DisplayName = TEXT("Mover");
		Descriptor.ModuleName = TEXT("NSAI_Mover_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Mover 2.0 movement components: inspect and author movement modes, queue layered moves, movement modifiers and instant effects, and verify velocity/mode changes in Play In Editor.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("mover"), TEXT("gameplay"), TEXT("movement"), TEXT("playtest") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_MoverModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildMoverDescriptor());
		// Mover has no asset type of its own (movement lives on components), so
		// there is no RegisterAssetCapability call; the surface is the mover_*
		// globals plus the mover_find() handle.
		Registrar.RegisterLuaBinding(
			MoverExtensionId,
			TEXT("Mover"),
			TArray<FLuaFunctionDoc>(NSAIMoverExtension::GetMoverLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIMoverExtension::BindMoverLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(MoverExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_MoverModule, NSAI_Mover_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIMoverIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIMoverIntegrationUnavailableModule, NSAI_Mover_Integration)
#endif
