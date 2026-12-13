#ifndef WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
#define WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION 0
#endif
#if WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "GameplayCamerasExtensionBinding.h"

#include "Core/CameraAsset.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraRigProxyAsset.h"
#include "Core/CameraShakeAsset.h"
#include "Core/CameraVariableCollection.h"

namespace
{
	const TCHAR* GameplayCamerasExtensionId = TEXT("neostack.gameplay_cameras");

	// create_asset(path, "camerashakeasset") etc. reach the engine factories through core
	// CreateAssetGeneric; the aliases only add lowercase spellings next to the existing
	// "cameraasset"/"camerarigasset" ones (BlueprintUtils.cpp asset alias table).
	TMap<FString, FString> BuildAliases()
	{
		return {
			{ TEXT("camerashakeasset"), TEXT("/Script/GameplayCameras.CameraShakeAsset") },
			{ TEXT("camerarigproxyasset"), TEXT("/Script/GameplayCameras.CameraRigProxyAsset") },
			{ TEXT("cameravariablecollection"), TEXT("/Script/GameplayCameras.CameraVariableCollection") },
		};
	}

	TArray<FString> BuildAliasNames()
	{
		return { TEXT("camerashakeasset"), TEXT("camerarigproxyasset"), TEXT("cameravariablecollection") };
	}

	FNeoStackExtensionDescriptor BuildDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = GameplayCamerasExtensionId;
		Descriptor.DisplayName = TEXT("Gameplay Cameras");
		Descriptor.ModuleName = TEXT("NSAI_GameplayCameras_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Author Gameplay Cameras assets (camera, rig, rig proxy, shake, variable collection), edit camera rig node trees and transitions, place Gameplay Camera actors and read the active camera rig back in PIE.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("cameras"), TEXT("gameplay") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	template <typename TAssetClass>
	TFunction<bool(UObject*)> OwnsClass()
	{
		return [](UObject* Asset) -> bool
		{
			return Asset && Asset->IsA(TAssetClass::StaticClass());
		};
	}
}

class FNSAI_GameplayCamerasModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildAliases());

		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildDescriptor());
		Registrar.RegisterAssetCapability(GameplayCamerasExtensionId, TEXT("CameraAsset"),
			TEXT("_enrich_camera_asset"), OwnsClass<UCameraAsset>());
		Registrar.RegisterAssetCapability(GameplayCamerasExtensionId, TEXT("CameraRigAsset"),
			TEXT("_enrich_camera_rig"), OwnsClass<UCameraRigAsset>());
		Registrar.RegisterAssetCapability(GameplayCamerasExtensionId, TEXT("CameraShakeAsset"),
			TEXT("_enrich_camera_shake"), OwnsClass<UCameraShakeAsset>());
		Registrar.RegisterAssetCapability(GameplayCamerasExtensionId, TEXT("CameraVariableCollection"),
			TEXT("_enrich_camera_variables"), OwnsClass<UCameraVariableCollection>());
		Registrar.RegisterAssetCapability(GameplayCamerasExtensionId, TEXT("CameraRigProxyAsset"),
			TEXT("_enrich_camera_rig_proxy"), OwnsClass<UCameraRigProxyAsset>());
		Registrar.RegisterLuaBinding(
			GameplayCamerasExtensionId,
			TEXT("GameplayCameras"),
			TArray<FLuaFunctionDoc>(NSAIGameplayCamerasExtension::GetLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIGameplayCamerasExtension::BindLua));
		// The generic add_node/connect graph bridge is deliberately not registered: camera rig
		// graphs (UObjectTreeGraph) only exist while the asset editor is open and the verbs must
		// never open editors. The rig handle edits the object tree directly instead.
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(GameplayCamerasExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_GameplayCamerasModule, NSAI_GameplayCameras_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIGameplayCamerasIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIGameplayCamerasIntegrationUnavailableModule, NSAI_GameplayCameras_Integration)
#endif
