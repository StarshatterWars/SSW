#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainExtensionBinding.h"
#include "MeshTerrainEditBinding.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionModifierComponent.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Modifiers/MeshPartitionProjectSculptLayersModifier.h"
#include "HAL/PlatformTime.h"
#include "Editor.h"
#include "UDynamicMesh.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshSculptLayers.h"
#include "Async/TaskGraphInterfaces.h"
#include "Engine/Level.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainSourceUndoTest,"NeoStack.MeshTerrain.SourceSculptPaintUndo",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshTerrainSourceUndoTest::RunTest(const FString& Parameters)
{
 using namespace UE::MeshPartition;
 if (!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))) {AddWarning(TEXT("Not exercised: requires -NeoStackRunTerrainFixtureTests"));return true;}
 UWorld* World=GEditor?GEditor->GetEditorWorldContext().World():nullptr;
 if (!World||!World->GetWorldPartition()||GEditor->PlayWorld||!GEditor->Trans) {AddError(TEXT("Requires dedicated active WP editor fixture and transaction buffer"));return false;}
 TSet<TWeakObjectPtr<AActor>> Before; for (TActorIterator<AActor> It(World);It;++It) Before.Add(*It);
 UPackage* LevelPackage=World->PersistentLevel->GetPackage(); const bool Dirty=LevelPackage->IsDirty();
 UPackage* Package=CreatePackage(*FString::Printf(TEXT("/Temp/NeoStackSourceFixture_%s"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
 TStrongObjectPtr<UMeshPartitionDefinition> Definition(DuplicateObject<UMeshPartitionDefinition>(const_cast<UMeshPartitionDefinition*>(UMeshPartitionDefinition::GetDefaultMegaMeshDefinition()),Package,TEXT("Definition")));
 if (!Definition) {AddError(TEXT("Default terrain definition unavailable"));return false;}
 // Author only this transient fixture's reflected channel array, with the actual
 // engine struct type, so paint success does not depend on user content.
 FArrayProperty* Channels=FindFProperty<FArrayProperty>(FChannelMap::StaticStruct(),TEXT("ChannelDescs"));
 if (!Channels) {AddError(TEXT("Channel descriptor schema changed"));return false;}
 FScriptArrayHelper Array(Channels,Channels->ContainerPtrToValuePtr<void>(&Definition->GetChannelMap()));
 auto* Desc=reinterpret_cast<FChannelDesc*>(Array.GetRawPtr(Array.AddValue())); Desc->Name=TEXT("NeoStackTestPaint");
 ON_SCOPE_EXIT
 {
  TArray<AActor*> Modifiers,Terrains;
  for (TActorIterator<AActor> It(World);It;++It)
  {
   if (Before.Contains(*It)) continue;
   if (It->IsA<AMeshPartition>()) Terrains.Add(*It);
   else if (auto* C=It->FindComponentByClass<UModifierComponent>()) if (C->GetAffectedMeshPartition()&&!Before.Contains(C->GetAffectedMeshPartition())) Modifiers.Add(*It);
  }
  for (AActor* A:Modifiers) {UPackage* P=A->GetPackage();World->EditorDestroyActor(A,true);if(P!=LevelPackage)P->SetDirtyFlag(false);}
  for (AActor* A:Terrains) {UPackage* P=A->GetPackage();World->EditorDestroyActor(A,true);if(P!=LevelPackage)P->SetDirtyFlag(false);}
  LevelPackage->SetDirtyFlag(Dirty); Package->SetDirtyFlag(false);
 };
 sol::state Lua;Lua.open_libraries(sol::lib::base,sol::lib::math);FLuaSessionData Session;
 NSAIMeshTerrainExtension::BindMeshTerrainLua(Lua,Session);NSAIMeshTerrainEdit::BindLua(Lua,Session);
 Lua["definition"]=TCHAR_TO_UTF8(*Definition->GetPathName());
 auto Run=[&](const TCHAR* Stage,const char* Code) {
  const int32 TraceStart=Session.Trace.Num();
  auto R=Lua.safe_script(Code,sol::script_pass_on_error);
  if(!R.valid()) {
   sol::error E=R;AddError(FString::Printf(TEXT("%s: %s"),Stage,UTF8_TO_TCHAR(E.what())));
   for(int32 I=FMath::Max(TraceStart,Session.Trace.Num()-20);I<Session.Trace.Num();++I) AddError(Session.Trace[I]);
   return false;
  }
  AddInfo(FString::Printf(TEXT("Completed stage: %s"),Stage));return true;
 };
 if(!Run(TEXT("create rectangle and sculpt base"),R"lua(
 terrain=assert(create_mesh_terrain({definition=definition,quads_x=16,quads_y=16,size_x=1000,size_y=1000}))
 base_id=terrain:list('modifiers').items[1].id
 base=assert(open_mesh_terrain_source(base_id))
 assert(base:sculpt({brush='inflate',radius=300,strength=.5}).changed_vertices>0)
 assert(math.abs(base:sample({position={x=0,y=0,z=0}}).position.z-9)<.00001, 'native default stamp must move planar center 2*300*.5*.03 = 9cm')
 )lua"))return false;
 if(!TestTrue(TEXT("Undo base sculpt"),GEditor->UndoTransaction()))return false;
 const std::string BasePath=Lua.get<std::string>("base_id");
 auto* Base=FindObject<UMeshProviderModifier>(nullptr,UTF8_TO_TCHAR(BasePath.c_str()));
 if(!TestNotNull(TEXT("base source"),Base))return false;
 for(int VID:Base->GetMesh()->VertexIndicesItr()) if(!TestEqual(TEXT("Undo restores every original planar vertex"),Base->GetMesh()->GetVertex(VID).Z,0.0))return false;
 if(!Run(TEXT("explicit inflate strength duration and direction"),R"lua(
 assert(base:sculpt({brush='inflate',radius=300,strength=.25,delta_time=.06,direction=-1}).changed_vertices>0)
 assert(math.abs(base:sample({position={x=0,y=0,z=0}}).position.z+9)<.00001, 'explicit stamp must move planar center -2*300*.25*.06 = -9cm')
 )lua"))return false;
 if(!TestTrue(TEXT("Undo explicit stamp"),GEditor->UndoTransaction()))return false;
 for(int VID:Base->GetMesh()->VertexIndicesItr()) if(!TestEqual(TEXT("Undo explicit stamp restores planar vertices"),Base->GetMesh()->GetVertex(VID).Z,0.0))return false;
 if(!Run(TEXT("isolate one raised vertex for smoothing"),R"lua(
 assert(base:sculpt({brush='inflate',radius=25,strength=1,delta_time=.2}).changed_vertices==1)
 assert(math.abs(base:sample({position={x=0,y=0,z=10}}).position.z-10)<.00001)
 )lua"))return false;
 UE::Geometry::FDynamicMesh3 BeforeSmooth(*Base->GetMesh());
 if(!Run(TEXT("smooth reduces isolated peak by normalized strength"),R"lua(
 assert(base:sculpt({brush='smooth',center={z=10},radius=25,strength=.5,falloff=0,delta_time=.001}).changed_vertices==1)
 assert(math.abs(base:sample({position={x=0,y=0,z=5}}).position.z-5)<.00001)
 )lua"))return false;
 for(int VID:BeforeSmooth.VertexIndicesItr())
 {
  const FVector3d PriorVertex=BeforeSmooth.GetVertex(VID),After=Base->GetMesh()->GetVertex(VID);
  if(PriorVertex.Z==0&&!TestEqual(TEXT("smooth preserves every unselected vertex"),After,PriorVertex))return false;
 }
 TestEqual(TEXT("smooth preserves triangle count"),Base->GetMesh()->TriangleCount(),BeforeSmooth.TriangleCount());
 if(!TestTrue(TEXT("Undo smooth"),GEditor->UndoTransaction()))return false;
 for(int VID:BeforeSmooth.VertexIndicesItr())if(!TestEqual(TEXT("Undo smooth restores geometry"),Base->GetMesh()->GetVertex(VID),BeforeSmooth.GetVertex(VID)))return false;
 if(!TestTrue(TEXT("Redo smooth"),GEditor->RedoTransaction()))return false;
 if(!Run(TEXT("redo smooth height"),"assert(math.abs(base:sample({position={z=5}}).position.z-5)<.00001)"))return false;
 if(!TestTrue(TEXT("Undo smooth for duration comparison"),GEditor->UndoTransaction()))return false;
 if(!Run(TEXT("smooth ignores duration"),R"lua(
 assert(base:sculpt({brush='smooth',center={z=10},radius=25,strength=.5,falloff=0,delta_time=1}).changed_vertices==1)
 assert(math.abs(base:sample({position={z=5}}).position.z-5)<.00001)
 )lua"))return false;
 if(!TestTrue(TEXT("Undo second smooth"),GEditor->UndoTransaction()))return false;
 Base->GetPackage()->SetDirtyFlag(false);
 if(!Run(TEXT("plane preflight and wrong-side no-op preserve source"),R"lua(
 assert(base:sculpt({brush='plane',plane_normal={z=1}})==nil)
 assert(base:sculpt({brush='flatten',plane_origin={},plane_normal={}})==nil)
 assert(base:sculpt({brush='plane',plane_origin={},plane_normal={z=1},side='unknown'})==nil)
 assert(base:sculpt({brush='plane',plane_origin={},plane_normal={z=1},direction=-1})==nil)
 assert(base:sculpt({brush='inflate',plane_origin={}})==nil)
 assert(base:sculpt({brush='plane',center={z=10},radius=25,strength=1,plane_origin={},plane_normal={z=1},side='pull_towards'}).changed_vertices==0)
 )lua"))return false;
 TestFalse(TEXT("plane refusal and no-op preserve clean package"),Base->GetPackage()->IsDirty());
 if(!Run(TEXT("fixed plane removes isolated positive peak"),R"lua(
 assert(base:sculpt({brush='plane',center={z=10},radius=25,strength=1,falloff=0,plane_origin={},plane_normal={z=2},side='push_down'}).changed_vertices==1)
 assert(math.abs(base:sample({position={}}).position.z)<.00001)
 )lua"))return false;
 if(!TestTrue(TEXT("Undo fixed plane"),GEditor->UndoTransaction()))return false;
 for(int VID:BeforeSmooth.VertexIndicesItr())if(!TestEqual(TEXT("Undo plane restores geometry"),Base->GetMesh()->GetVertex(VID),BeforeSmooth.GetVertex(VID)))return false;
 if(!TestTrue(TEXT("Redo fixed plane"),GEditor->RedoTransaction()))return false;
 if(!Run(TEXT("redo fixed plane"),"assert(math.abs(base:sample({position={}}).position.z)<.00001)"))return false;
 if(!TestTrue(TEXT("Undo plane before flatten"),GEditor->UndoTransaction()))return false;
 if(!Run(TEXT("flatten explicit plane gives native bounded interpolation"),R"lua(
 assert(base:sculpt({brush='flatten',center={z=10},radius=25,strength=1,falloff=0,delta_time=.1,plane_origin={},plane_normal={z=1}}).changed_vertices==1)
 assert(math.abs(base:sample({position={z=5}}).position.z-5)<.00001)
 )lua"))return false;
 if(!TestTrue(TEXT("Undo flatten"),GEditor->UndoTransaction()))return false;
 if(!TestTrue(TEXT("Redo flatten"),GEditor->RedoTransaction()))return false;
 if(!Run(TEXT("redo flatten geometry"),"assert(math.abs(base:sample({position={z=5}}).position.z-5)<.00001)"))return false;
 if(!TestTrue(TEXT("Undo flatten before fixture reset"),GEditor->UndoTransaction()))return false;
 if(!TestTrue(TEXT("Undo isolated peak setup"),GEditor->UndoTransaction()))return false;
 {
  const FTransform OriginalTransform=Base->GetOwner()->GetActorTransform();
  ON_SCOPE_EXIT {Base->GetOwner()->SetActorTransform(OriginalTransform);};
  const FTransform Transformed(FRotator(90,0,0),FVector(100,200,300),FVector(2));
  Base->GetOwner()->SetActorTransform(Transformed);
  UE::Geometry::FDynamicMesh3 BeforeWorldPlane(*Base->GetMesh());
  int32 CenterVID=INDEX_NONE;
  for(int32 VID:BeforeWorldPlane.VertexIndicesItr())if(BeforeWorldPlane.GetVertex(VID).SquaredLength()<1e-10)CenterVID=VID;
  if(!TestTrue(TEXT("world plane fixture contains center vertex"),CenterVID!=INDEX_NONE))return false;
  if(!Run(TEXT("world plane respects translated rotated scaled source"),R"lua(
  assert(base:sculpt({brush='plane',center={x=100,y=200,z=300},radius=50,strength=1,falloff=0,delta_time=1,
   plane_origin={x=120,y=200,z=300},plane_normal={x=1},side='both'}).changed_vertices==1)
  )lua"))return false;
  const FVector WorldCenter=Base->GetComponentTransform().TransformPosition(Base->GetMesh()->GetVertex(CenterVID));
  if(!TestTrue(TEXT("explicit world X plane receives center"),WorldCenter.Equals(FVector(120,200,300),1e-5)))return false;
  for(int32 VID:BeforeWorldPlane.VertexIndicesItr())if(VID!=CenterVID&&!TestEqual(TEXT("world plane preserves other vertices"),Base->GetMesh()->GetVertex(VID),BeforeWorldPlane.GetVertex(VID)))return false;
  if(!TestTrue(TEXT("Undo transformed world plane"),GEditor->UndoTransaction()))return false;
  for(int32 VID:BeforeWorldPlane.VertexIndicesItr())if(!TestEqual(TEXT("Undo world plane restores local geometry"),Base->GetMesh()->GetVertex(VID),BeforeWorldPlane.GetVertex(VID)))return false;
  if(!TestTrue(TEXT("Undo world plane preserves source transform"),Base->GetComponentTransform().Equals(Transformed,1e-5)))return false;
 }
 Base->GetPackage()->SetDirtyFlag(false);
 if(!Run(TEXT("invalid source requests"),"assert(base:sculpt({brush='not_implemented'})==nil); assert(base:paint({channel='Missing',value=.5})==nil)"))return false;
 TestFalse(TEXT("rejected source requests leave package clean"),Base->GetPackage()->IsDirty());
 sol::table TerrainHandle=Lua["terrain"];
 const std::string TerrainPath=TerrainHandle.get<std::string>("path");
 auto* Terrain=FindObject<AMeshPartition>(nullptr,UTF8_TO_TCHAR(TerrainPath.c_str()));
 if(!TestNotNull(TEXT("terrain for rollback checks"),Terrain))return false;
 Terrain->GetPackage()->SetDirtyFlag(false); LevelPackage->SetDirtyFlag(false);
 if(!Run(TEXT("far-away sculpt creation rollback"),R"lua(
 assert(create_mesh_terrain_sculpt(terrain.path,{location={x=1000000,y=1000000,z=1000000}})==nil)
 assert(terrain:info().modifier_count==1)
 )lua"))return false;
 TestFalse(TEXT("failed creation restores terrain dirty bit"),Terrain->GetPackage()->IsDirty());
 TestFalse(TEXT("failed creation restores level dirty bit"),LevelPackage->IsDirty());
 if(!Run(TEXT("create projected sculpt modifier and inflate"),R"lua(
 sculpt=assert(create_mesh_terrain_sculpt(terrain.path,{name='Initial',channels={{name='NeoStackTestPaint',method='add'}}}))
 assert(sculpt:sculpt({brush='inflate',radius=300,strength=.5}).changed_vertices>0)
 )lua"))return false;
 if(!TestTrue(TEXT("Undo projected sculpt"),GEditor->UndoTransaction()))return false;
 sol::table SculptHandle=Lua["sculpt"];
 const std::string SculptPath=SculptHandle.get<std::string>("id");
 auto* SculptSource=FindObject<UModifierComponent>(nullptr,UTF8_TO_TCHAR(SculptPath.c_str()));
 if(!TestNotNull(TEXT("sculpt source for read-only checks"),SculptSource))return false;
 if(!Run(TEXT("explicit plane on projected sculpt layer"),R"lua(
 assert(sculpt:sculpt({brush='plane',radius=300,strength=1,falloff=0,plane_origin={z=10},plane_normal={z=1},side='pull_towards'}).changed_vertices>0)
 assert(math.abs(sculpt:sample({position={z=10}}).position.z-10)<.00001)
 )lua"))return false;
 if(!TestTrue(TEXT("Undo projected plane"),GEditor->UndoTransaction()))return false;
 if(!Run(TEXT("projected plane Undo geometry"),"assert(math.abs(sculpt:sample({position={}}).position.z)<.00001)"))return false;
 SculptSource->GetPackage()->SetDirtyFlag(false);
 if(!Run(TEXT("read-only extraction and no-op metadata"),R"lua(
 assert(sculpt:info()); assert(sculpt:list_layers()); assert(sculpt:sample({position={x=0,y=0,z=0}}))
 assert(sculpt:configure_layer({index=1,name='Initial',weight=1}))
 )lua"))return false;
 TestFalse(TEXT("sample and no-op metadata leave sculpt source clean"),SculptSource->GetPackage()->IsDirty());
 if(!Run(TEXT("verify projected sculpt Undo and configure metadata"),R"lua(
 assert(math.abs(sculpt:sample({position={x=0,y=0,z=0}}).position.z)<.00001)
 assert(sculpt:configure_layer({index=1,name='Renamed',weight=.5}))
 )lua"))return false;
 if(!TestTrue(TEXT("Undo layer metadata"),GEditor->UndoTransaction()))return false;
 if(!Run(TEXT("verify metadata Undo and Set/Add painting"),R"lua(
 assert(sculpt:list_layers()[1].name=='Initial')
 assert(sculpt:list_layers()[1].weight==1)
 assert(sculpt:paint({channel='NeoStackTestPaint',value=.25,mode='set',radius=300,strength=1}).changed_vertices>0)
 first=sculpt:sample({position={x=0,y=0,z=0},channel='NeoStackTestPaint'}).weight
 assert(math.abs(first-.25)<.00001)
 assert(sculpt:paint({channel='NeoStackTestPaint',value=.25,mode='add',radius=300,strength=1}).changed_vertices>0)
 assert(math.abs(sculpt:sample({position={x=0,y=0,z=0},channel='NeoStackTestPaint'}).weight-.5)<.00001)
 )lua"))return false;
 if(!TestTrue(TEXT("Undo additive paint"),GEditor->UndoTransaction()))return false;
 if(!Run(TEXT("verify additive paint Undo"),"assert(math.abs(sculpt:sample({position={x=0,y=0,z=0},channel='NeoStackTestPaint'}).weight-first)<.00001)"))return false;
 SculptSource->GetPackage()->SetDirtyFlag(false);
 {
  auto* LayerSource=CastChecked<UProjectMeshLayersModifier>(SculptSource);
  const double PreviousWeight=LayerSource->LayerWeights[0];
  ON_SCOPE_EXIT {LayerSource->LayerWeights[0]=PreviousWeight;};
  LayerSource->LayerWeights[0]=std::numeric_limits<double>::quiet_NaN();
  if(!Run(TEXT("reject nonfinite legacy weight before native extraction"),"assert(sculpt:add_layer({name='Rejected'})==nil)"))return false;
  TestFalse(TEXT("Legacy weight refusal leaves dirty state unchanged"),LayerSource->GetPackage()->IsDirty());
 }
 if(!Run(TEXT("reject layer changes atomically and accept no-op reorder"),R"lua(
 assert(sculpt:remove_layer({index=1})==nil)
 assert(sculpt:add_layer({name=false})==nil)
 assert(sculpt:add_layer({weight=math.huge})==nil)
 assert(sculpt:move_layer({index=0,to=1})==nil)
 assert(sculpt:merge_layers({first=1,last=1})==nil)
 assert(sculpt:move_layer({index=1,to=1})==true)
 )lua"))return false;
 TestFalse(TEXT("rejected layers and no-op reorder leave package clean"),SculptSource->GetPackage()->IsDirty());
 if(!Run(TEXT("add second sculpt layer"),R"lua(
 assert(sculpt:add_layer({name='Second',weight=.5}))
 assert(#sculpt:list_layers()==2 and sculpt:list_layers()[2].name=='Second')
 )lua"))return false;
 if(!TestTrue(TEXT("Undo layer addition"),GEditor->UndoTransaction()))return false;
 if(!Run(TEXT("verify layer addition Undo"),"assert(#sculpt:list_layers()==1 and sculpt:list_layers()[1].name=='Initial')"))return false;
 if(!TestTrue(TEXT("Redo layer addition"),GEditor->RedoTransaction()))return false;
 if(!Run(TEXT("author contributions and move layers"),R"lua(
 assert(sculpt:sculpt({layer=1,brush='inflate',radius=300,strength=.5}))
 assert(sculpt:sculpt({layer=2,brush='inflate',radius=300,strength=.25}))
 layer_height=sculpt:sample({position={x=0,y=0,z=0}}).position.z
 assert(layer_height>10)
 assert(sculpt:move_layer({index=2,to=1}))
 assert(sculpt:list_layers()[1].name=='Second' and sculpt:list_layers()[1].weight==.5)
 assert(math.abs(sculpt:sample({position={x=0,y=0,z=0}}).position.z-layer_height)<.00001)
 )lua"))return false;
 TestEqual(TEXT("Reorder preserves the selected layer identity"),CastChecked<UProjectMeshLayersModifier>(SculptSource)->GetActiveLayer(),1);
 if(!TestTrue(TEXT("Undo layer reorder"),GEditor->UndoTransaction()))return false;
 TestEqual(TEXT("Undo restores selected layer index"),CastChecked<UProjectMeshLayersModifier>(SculptSource)->GetActiveLayer(),2);
 if(!Run(TEXT("standalone active-layer selection and whole-layer clear"),R"lua(
 assert(sculpt:set_active_layer({index=0})==nil)
 assert(sculpt:set_active_layer({index=3})==nil)
 assert(sculpt:set_active_layer({index=2})==true)
 assert(sculpt:set_active_layer({index=1})==true)
 assert(sculpt:info().active_layer==1)
 assert(sculpt:clear_layer({index=0})==nil)
 before_clear=sculpt:sample({position={x=0,y=0,z=0}}).position.z
 assert(sculpt:clear_layer({index=2})==true)
 after_clear=sculpt:sample({position={x=0,y=0,z=0}}).position.z
 assert(after_clear<before_clear-1)
 assert(#sculpt:list_layers()==2 and sculpt:list_layers()[2].weight==.5)
 assert(sculpt:clear_layer({index=2})==true)
 )lua"))return false;
 TestEqual(TEXT("set_active_layer selects the requested layer"),CastChecked<UProjectMeshLayersModifier>(SculptSource)->GetActiveLayer(),1);
 if(!TestTrue(TEXT("Undo whole-layer clear"),GEditor->UndoTransaction()))return false;
 if(!Run(TEXT("verify clear Undo"),"assert(math.abs(sculpt:sample({position={x=0,y=0,z=0}}).position.z-before_clear)<.00001)"))return false;
 if(!TestTrue(TEXT("Redo whole-layer clear"),GEditor->RedoTransaction()))return false;
 if(!Run(TEXT("verify clear Redo"),"assert(math.abs(sculpt:sample({position={x=0,y=0,z=0}}).position.z-after_clear)<.00001)"))return false;
 if(!TestTrue(TEXT("Undo whole-layer clear again"),GEditor->UndoTransaction()))return false;
 if(!TestTrue(TEXT("Undo active-layer selection"),GEditor->UndoTransaction()))return false;
 TestEqual(TEXT("Undo restores the previous active layer"),CastChecked<UProjectMeshLayersModifier>(SculptSource)->GetActiveLayer(),2);
 if(!Run(TEXT("verify active-layer Undo geometry"),"assert(math.abs(sculpt:sample({position={x=0,y=0,z=0}}).position.z-layer_height)<.00001)"))return false;
 if(!Run(TEXT("verify reorder Undo and weighted merge"),R"lua(
 assert(sculpt:list_layers()[1].name=='Initial')
 assert(sculpt:merge_layers({first=1,last=2}))
 assert(#sculpt:list_layers()==1 and sculpt:list_layers()[1].name=='Initial')
 assert(math.abs(sculpt:sample({position={x=0,y=0,z=0}}).position.z-layer_height)<.00001)
 )lua"))return false;
 TestEqual(TEXT("Merge remaps selected contributor to retained layer"),CastChecked<UProjectMeshLayersModifier>(SculptSource)->GetActiveLayer(),1);
 if(!TestTrue(TEXT("Undo weighted layer merge"),GEditor->UndoTransaction()))return false;
 if(!Run(TEXT("verify merge Undo and discard contribution"),R"lua(
 assert(#sculpt:list_layers()==2 and sculpt:list_layers()[2].name=='Second')
 assert(sculpt:remove_layer({index=2}))
 assert(#sculpt:list_layers()==1)
 assert(sculpt:sample({position={x=0,y=0,z=0}}).position.z<layer_height-1)
 )lua"))return false;
 TestEqual(TEXT("Removing selected last layer selects previous editable layer"),CastChecked<UProjectMeshLayersModifier>(SculptSource)->GetActiveLayer(),1);
 if(!TestTrue(TEXT("Undo layer removal"),GEditor->UndoTransaction()))return false;
 if(!Run(TEXT("verify removal Undo and repeated attribute-copy survival"),R"lua(
 assert(#sculpt:list_layers()==2)
 assert(math.abs(sculpt:sample({position={x=0,y=0,z=0}}).position.z-layer_height)<.00001)
 for i=1,6 do
  assert(sculpt:add_layer({name='Temporary'}))
  assert(sculpt:remove_layer({index=3}))
  assert(sculpt:sample({position={x=0,y=0,z=0}}))
 end
 assert(#sculpt:list_layers()==2)
 assert(math.abs(sculpt:sample({position={x=0,y=0,z=0},channel='NeoStackTestPaint'}).weight-first)<.00001)
 )lua"))return false;
 if(!Run(TEXT("derive exact weighted erase target"),R"lua(
 erase_before=sculpt:sample({position={x=0,y=0,z=0}}).position.z
 assert(sculpt:configure_layer({index=2,weight=0}))
 erase_target=sculpt:sample({position={x=0,y=0,z=0}}).position.z
 assert(math.abs(erase_before-erase_target)>1)
 assert(sculpt:sculpt({brush='erase_layer',layer=2,radius=300})==nil)
 )lua"))return false;
 if(!TestTrue(TEXT("Undo temporary zero weight"),GEditor->UndoTransaction()))return false;
 SculptSource->GetPackage()->SetDirtyFlag(false);
 if(!Run(TEXT("erase validation and zero strength remain clean"),R"lua(
 assert(base:sculpt({brush='erase_layer',radius=300})==nil)
 assert(sculpt:sculpt({brush='erase_layer',layer=0,radius=300})==nil)
 assert(sculpt:sculpt({brush='erase_layer',layer=2,radius=300,direction=-1})==nil)
 assert(sculpt:sculpt({brush='erase_layer',layer=2,radius=300,strength=0}).changed_vertices==0)
 )lua"))return false;
 TestFalse(TEXT("erase refusals/no-op leave source clean"),SculptSource->GetPackage()->IsDirty());
 auto ReadStoredMesh=[&]()->const UE::Geometry::FDynamicMesh3*
 {
  auto* Property=FindFProperty<FObjectPropertyBase>(UProjectMeshLayersModifier::StaticClass(),TEXT("MeshObject"));
  auto* Object=Property?Cast<UDynamicMesh>(Property->GetObjectPropertyValue_InContainer(SculptSource)):nullptr;
  return Object?Object->GetMeshPtr():nullptr;
 };
 const auto* StoredBefore=ReadStoredMesh();
 if(!TestNotNull(TEXT("stored sculpt mesh"),StoredBefore))return false;
 const UE::Geometry::FDynamicMesh3 EraseSnapshot=*StoredBefore;
 auto CheckPreserved=[&]()->bool
 {
  const auto* Current=ReadStoredMesh();if(!Current||!Current->HasAttributes()||!EraseSnapshot.HasAttributes())return false;
  const auto* A=EraseSnapshot.Attributes();const auto* B=Current->Attributes();
  if(!TestEqual(TEXT("erase preserves vertex count"),Current->VertexCount(),EraseSnapshot.VertexCount())||
     !TestEqual(TEXT("erase preserves triangle count"),Current->TriangleCount(),EraseSnapshot.TriangleCount())||
     !TestEqual(TEXT("erase preserves weight channel count"),B->NumWeightLayers(),A->NumWeightLayers()))return false;
  const auto* BeforeLayers=A->GetSculptLayers();const auto* AfterLayers=B->GetSculptLayers();
  if(!BeforeLayers||!AfterLayers||!TestEqual(TEXT("erase preserves layer count"),AfterLayers->NumLayers(),BeforeLayers->NumLayers()))return false;
  for(int32 Layer=0;Layer<BeforeLayers->NumLayers();++Layer)
  {
   if(Layer==2)continue;
   for(int VID:EraseSnapshot.VertexIndicesItr())
   {
    if(!Current->IsVertex(VID))return false;
    FVector3d BeforeOffset,AfterOffset;BeforeLayers->GetLayer(Layer)->GetValue(VID,BeforeOffset);AfterLayers->GetLayer(Layer)->GetValue(VID,AfterOffset);
    if(!TestTrue(TEXT("every inactive layer offset preserved"),BeforeOffset.Equals(AfterOffset,1e-8)))return false;
   }
  }
  for(int32 Channel=0;Channel<A->NumWeightLayers();++Channel)
  {
   if(!TestEqual(TEXT("weight channel name preserved"),B->GetWeightLayer(Channel)->GetName(),A->GetWeightLayer(Channel)->GetName()))return false;
   for(int VID:EraseSnapshot.VertexIndicesItr())
   {
    float BeforeWeight=0,AfterWeight=0;A->GetWeightLayer(Channel)->GetValue(VID,&BeforeWeight);B->GetWeightLayer(Channel)->GetValue(VID,&AfterWeight);
    if(!TestEqual(TEXT("every weight channel value preserved"),AfterWeight,BeforeWeight))return false;
   }
  }
  for(int TID:EraseSnapshot.TriangleIndicesItr())if(!Current->IsTriangle(TID)||!TestTrue(TEXT("erase preserves triangle indices"),Current->GetTriangle(TID)==EraseSnapshot.GetTriangle(TID)))return false;
  return true;
 };
 if(!Run(TEXT("erase only weighted second layer"),R"lua(
 assert(sculpt:sculpt({brush='erase_layer',layer=2,radius=300,strength=1,falloff=0,delta_time=1}).changed_vertices>0)
 assert(math.abs(sculpt:sample({position={x=0,y=0,z=0}}).position.z-erase_target)<.00001)
 assert(sculpt:list_layers()[1].name=='Initial' and sculpt:list_layers()[1].weight==1)
 assert(sculpt:list_layers()[2].name=='Second' and sculpt:list_layers()[2].weight==.5)
 assert(math.abs(sculpt:sample({position={x=0,y=0,z=0},channel='NeoStackTestPaint'}).weight-first)<.00001)
 )lua"))return false;
 if(!CheckPreserved())return false;
 if(!TestTrue(TEXT("Undo weighted erase"),GEditor->UndoTransaction()))return false;
 if(!CheckPreserved())return false;
 if(!Run(TEXT("erase Undo geometry"),"assert(math.abs(sculpt:sample({position={x=0,y=0,z=0}}).position.z-erase_before)<.00001)"))return false;
 if(!TestTrue(TEXT("Redo weighted erase"),GEditor->RedoTransaction()))return false;
 if(!CheckPreserved())return false;
 return Run(TEXT("erase Redo geometry"),"assert(math.abs(sculpt:sample({position={x=0,y=0,z=0}}).position.z-erase_target)<.00001)");
}
namespace
{
struct FMeshTerrainTaskGuardResult
{
 bool Completed=false,InNamedTask=false,Rejected=false;
 FString Error;
 double Deadline=FPlatformTime::Seconds()+10;
};
class FWaitMeshTerrainTaskGuard final : public IAutomationLatentCommand
{
 FAutomationTestBase* Test;
 TSharedRef<FMeshTerrainTaskGuardResult> Result;
public:
 FWaitMeshTerrainTaskGuard(FAutomationTestBase* InTest,TSharedRef<FMeshTerrainTaskGuardResult> InResult):Test(InTest),Result(InResult){}
 bool Update() override
 {
  if(!Result->Completed && FPlatformTime::Seconds()<Result->Deadline)return false;
  Test->TestTrue(TEXT("guard task completed"),Result->Completed);
  Test->TestTrue(TEXT("guard exercised a real named-thread task"),Result->InNamedTask);
  Test->TestTrue(TEXT("source evaluation rejected before build and creation"),Result->Rejected);
  if(!Result->Error.IsEmpty())Test->AddError(Result->Error);
  return true;
 }
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainTaskGuardTest,"NeoStack.MeshTerrain.NamedTaskEvaluationGuard",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshTerrainTaskGuardTest::RunTest(const FString& Parameters)
{
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))) {AddWarning(TEXT("Not exercised: requires -NeoStackRunTerrainFixtureTests"));return true;}
 const auto Result=MakeShared<FMeshTerrainTaskGuardResult>();
 // No synchronous WaitUntilTaskCompletes: that can retract this callback inline,
 // bypassing the named-task context this test must actually exercise.
 FFunctionGraphTask::CreateAndDispatchWhenReady([Result]()
 {
  using namespace UE::MeshPartition;
  Result->InNamedTask=FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread);
  ON_SCOPE_EXIT {Result->Completed=true;};
  if(!Result->InNamedTask || FPlatformTime::Seconds()>Result->Deadline)return;
  UWorld* World=GEditor?GEditor->GetEditorWorldContext().World():nullptr;
  if(!World||!World->GetWorldPartition()||GEditor->PlayWorld) {Result->Error=TEXT("Requires dedicated WP editor fixture");return;}
  UPackage* LevelPackage=World->PersistentLevel->GetPackage(); const bool Dirty=LevelPackage->IsDirty();
  TSet<TWeakObjectPtr<AActor>> Before;for(TActorIterator<AActor> It(World);It;++It)Before.Add(*It);
  ON_SCOPE_EXIT
  {
   TArray<AActor*> Created;
   for(TActorIterator<AActor> It(World);It;++It)if(!Before.Contains(*It))Created.Add(*It);
   // Destroy modifiers before their terrain owner.
   Created.Sort([](const AActor& A,const AActor& B){return !A.IsA<AMeshPartition>()&&B.IsA<AMeshPartition>();});
   for(AActor* Actor:Created){UPackage* P=Actor->GetPackage();World->EditorDestroyActor(Actor,true);if(P!=LevelPackage)P->SetDirtyFlag(false);}
   LevelPackage->SetDirtyFlag(Dirty);
  };
  sol::state Lua;Lua.open_libraries(sol::lib::base);FLuaSessionData Session;
  NSAIMeshTerrainExtension::BindMeshTerrainLua(Lua,Session);NSAIMeshTerrainEdit::BindLua(Lua,Session);
  Lua["definition"]=TCHAR_TO_UTF8(*UMeshPartitionDefinition::GetDefaultMegaMeshDefinition()->GetPathName());
  // An unregistered source is sufficient: Resolve accepts this editor-world
  // component and the guard must reject before dereferencing terrain resources.
  AActor* Actor=World->SpawnActor<AActor>();
  if(!Actor){Result->Error=TEXT("Could not create guard source actor");return;}
  auto* Sculpt=NewObject<UProjectMeshLayersModifier>(Actor,TEXT("GuardSculpt"));Actor->AddInstanceComponent(Sculpt);
  Lua["source_id"]=TCHAR_TO_UTF8(*Sculpt->GetPathName());
  auto Run=Lua.safe_script(R"lua(
   local source=assert(open_mesh_terrain_source(source_id))
   assert(source:sample({position={x=0,y=0,z=0}})==nil)
   local terrain=assert(create_mesh_terrain({definition=definition,quads_x=4,quads_y=4}))
   local count=terrain:info().modifier_count
   assert(create_mesh_terrain_sculpt(terrain.path,{name='MustNotSpawn'})==nil)
   assert(terrain:info().modifier_count==count)
  )lua",sol::script_pass_on_error);
  Result->Rejected=Run.valid();
  if(!Run.valid()){sol::error Error=Run;Result->Error=UTF8_TO_TCHAR(Error.what());}
 },TStatId(),nullptr,ENamedThreads::GameThread);
 ADD_LATENT_AUTOMATION_COMMAND(FWaitMeshTerrainTaskGuard(this,Result));
 return true;
}
#endif
