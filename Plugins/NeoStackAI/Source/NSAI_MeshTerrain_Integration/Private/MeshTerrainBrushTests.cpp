#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainImportBinding.h"
#include "MeshTerrainEditBinding.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Modifiers/MeshPartitionProjectSculptLayersModifier.h"
#include "UDynamicMesh.h"
#include "DynamicMesh/DynamicMeshSculptLayers.h"
#include "UObject/UnrealType.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainBrushTest,"NeoStack.MeshTerrain.NativeDragPinchKelvinBrushes",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainBrushTest::RunTest(const FString& Parameters)
{
 using namespace UE::Geometry;using namespace UE::MeshPartition;using namespace NSAIMeshTerrainImport;
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))){AddWarning(TEXT("Dedicated fixture flag required"));return true;}
 auto* W=GEditor?GEditor->GetEditorWorldContext().World():nullptr;if(!W||!W->GetWorldPartition()||GEditor->PlayWorld)return false;
 TSet<TWeakObjectPtr<AActor>> Before;for(TActorIterator<AActor> It(W);It;++It)Before.Add(*It);auto* LP=W->PersistentLevel->GetPackage();const bool Dirty=LP->IsDirty();auto* P=CreatePackage(*FString::Printf(TEXT("/Temp/Brush_%s"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));TStrongObjectPtr<UMeshPartitionDefinition> Definition(NewObject<UMeshPartitionDefinition>(P,TEXT("Definition"),RF_Transactional));
 ON_SCOPE_EXIT{TArray<AActor*> Actors,Terrains;for(TActorIterator<AActor> It(W);It;++It)if(!Before.Contains(*It)){if(It->IsA<AMeshPartition>())Terrains.Add(*It);else if(It->FindComponentByClass<UModifierComponent>())Actors.Add(*It);}Actors.Append(Terrains);for(auto* A:Actors){auto* AP=A->GetPackage();if(W->EditorDestroyActor(A,true)&&AP!=LP)AP->SetDirtyFlag(false);}LP->SetDirtyFlag(Dirty);P->SetDirtyFlag(false);};
 FDynamicMesh3 Mesh;Mesh.EnableTriangleGroups();Mesh.EnableAttributes();Mesh.Attributes()->EnableMaterialID();Mesh.Attributes()->SetNumWeightLayers(1);Mesh.Attributes()->GetWeightLayer(0)->SetName(TEXT("Grass"));
 for(int Y=0;Y<5;++Y)for(int X=0;X<5;++X){int V=Mesh.AppendVertex(FVector3d((X-2)*25,(Y-2)*25,0));float Weight=V*.01f;Mesh.Attributes()->GetWeightLayer(0)->SetValue(V,&Weight);}
 for(int Y=0;Y<4;++Y)for(int X=0;X<4;++X){int A=Y*5+X;Mesh.AppendTriangle(A,A+1,A+6);Mesh.AppendTriangle(A,A+6,A+5);}
 const FTransform Transform(FRotator(0,90,0),FVector(100,200,300),FVector(2));TArray<FSourceSection> Sections;auto& Section=Sections.AddDefaulted_GetRef();Section.Mesh=Mesh;Section.WorldTransform=Transform;
 FLuaSessionData Session;AMeshPartition* Terrain=nullptr;TArray<FString> IDs;FString Error;if(!CommitSources(nullptr,Definition.Get(),MoveTemp(Sections),TEXT("Brush fixture"),Session,Terrain,IDs,Error)){AddError(Error);return false;}auto* Source=FindObject<UMeshProviderModifier>(nullptr,*IDs[0]);if(!Source)return false;const FDynamicMesh3 Original=*Source->GetMesh();
 sol::state Lua;Lua.open_libraries(sol::lib::base,sol::lib::string);NSAIMeshTerrainEdit::BindLua(Lua,Session);Lua["source_id"]=TCHAR_TO_UTF8(*IDs[0]);
 auto Run=[&](const FString& Code){auto R=Lua.safe_script(TCHAR_TO_UTF8(*Code),sol::script_pass_on_error);if(!R.valid()){sol::error E=R;AddError(UTF8_TO_TCHAR(E.what()));return false;}return true;};
 const FString Prefix=TEXT("local s=assert(open_mesh_terrain_source(source_id));");
 auto CheckWeightsBoundaries=[&](){bool Good=true;for(int V:Original.VertexIndicesItr()){float A=0,B=0;Original.Attributes()->GetWeightLayer(0)->GetValue(V,&A);Source->GetMesh()->Attributes()->GetWeightLayer(0)->GetValue(V,&B);Good&=TestEqual(TEXT("paint channel retained"),B,A);if(Original.IsBoundaryVertex(V))Good&=TestTrue(TEXT("source boundaries locked"),Source->GetMesh()->GetVertex(V)==Original.GetVertex(V));}return Good;};
 auto UndoOriginal=[&](){if(!TestTrue(TEXT("native brush Undo"),GEditor->UndoTransaction()))return false;for(int V:Original.VertexIndicesItr())if(!TestTrue(TEXT("Undo restores each vertex"),Source->GetMesh()->GetVertex(V)==Original.GetVertex(V)))return false;return true;};
 const FString Common=TEXT("center={x=100,y=200,z=300},radius=200,falloff=0");
 if(!Run(Prefix+TEXT("assert(s:sculpt({brush='move',")+Common+TEXT(",end_center={x=100,y=200,z=310}}))")))return false;
 TestTrue(TEXT("move center displacement equals exact world drag"),Transform.TransformPosition(Source->GetMesh()->GetVertex(12)).Equals(FVector(100,200,310),1e-8));if(!CheckWeightsBoundaries())return false;const FDynamicMesh3 Moved=*Source->GetMesh();if(!UndoOriginal())return false;if(!TestTrue(TEXT("move Redo"),GEditor->RedoTransaction()))return false;TestTrue(TEXT("Redo restores displacement"),Source->GetMesh()->GetVertex(12)==Moved.GetVertex(12));if(!UndoOriginal())return false;
 if(!Run(Prefix+TEXT("assert(s:sculpt({brush='pinch',")+Common+TEXT(",normal={x=0,y=0,z=1},strength=0.5,delta_time=0.03}))")))return false;
 const double Expected=25-(1-.25-.0001)*100*.5*.03*3;TestTrue(TEXT("pinch native linear falloff displacement"),Source->GetMesh()->GetVertex(13).Equals(FVector3d(Expected,0,0),1e-8));if(!CheckWeightsBoundaries()||!UndoOriginal())return false;
 for(const FString& Brush:TArray<FString>{TEXT("kelvin_pull"),TEXT("kelvin_sharp_pull"),TEXT("kelvin_scale"),TEXT("kelvin_twist")})
 {
  const bool Drag=Brush.Contains(TEXT("pull"));const FString Extra=Drag?TEXT(",end_center={x=100,y=200,z=310}"):Brush==TEXT("kelvin_twist")?TEXT(",normal={x=0,y=0,z=1},kelvin_strength=0.5"):TEXT(",kelvin_strength=0.5");
  if(!Run(Prefix+TEXT("local r=assert(s:sculpt({brush='")+Brush+TEXT("',")+Common+Extra+TEXT("}));assert(r.changed_vertices>0)")))return false;
  if(Drag)TestTrue(TEXT("Kelvin pull follows positive world displacement"),Source->GetMesh()->GetVertex(12).Z>0);else if(Brush==TEXT("kelvin_scale"))TestTrue(TEXT("Kelvin scale expands radial point"),Source->GetMesh()->GetVertex(13).X>25);else TestTrue(TEXT("Kelvin twist rotates around explicit Z"),FMath::Abs(Source->GetMesh()->GetVertex(13).Y)>0&&FMath::Abs(Source->GetMesh()->GetVertex(13).Z)<1e-8);
  if(!CheckWeightsBoundaries()||!UndoOriginal())return false;
 }
 Source->GetOwner()->GetPackage()->SetDirtyFlag(false);Terrain->GetPackage()->SetDirtyFlag(false);LP->SetDirtyFlag(false);
 if(!Run(Prefix+TEXT("assert(s:sculpt({brush='move',")+Common+TEXT(",end_center={x=100,y=200,z=300}}).changed_vertices==0);assert(s:sculpt({brush='move',")+Common+TEXT(",end_center={x=100,y=200,z=310},strength=1})==nil);assert(s:sculpt({brush='pinch',")+Common+TEXT("})==nil);assert(s:sculpt({brush='kelvin_scale',")+Common+TEXT(",delta_time=1})==nil);assert(s:sculpt({brush='kelvin_twist',")+Common+TEXT(",normal={x=0,y=0,z=0}})==nil)")))return false;
 TestFalse(TEXT("no-op/refusals source clean"),Source->GetOwner()->GetPackage()->IsDirty());TestFalse(TEXT("no-op/refusals terrain clean"),Terrain->GetPackage()->IsDirty());TestFalse(TEXT("no-op/refusals level clean"),LP->IsDirty());
 auto* ChannelProperty=FindFProperty<FArrayProperty>(FChannelMap::StaticStruct(),TEXT("ChannelDescs"));if(!ChannelProperty)return false;FScriptArrayHelper ChannelArray(ChannelProperty,ChannelProperty->ContainerPtrToValuePtr<void>(&Definition->GetChannelMap()));auto* Channel=reinterpret_cast<FChannelDesc*>(ChannelArray.GetRawPtr(ChannelArray.AddValue()));Channel->Name=TEXT("BrushPaint");
 Lua["terrain_path"]=TCHAR_TO_UTF8(*Terrain->GetPathName());
 if(!Run(TEXT("projected=assert(create_mesh_terrain_sculpt(terrain_path,{location={x=100,y=200,z=300},extents={x=150,y=150,z=150},name='First',channels={{name='BrushPaint',method='add'}}}));assert(projected:paint({channel='BrushPaint',value=.3,center={x=100,y=200,z=300},radius=100,strength=1}));assert(projected:add_layer({name='Second',weight=0.5}));assert(projected:sculpt({brush='inflate',center={x=100,y=200,z=300},radius=100,strength=.2,layer=1}));")))return false;
 sol::table Projected=Lua["projected"];auto* Sculpt=FindObject<UProjectMeshLayersModifier>(nullptr,UTF8_TO_TCHAR(Projected.get<std::string>("id").c_str()));if(!Sculpt)return false;
 auto ReadStored=[&]()->const FDynamicMesh3*{auto* Property=FindFProperty<FObjectPropertyBase>(Sculpt->GetClass(),TEXT("MeshObject"));auto* Object=Property?Cast<UDynamicMesh>(Property->GetObjectPropertyValue_InContainer(Sculpt)):nullptr;return Object?Object->GetMeshPtr():nullptr;};
 const auto* InitialStored=ReadStored();if(!TestNotNull(TEXT("projected stored mesh"),InitialStored))return false;
 const FDynamicMesh3 ProjectedBefore=*InitialStored;
 for(const FString& Brush:TArray<FString>{TEXT("move"),TEXT("pinch"),TEXT("kelvin_pull"),TEXT("kelvin_sharp_pull"),TEXT("kelvin_scale"),TEXT("kelvin_twist")})
 {
  const bool Drag=Brush==TEXT("move")||Brush.Contains(TEXT("pull"));const FString Extra=Drag?TEXT(",end_center={x=100,y=200,z=305}"):Brush==TEXT("pinch")?TEXT(",normal={x=0,y=0,z=1},depth=.2"):Brush==TEXT("kelvin_twist")?TEXT(",normal={x=0,y=0,z=1},kelvin_strength=.5"):TEXT(",kelvin_strength=.5");
  if(!Run(TEXT("assert(projected:sculpt({brush='")+Brush+TEXT("',center={x=100,y=200,z=300},radius=100,layer=2")+Extra+TEXT("}).changed_vertices>0)")))return false;
  const auto* After=ReadStored();if(!After)return false;const auto* A=ProjectedBefore.Attributes();const auto* B=After->Attributes();
  for(int L=0;L<A->GetSculptLayers()->NumLayers();++L){TestEqual(TEXT("layer weights preserved"),B->GetSculptLayers()->GetLayerWeights()[L],A->GetSculptLayers()->GetLayerWeights()[L]);if(L==2)continue;for(int V:ProjectedBefore.VertexIndicesItr()){FVector3d BeforeValue,AfterValue;A->GetSculptLayers()->GetLayer(L)->GetValue(V,BeforeValue);B->GetSculptLayers()->GetLayer(L)->GetValue(V,AfterValue);TestTrue(TEXT("inactive projected layer preserved"),BeforeValue.Equals(AfterValue,1e-8));}}
  TestEqual(TEXT("projected paint channel count preserved"),B->NumWeightLayers(),A->NumWeightLayers());for(int C=0;C<A->NumWeightLayers();++C)for(int V:ProjectedBefore.VertexIndicesItr()){float BeforeValue=0,AfterValue=0;A->GetWeightLayer(C)->GetValue(V,&BeforeValue);B->GetWeightLayer(C)->GetValue(V,&AfterValue);TestEqual(TEXT("projected paint channel value preserved"),AfterValue,BeforeValue);}
  bool ChangedOffset=false;for(int V:ProjectedBefore.VertexIndicesItr()){FVector3d Offset;B->GetSculptLayers()->GetLayer(2)->GetValue(V,Offset);ChangedOffset|=!Offset.IsNearlyZero();}TestTrue(TEXT("half-weight active layer stores deformation"),ChangedOffset);
  if(!TestTrue(TEXT("weighted projected brush Undo"),GEditor->UndoTransaction()))return false;const auto* Restored=ReadStored();if(!Restored)return false;for(int V:ProjectedBefore.VertexIndicesItr())TestTrue(TEXT("weighted Undo restores every vertex"),Restored->GetVertex(V).Equals(ProjectedBefore.GetVertex(V),1e-8));
 }
 if(!Run(TEXT("assert(projected:configure_layer({index=2,weight=1e-310}))")))return false;
 const auto* TinyMesh=ReadStored();if(!TinyMesh)return false;const FDynamicMesh3 TinyBefore=*TinyMesh;
 auto* TinyPackage=Sculpt->GetPackage();TinyPackage->SetDirtyFlag(false);Terrain->GetPackage()->SetDirtyFlag(false);LP->SetDirtyFlag(false);
 if(!Run(TEXT("assert(projected:sculpt({brush='move',center={x=100,y=200,z=300},end_center={x=100,y=200,z=305},radius=100,layer=2})==nil)")))return false;
 const auto* TinyAfter=ReadStored();if(!TinyAfter)return false;
 FDynamicMesh3::FSameAsOptions Exact;Exact.bCheckEdgeIDs=true;Exact.bCheckNormals=true;Exact.bCheckColors=true;Exact.bCheckUVs=true;Exact.bCheckGroups=true;Exact.bCheckAttributes=true;Exact.EpsilonFloat=0;Exact.EpsilonDouble=0;
 TestTrue(TEXT("overflow refusal preserves full stored mesh and attributes"),TinyAfter->IsSameAs(TinyBefore,Exact));TestEqual(TEXT("overflow refusal preserves tiny layer weight"),Sculpt->LayerWeights[1],1e-310);
 TestFalse(TEXT("overflow refusal source clean"),TinyPackage->IsDirty());TestFalse(TEXT("overflow refusal terrain clean"),Terrain->GetPackage()->IsDirty());TestFalse(TEXT("overflow refusal level clean"),LP->IsDirty());
 if(!TestTrue(TEXT("Undo restores pre-test layer weight"),GEditor->UndoTransaction()))return false;
 return true;
}
#endif
