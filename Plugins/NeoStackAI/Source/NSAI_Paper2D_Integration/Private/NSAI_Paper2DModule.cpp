#ifndef WITH_NSAI_PAPER2D_INTEGRATION
#define WITH_NSAI_PAPER2D_INTEGRATION 0
#endif
#if WITH_NSAI_PAPER2D_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Paper2DExtensionBinding.h"

namespace
{
	const TCHAR* Paper2DExtensionId = TEXT("neostack.paper2d");

	FNeoStackExtensionDescriptor BuildPaper2DDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = Paper2DExtensionId;
		Descriptor.DisplayName = TEXT("Paper 2D");
		Descriptor.ModuleName = TEXT("NSAI_Paper2D_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("integration");
		Descriptor.Description = TEXT("Author 2D sprite and tile-map content with Paper 2D.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("paper2d"), TEXT("2d") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}
}

class FNSAI_Paper2DModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildPaper2DDescriptor());
		Registrar.RegisterAssetCapability(
			Paper2DExtensionId,
			TEXT("PaperSprite"),
			TEXT("_enrich_paper_sprite"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass()->GetName() == TEXT("PaperSprite");
			});
		Registrar.RegisterAssetCapability(
			Paper2DExtensionId,
			TEXT("PaperFlipbook"),
			TEXT("_enrich_paper_flipbook"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass()->GetName() == TEXT("PaperFlipbook");
			});
		Registrar.RegisterAssetCapability(
			Paper2DExtensionId,
			TEXT("PaperTileSet"),
			TEXT("_enrich_paper_tile_set"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass()->GetName() == TEXT("PaperTileSet");
			});
		Registrar.RegisterAssetCapability(
			Paper2DExtensionId,
			TEXT("PaperTileMap"),
			TEXT("_enrich_paper_tile_map"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass()->GetName() == TEXT("PaperTileMap");
			});
		Registrar.RegisterAssetCapability(
			Paper2DExtensionId,
			TEXT("PaperSpriteAtlas"),
			TEXT("_enrich_paper_sprite_atlas"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass()->GetName() == TEXT("PaperSpriteAtlas");
			});
		Registrar.RegisterAssetCapability(
			Paper2DExtensionId,
			TEXT("PaperTerrainMaterial"),
			TEXT("_enrich_paper_terrain_material"),
			[](UObject* Asset) -> bool
			{
				return Asset && Asset->GetClass()->GetName() == TEXT("PaperTerrainMaterial");
			});
		Registrar.RegisterLuaBinding(
			Paper2DExtensionId,
			TEXT("PaperSprite"),
			TArray<FLuaFunctionDoc>(NSAIPaper2DExtension::GetPaperSpriteLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIPaper2DExtension::BindPaperSpriteLua));
		Registrar.RegisterLuaBinding(
			Paper2DExtensionId,
			TEXT("PaperTileMap"),
			TArray<FLuaFunctionDoc>(NSAIPaper2DExtension::GetPaperTileMapLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIPaper2DExtension::BindPaperTileMapLua));
		Registrar.RegisterLuaBinding(
			Paper2DExtensionId,
			TEXT("PaperLevelActor"),
			TArray<FLuaFunctionDoc>(NSAIPaper2DExtension::GetPaperLevelActorLuaDocs()),
			FLuaBindingFunc::CreateStatic(&NSAIPaper2DExtension::BindPaperLevelActorLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(Paper2DExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_Paper2DModule, NSAI_Paper2D_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIPaper2DIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIPaper2DIntegrationUnavailableModule, NSAI_Paper2D_Integration)
#endif
