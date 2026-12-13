#ifndef WITH_NSAI_MESHTERRAINWATER_INTEGRATION
#define WITH_NSAI_MESHTERRAINWATER_INTEGRATION 0
#endif
#include "Modules/ModuleManager.h"
#if WITH_NSAI_MESHTERRAINWATER_INTEGRATION
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "MeshTerrainWaterBinding.h"
#include "WaterBrushActorInterface.h"
#include "WaterBodyActor.h"
#include "MeshPartition.h"
#include "MeshPartitionWaterModifier.h"
#include "Editor.h"
class FNSAITerrainWaterModule : public IModuleInterface
{
public:
 void StartupModule() override
 {
  FNeoStackExtensionDescriptor D;D.ExtensionId=TEXT("neostack.mesh-terrain-water");D.DisplayName=TEXT("Mesh Terrain Water");
  D.ModuleName=TEXT("NSAI_MeshTerrainWater_Integration");D.Vendor=TEXT("Betide Studio");D.Version=TEXT("0.1.0");D.Category=TEXT("integration");
  D.Description=TEXT("Attach validated lake and river water bodies to Mesh Terrain.");D.State=ENeoStackExtensionState::Active;
  WaterChangedHandle=IWaterBrushActorInterface::GetOnWaterBrushActorChangedEvent().AddRaw(this,&FNSAITerrainWaterModule::OnWaterChanged);
  auto& R=FNeoStackExtensionRegistrar::Get();R.RegisterExtension(D);
  R.RegisterLuaBinding(D.ExtensionId,TEXT("WaterTerrain"),TArray<FLuaFunctionDoc>(NSAIMeshTerrainWater::GetLuaDocs()),FLuaBindingFunc::CreateStatic(&NSAIMeshTerrainWater::BindLua));
 }
 void ShutdownModule() override
 {
  IWaterBrushActorInterface::GetOnWaterBrushActorChangedEvent().Remove(WaterChangedHandle);
  FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(TEXT("neostack.mesh-terrain-water"));
 }
private:
 FDelegateHandle WaterChangedHandle;
 void OnWaterChanged(const IWaterBrushActorInterface::FWaterBrushActorChangedEventParams& Params)
 {
  if(!IsInGameThread()||!GEditor||GEditor->PlayWorld||(Params.PropertyChangedEvent.ChangeType&EPropertyChangeType::Interactive))return;
  auto* Body=Cast<AWaterBody>(Params.WaterBrushActor);
  if(!IsValid(Body)||Body->IsActorBeingDestroyed()||Body->GetWorld()!=GEditor->GetEditorWorldContext().World()||Body->AffectsLandscape())return;
  TArray<UE::MeshPartition::UWaterModifier*> Modifiers;Body->GetComponents(Modifiers);
  for(auto* Modifier:Modifiers)
  {
   auto* Terrain=Modifier->GetAffectedMeshPartition();
   if(!Modifier->IsRegistered()||!IsValid(Terrain)||Terrain->IsActorBeingDestroyed()||Terrain->GetWorld()!=Body->GetWorld())continue;
   // Join ordinary edits' transaction; during Undo only refresh derived cache/history.
   if(!GIsTransacting&&GEditor->IsTransactionActive())Modifier->Modify();
   const TArray<FBox> NoNewBounds;Modifier->OnChanged(NoNewBounds,UE::MeshPartition::EChangeType::StateChange);
  }
 }
};
#else
class FNSAITerrainWaterModule : public IModuleInterface {};
#endif
IMPLEMENT_MODULE(FNSAITerrainWaterModule,NSAI_MeshTerrainWater_Integration)
