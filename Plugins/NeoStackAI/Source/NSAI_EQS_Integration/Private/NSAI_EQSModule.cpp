#ifndef WITH_NSAI_EQS_INTEGRATION
#define WITH_NSAI_EQS_INTEGRATION 0
#endif
#if WITH_NSAI_EQS_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Lua/LuaGraphResolverExtension.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "EQSExtensionBinding.h"

namespace
{
	const TCHAR* EQSExtensionId = TEXT("neostack.eqs");

	FNeoStackExtensionDescriptor BuildEQSDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = EQSExtensionId;
		Descriptor.DisplayName = TEXT("Environment Query System");
		Descriptor.ModuleName = TEXT("NSAI_EQS_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Build EQS queries — generators, tests, and contexts AI uses to make perception-based decisions.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("eqs"), TEXT("ai") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_EQSModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildEQSDescriptor());
		Registrar.RegisterAssetCapability(
			EQSExtensionId,
			TEXT("EQS"),
			TEXT("_enrich_eqs"),
			[](UObject* Asset) -> bool
			{
				return Cast<UEnvQuery>(Asset) != nullptr;
			},
			[](UObject* Asset, TArray<FResolvedGraphInfo>& OutGraphs) -> bool
			{
				UEnvQuery* Query = Cast<UEnvQuery>(Asset);
				if (!Query) return false;
#if WITH_EDITORONLY_DATA
				if (!Query->EdGraph)
				{
					LuaGraphResolver::EnsureEditorGraphViaEditorOpen(Asset, [](UObject* A) -> UEdGraph*
					{
						return Cast<UEnvQuery>(A)->EdGraph;
					});
				}
				if (Query->EdGraph)
				{
					OutGraphs.Add(FResolvedGraphInfo(TEXT("EnvironmentQuery"), Query->EdGraph));
				}
#endif
				return true;
			});
		Registrar.RegisterLuaBinding(
			EQSExtensionId,
			TEXT("EQS"),
			TArray<FLuaFunctionDoc>(NSAIEQSExtension::GetEQSLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIEQSExtension::BindEQSLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(EQSExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_EQSModule, NSAI_EQS_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIEQSIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIEQSIntegrationUnavailableModule, NSAI_EQS_Integration)
#endif
