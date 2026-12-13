#ifndef WITH_NSAI_WAVETABLE_INTEGRATION
#define WITH_NSAI_WAVETABLE_INTEGRATION 0
#endif
#if WITH_NSAI_WAVETABLE_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "WaveTableExtensionBinding.h"

namespace
{
	const TCHAR* WaveTableExtensionId = TEXT("neostack.wavetable");

	TMap<FString, FString> BuildWaveTableAssetAliases()
	{
		return {
			{ TEXT("wavetablebank"), TEXT("/Script/WaveTable.WaveTableBank") },
			{ TEXT("wave_table_bank"), TEXT("/Script/WaveTable.WaveTableBank") }
		};
	}

	TArray<FString> BuildWaveTableAssetAliasNames()
	{
		return { TEXT("wavetablebank"), TEXT("wave_table_bank") };
	}

	FNeoStackExtensionDescriptor BuildWaveTableDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = WaveTableExtensionId;
		Descriptor.DisplayName = TEXT("WaveTable");
		Descriptor.ModuleName = TEXT("NSAI_WaveTable_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("audio");
		Descriptor.Description = TEXT("Author UE WaveTable banks and inspect generated table data.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("audio"), TEXT("wavetable") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_WaveTableModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildWaveTableAssetAliases());

		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildWaveTableDescriptor());
		Registrar.RegisterAssetCapability(
			WaveTableExtensionId,
			TEXT("WaveTableBank"),
			TEXT("_enrich_wave_table_bank"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass()->GetName() == TEXT("WaveTableBank");
			});
		Registrar.RegisterLuaBinding(
			WaveTableExtensionId,
			TEXT("WaveTableBank"),
			TArray<FLuaFunctionDoc>(NSAIWaveTableExtension::GetWaveTableLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIWaveTableExtension::BindWaveTableLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(WaveTableExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildWaveTableAssetAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_WaveTableModule, NSAI_WaveTable_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIWaveTableIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIWaveTableIntegrationUnavailableModule, NSAI_WaveTable_Integration)
#endif
