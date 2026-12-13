// Copyright 2025-2026 Betide Studio. All Rights Reserved.
#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainExtensionBinding.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionModifierComponent.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Engine/Level.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

// Explicit opt-in: run in the one reusable World Partition support fixture with
// -NeoStackRunTerrainFixtureTests. No map/project or on-disk asset is created.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainActorUndoTest,
 "NeoStack.MeshTerrain.ActorCreationAndUndo",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshTerrainActorUndoTest::RunTest(const FString& Parameters)
{
 using namespace UE::MeshPartition;
 if (!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests")))
 {
  AddWarning(TEXT("Not exercised: pass -NeoStackRunTerrainFixtureTests in the dedicated World Partition fixture"));
  return true;
 }
 UWorld* World=GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
 if (!World || !World->GetWorldPartition() || GEditor->PlayWorld || !GEditor->Trans)
 {
  AddError(TEXT("Requires active World Partition editor fixture, no PIE, and transaction buffer"));
  return false;
 }
 TSet<TWeakObjectPtr<AActor>> OriginalActors;
 for (TActorIterator<AActor> It(World); It; ++It) OriginalActors.Add(*It);
 UPackage* LevelPackage=World->PersistentLevel->GetOutermost();
 const bool bWasDirty=LevelPackage->IsDirty();
 // This strong reference keeps the unsaved definition alive while terrain refs
 // are removed/restored by the editor transaction system.
 UPackage* DefinitionPackage=CreatePackage(*FString::Printf(TEXT("/Temp/NeoStackTerrainFixture_%s"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
 TStrongObjectPtr<UMeshPartitionDefinition> Definition(NewObject<UMeshPartitionDefinition>(DefinitionPackage,TEXT("Definition"),RF_Transactional));
 FArrayProperty* Channels=FindFProperty<FArrayProperty>(FChannelMap::StaticStruct(),TEXT("ChannelDescs"));
 if(!Channels){AddError(TEXT("Channel schema unavailable"));return false;}
 FScriptArrayHelper ChannelValues(Channels,Channels->ContainerPtrToValuePtr<void>(&Definition->GetChannelMap()));
 reinterpret_cast<FChannelDesc*>(ChannelValues.GetRawPtr(ChannelValues.AddValue()))->Name=TEXT("BooleanWeightTest");
 ON_SCOPE_EXIT
 {
  TArray<AActor*> ModifiersToDestroy, TerrainsToDestroy;
  for (TActorIterator<AActor> It(World); It; ++It)
  {
   if (OriginalActors.Contains(*It)) continue;
   if (It->IsA<AMeshPartition>()) TerrainsToDestroy.Add(*It);
   else if (auto* C=It->FindComponentByClass<UModifierComponent>())
   {
    AMeshPartition* Terrain=C->GetAffectedMeshPartition();
    if (Terrain && !OriginalActors.Contains(Terrain)) ModifiersToDestroy.Add(*It);
   }
  }
  for (AActor* A : ModifiersToDestroy) { UPackage* P=A->GetPackage(); World->EditorDestroyActor(A,true); if (P != LevelPackage) P->SetDirtyFlag(false); }
  for (AActor* A : TerrainsToDestroy) { UPackage* P=A->GetPackage(); World->EditorDestroyActor(A,true); if (P != LevelPackage) P->SetDirtyFlag(false); }
  LevelPackage->SetDirtyFlag(bWasDirty); DefinitionPackage->SetDirtyFlag(false);
 };
 sol::state Lua; Lua.open_libraries(sol::lib::base,sol::lib::table);
 FLuaSessionData Session;
 NSAIMeshTerrainExtension::BindMeshTerrainLua(Lua,Session);
 Lua["definition_path"]=TCHAR_TO_UTF8(*Definition->GetPathName());
 int32 StageIndex=0;
 auto Run=[&](const char* Script) {
  ++StageIndex;const int32 TraceStart=Session.Trace.Num();
  sol::protected_function_result Result=Lua.safe_script(Script,sol::script_pass_on_error);
  if(!Result.valid()) {
   sol::error Error=Result;AddError(FString::Printf(TEXT("Actor stage %d: %s; script starts: %s"),StageIndex,UTF8_TO_TCHAR(Error.what()),*FString(UTF8_TO_TCHAR(Script)).Left(160)));
   for(int32 I=FMath::Max(TraceStart,Session.Trace.Num()-20);I<Session.Trace.Num();++I)AddError(Session.Trace[I]);
   return false;
  }
  AddInfo(FString::Printf(TEXT("Actor stage %d completed"),StageIndex));return true;
 };
 if (!Run(R"lua(
   before_count = open_mesh_terrain():list('terrains').total
   terrain = assert(create_mesh_terrain({definition=definition_path,quads_x=8,quads_y=8,sections_x=2,sections_y=2,size_x=1000,size_y=1000}))
   terrain_path = terrain.path
   assert(terrain:info().modifier_count == 4)
   assert(open_mesh_terrain():list('terrains').total == before_count + 1)
 )lua")) return false;
 if (!TestTrue(TEXT("Undo terrain creation"),GEditor->UndoTransaction())) return false;
 if (!Run("assert(open_mesh_terrain():list('terrains').total == before_count)")) return false;
 if (!TestTrue(TEXT("Redo terrain creation"),GEditor->RedoTransaction())) return false;
 if (!Run(R"lua(
   terrain = assert(open_mesh_terrain(terrain_path))
   assert(terrain:info().modifier_count == 4)
   noise = assert(terrain:add('noise',{properties={Intensity=120,FBMOctaves=3}}))
   assert(noise.numeric_properties.Intensity == 120)
   assert(terrain:configure(noise.id,{Intensity=240}).numeric_properties.Intensity == 240)
 )lua")) return false;
 if (!TestTrue(TEXT("Undo noise settings"),GEditor->UndoTransaction())) return false;
 if (!Run("assert(terrain:configure(noise.id,{}).numeric_properties.Intensity == 120)")) return false;
 if (!TestTrue(TEXT("Redo noise settings"),GEditor->RedoTransaction())) return false;
 sol::table Noise=Lua["noise"];
 const std::string NoisePath=Noise.get<std::string>("id");
 UModifierComponent* NoiseComponent=FindObject<UModifierComponent>(nullptr,UTF8_TO_TCHAR(NoisePath.c_str()));
 if (!TestNotNull(TEXT("noise component for dirty checks"),NoiseComponent)) return false;
 UPackage* NoisePackage=NoiseComponent->GetPackage(); NoisePackage->SetDirtyFlag(false);
 if (!Run("assert(terrain:configure_common(noise.id,{})); assert(terrain:configure(noise.id,{Intensity=240}))")) return false;
 TestFalse(TEXT("no-op common and noise settings preserve clean package"),NoisePackage->IsDirty());
 if (!Run("assert(terrain:configure_common(noise.id,{disabled=true}).disabled == true)")) return false;
 TestTrue(TEXT("serialized disabled flag dirties actor package"),NoisePackage->IsDirty());
 if (!TestTrue(TEXT("Undo serialized disabled flag"),GEditor->UndoTransaction())) return false;
 if (!Run("assert(terrain:configure_common(noise.id,{}).disabled == false)")) return false;
 if (!Run(R"lua(
   assert(terrain:configure(noise.id,{}).numeric_properties.Intensity == 240)
   assert(terrain:configure(noise.id,{Intensity=600,FBMOctaves=17}) == nil)
   assert(terrain:configure(noise.id,{}).numeric_properties.Intensity == 240)
   assert(terrain:remove(noise.id))
   assert(terrain:info().modifier_count == 4)
 )lua")) return false;
 if (!TestTrue(TEXT("Undo noise deletion"),GEditor->UndoTransaction())) return false;
 if(!Run(R"lua(
  boolean=assert(terrain:add('boolean',{mesh='/Engine/BasicShapes/Cube.Cube',operation='subtract',embedding='inside',ExpandOperatorBounds={z=250},bWeldSharedEdges=false,WeightChannels={{channel="BooleanWeightTest",source="constant",value=.25}}}))
  assert(boolean.operation=='Subtract')
  original_weights=boolean.boolean_properties.WeightChannels
  assert(boolean.boolean_properties.ToolMeshEmbedding=='Inside')
 )lua"))return false;
 sol::table Boolean=Lua["boolean"];const std::string BooleanPath=Boolean.get<std::string>("id");
 auto* BooleanComponent=FindObject<UModifierComponent>(nullptr,UTF8_TO_TCHAR(BooleanPath.c_str()));
 if(!TestNotNull(TEXT("Boolean component"),BooleanComponent))return false;
 BooleanComponent->GetPackage()->SetDirtyFlag(false);
 if(!Run(R"lua(
  assert(terrain:configure_boolean(boolean.id,{operation='subtract',embedding='inside',ExpandOperatorBounds={z=250},bWeldSharedEdges=false,WeightChannels={{channel="BooleanWeightTest",source="constant",value=.25}}}))
  assert(terrain:configure_boolean(boolean.id,{operation='trim',TargetWindingThreshold=2})==nil)
  assert(terrain:configure_boolean(boolean.id,{operation='trim',mesh='/NoSuch/Mesh'})==nil)
  assert(terrain:configure_boolean(boolean.id,{operation='trim',WeightChannels={{channel='Missing',source='constant',value=1}}})==nil)
  assert(terrain:configure_boolean(boolean.id,{}).operation=='Subtract')
 )lua"))return false;
 TestFalse(TEXT("Boolean no-op and rejected mixed edits leave package clean"),BooleanComponent->GetPackage()->IsDirty());
 if(!Run("assert(terrain:configure_boolean(boolean.id,{operation='trim',embedding='outside',bWeldSharedEdges=true,WeightChannels={}}).operation=='Trim')"))return false;
 if(!TestTrue(TEXT("Undo typed Boolean settings"),GEditor->UndoTransaction()))return false;
 if(!Run("local b=terrain:configure_boolean(boolean.id,{});assert(b.operation=='Subtract');assert(b.boolean_properties.ToolMeshEmbedding=='Inside');assert(b.boolean_properties.bWeldSharedEdges=='False');assert(b.boolean_properties.WeightChannels==original_weights)"))return false;
 if(!TestTrue(TEXT("Redo typed Boolean settings"),GEditor->RedoTransaction()))return false;
 if(!Run("assert(terrain:configure_boolean(boolean.id,{}).operation=='Trim'); assert(terrain:remove(boolean.id)); assert(terrain:info().modifier_count==5)"))return false;
 // Generic modifier family: a remesh modifier created by kind with reflected settings.
 if(!Run(R"lua(
  local types=terrain:list('modifier_types',{limit=100}).items
  local remesh; for _,t in ipairs(types) do if t.kind=='remesh' then remesh=t end end
  assert(remesh and remesh.creatable and remesh.properties.TargetEdgeLength, 'remesh kind should be discoverable with reflected settings')
  assert(terrain:add('no_such_modifier_kind')==nil)
  assert(terrain:add('remesh',{properties={TargetEdgeLength='not a number'}})==nil)
  assert(terrain:add('remesh',{properties={NoSuchProperty=1}})==nil)
  assert(terrain:add('remesh',{mesh='/Engine/BasicShapes/Cube.Cube'})==nil, 'remesh is not mesh based')
  generic=assert(terrain:add('remesh',{properties={TargetEdgeLength=250,SmoothingStrength=0.5}}))
  assert(generic.kind=='remesh' and generic.properties.TargetEdgeLength=='250.000000', generic.properties.TargetEdgeLength)
  assert(terrain:info().modifier_count==6)
 )lua"))return false;
 sol::table Generic=Lua["generic"];const std::string GenericPath=Generic.get<std::string>("id");
 auto* GenericComponent=FindObject<UModifierComponent>(nullptr,UTF8_TO_TCHAR(GenericPath.c_str()));
 if(!TestNotNull(TEXT("Generic modifier component"),GenericComponent))return false;
 GenericComponent->GetPackage()->SetDirtyFlag(false);
 if(!Run(R"lua(
  assert(terrain:configure_modifier(generic.id,{properties={TargetEdgeLength='bad'}})==nil)
  assert(terrain:configure_modifier(generic.id,{properties={Nope=1}})==nil)
  assert(terrain:configure_modifier(generic.id,{}).properties.TargetEdgeLength=='250.000000')
 )lua"))return false;
 TestFalse(TEXT("Rejected generic edits and no-op leave package clean"),GenericComponent->GetPackage()->IsDirty());
 if(!Run("assert(terrain:configure_modifier(generic.id,{properties={TargetEdgeLength=125}}).properties.TargetEdgeLength=='125.000000')"))return false;
 if(!TestTrue(TEXT("Undo generic modifier settings"),GEditor->UndoTransaction()))return false;
 if(!Run("assert(terrain:configure_modifier(generic.id,{}).properties.TargetEdgeLength=='250.000000')"))return false;
 if(!TestTrue(TEXT("Redo generic modifier settings"),GEditor->RedoTransaction()))return false;
 if(!Run("assert(terrain:configure_modifier(generic.id,{}).properties.TargetEdgeLength=='125.000000'); assert(terrain:remove(generic.id)); assert(terrain:info().modifier_count==5)"))return false;
 if(!TestTrue(TEXT("Undo generic modifier removal"),GEditor->UndoTransaction()))return false;
 if(!Run("assert(terrain:info().modifier_count==6)"))return false;
 if(!TestTrue(TEXT("Redo generic modifier removal"),GEditor->RedoTransaction()))return false;
 return Run("assert(terrain:info().modifier_count==5)");
}
#endif
