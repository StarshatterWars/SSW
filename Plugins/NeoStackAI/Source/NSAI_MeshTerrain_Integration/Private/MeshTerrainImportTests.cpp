#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainImportBinding.h"
#include "MeshTerrainExtensionBinding.h"
#include "MeshTerrainEditBinding.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionModifierComponent.h"
#include "IImageWrapperModule.h"
#include "IImageWrapper.h"
#include "Modules/ModuleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
#include "Editor.h"
#include "ScopedTransaction.h"
#include "EngineUtils.h"
#include "Engine/Level.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
namespace
{
TArray64<uint8> EncodeFixture(int32 Depth)
{
 auto Wrapper=FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper")).CreateImageWrapper(EImageFormat::PNG);
 const uint8 Pixels8[]={0,32,64,128,192,255};const uint16 Pixels16[]={0,257,32768,12345,65534,65535};
 if(!Wrapper->SetRaw(Depth==8?static_cast<const void*>(Pixels8):Pixels16,6*(Depth/8),3,2,ERGBFormat::Gray,Depth))return {};
 return Wrapper->GetCompressed();
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainHeightmapDecodeTest,"NeoStack.MeshTerrain.HeightmapDecodeAndSections",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainHeightmapDecodeTest::RunTest(const FString& Parameters)
{
 using namespace NSAIMeshTerrainImport;
 FString Error;FHeightmap Image;
 for(int32 Depth:{8,16})
 {
  const auto Bytes=EncodeFixture(Depth);
  if(!TestTrue(TEXT("grayscale fixture decodes"),DecodePNG(Bytes,Image,Error)))return false;
  TestEqual(TEXT("non-square width"),Image.Width,3);TestEqual(TEXT("non-square height"),Image.Height,2);
  TestEqual(TEXT("bit depth preserved"),Image.BitDepth,Depth);
  TestEqual(TEXT("unsigned zero"),Image.Samples[0],uint16(0));TestEqual(TEXT("unsigned maximum"),Image.Samples[5],uint16(65535));
  TestEqual(TEXT("8bit expansion / native16 endian"),Image.Samples[1],uint16(Depth==8?32*257:257));
 }
 TArray<FSourceSection> Sections;
 if(!TestTrue(TEXT("stage exact pixel sections"),StageHeightmap(Image,2,1,FVector(200,100,65535),FVector(10,20,-100),false,Sections,Error)))return false;
 TestEqual(TEXT("section count"),Sections.Num(),2);
 TestEqual(TEXT("first world corner"),Sections[0].WorldTransform.TransformPosition(Sections[0].Mesh.GetVertex(0)),FVector(-90,-30,-100));
 TestEqual(TEXT("sample 257 exact world height"),Sections[0].WorldTransform.TransformPosition(Sections[0].Mesh.GetVertex(1)).Z,157.0);
 TestEqual(TEXT("shared seam positions"),Sections[0].WorldTransform.TransformPosition(Sections[0].Mesh.GetVertex(1)),Sections[1].WorldTransform.TransformPosition(Sections[1].Mesh.GetVertex(0)));
 if(!TestTrue(TEXT("flip rows"),StageHeightmap(Image,1,1,FVector(200,100,65535),FVector::ZeroVector,true,Sections,Error)))return false;
 TestEqual(TEXT("flip maps bottom image row to -Y"),Sections[0].Mesh.GetVertex(0).Z,12345.0);
 FHeightmap Uneven;Uneven.Width=6;Uneven.Height=3;Uneven.Samples.Init(0,18);
 TestTrue(TEXT("uneven positive tail sections"),StageHeightmap(Uneven,4,1,FVector(500,200,1),FVector::ZeroVector,false,Sections,Error));
 for(const auto& S:Sections)TestTrue(TEXT("no empty section reaches native generator"),S.Mesh.TriangleCount()>0);
 TestFalse(TEXT("too many sections rejected"),StageHeightmap(Image,3,1,FVector(100),FVector::ZeroVector,false,Sections,Error));
 auto Bad=EncodeFixture(16);Bad[16]=255;Bad[17]=255;Bad[18]=255;Bad[19]=255;
 TestFalse(TEXT("oversized IHDR rejected before allocation"),DecodePNG(Bad,Image,Error));
 Bad=EncodeFixture(16);Bad.SetNum(30);TestFalse(TEXT("truncated PNG rejected"),DecodePNG(Bad,Image,Error));
 Bad=EncodeFixture(16);Bad[25]=2;TestFalse(TEXT("RGB conversion refused"),DecodePNG(Bad,Image,Error));
 return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainHeightmapUndoTest,"NeoStack.MeshTerrain.HeightmapImportUndoAndRollback",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainHeightmapUndoTest::RunTest(const FString& Parameters)
{
 using namespace UE::MeshPartition;using namespace NSAIMeshTerrainImport;
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))){AddWarning(TEXT("Not exercised: requires dedicated WP fixture flag"));return true;}
 UWorld* W=GEditor?GEditor->GetEditorWorldContext().World():nullptr;if(!W||!W->GetWorldPartition()||GEditor->PlayWorld)return false;
 TSet<TWeakObjectPtr<AActor>> Before;for(TActorIterator<AActor> It(W);It;++It)Before.Add(*It);
 UPackage* LevelPackage=W->PersistentLevel->GetPackage();const bool Dirty=LevelPackage->IsDirty();
 const FString Path=FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("NeoStackHeightmapFixture_")+FGuid::NewGuid().ToString(EGuidFormats::Digits)+TEXT(".png"));
 const auto Bytes=EncodeFixture(16);if(!FFileHelper::SaveArrayToFile(Bytes,*Path))return false;
 UPackage* Package=CreatePackage(*FString::Printf(TEXT("/Temp/HeightmapFixture_%s"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
 TStrongObjectPtr<UMeshPartitionDefinition> Definition(NewObject<UMeshPartitionDefinition>(Package,TEXT("Definition"),RF_Transactional));
 ON_SCOPE_EXIT
 {
  SetCommitFailureAfterSources(-1);SetRollbackDeletionFailure(false);
  TArray<AActor*> Actors,Terrains;for(TActorIterator<AActor> It(W);It;++It)if(!Before.Contains(*It)){if(It->IsA<AMeshPartition>())Terrains.Add(*It);else if(auto* C=It->FindComponentByClass<UModifierComponent>())if(C->GetAffectedMeshPartition()&&!Before.Contains(C->GetAffectedMeshPartition()))Actors.Add(*It);}
  Actors.Append(Terrains);for(AActor* A:Actors){UPackage* P=A->GetPackage();W->EditorDestroyActor(A,true);if(P!=LevelPackage)P->SetDirtyFlag(false);}
  LevelPackage->SetDirtyFlag(Dirty);Package->SetDirtyFlag(false);IFileManager::Get().Delete(*Path);
 };
 sol::state Lua;Lua.open_libraries(sol::lib::base,sol::lib::math);FLuaSessionData Session;
 NSAIMeshTerrainExtension::BindMeshTerrainLua(Lua,Session);NSAIMeshTerrainEdit::BindLua(Lua,Session);BindLua(Lua,Session);
 Lua["png"]=TCHAR_TO_UTF8(*Path);Lua["definition"]=TCHAR_TO_UTF8(*Definition->GetPathName());
 int Stage=0;auto Run=[&](const char* Code){++Stage;auto R=Lua.safe_script(Code,sol::script_pass_on_error);if(!R.valid()){sol::error E=R;AddError(FString::Printf(TEXT("Heightmap stage%d: %s"),Stage,UTF8_TO_TCHAR(E.what())));for(const auto& Trace:Session.Trace)AddError(Trace);return false;}return true;};
 if(!Run(R"lua(
  before=open_mesh_terrain():list('terrains').total
  local info=assert(inspect_mesh_terrain_heightmap(png,{sections_x=2}))
  assert(info.width==3 and info.height==2 and info.vertex_count==8 and info.triangle_count==4)
  imported=assert(import_mesh_terrain_heightmap(png,{definition=definition,size_x=200,size_y=100,height_range=65535,z_offset=-100,sections_x=2}))
  assert(imported.source_count==2)
  local source=assert(open_mesh_terrain_source(imported.source_ids[1]))
  assert(source:sample({position={x=-100,y=-50,z=-100}}).position.z==-100)
 )lua"))return false;
 if(!TestTrue(TEXT("Undo imported terrain and all source actors"),GEditor->UndoTransaction()))return false;
 if(!Run("assert(open_mesh_terrain():list('terrains').total==before)"))return false;
 if(!TestTrue(TEXT("Redo imported terrain"),GEditor->RedoTransaction()))return false;
 if(!Run(R"lua(
  local terrain=assert(open_mesh_terrain(imported.terrain_path))
  assert(terrain:info().modifier_count==2)
  local first=assert(open_mesh_terrain_source(imported.source_ids[1]))
  local last=assert(open_mesh_terrain_source(imported.source_ids[2]))
  assert(first:info().vertex_count==4 and first:info().triangle_count==2)
  assert(last:info().vertex_count==4 and last:info().triangle_count==2)
  local corner=first:sample({position={x=-100,y=-50,z=-100}}).position
  assert(corner.x==-100 and corner.y==-50 and corner.z==-100)
  assert(last:sample({position={x=100,y=50,z=65435}}).position.z==65435)
  assert(import_mesh_terrain_heightmap(png,{terrain_path=imported.terrain_path})==nil)
  appended=assert(import_mesh_terrain_heightmap(png,{terrain_path=imported.terrain_path,seam_policy='independent',center={x=500,y=0}}))
  assert(terrain:info().modifier_count==3)
 )lua"))return false;
 if(!TestTrue(TEXT("Undo append preserves previous source actors"),GEditor->UndoTransaction()))return false;
 if(!Run("assert(open_mesh_terrain(imported.terrain_path):info().modifier_count==2)"))return false;
 TSet<UPackage*> PackagesBefore;for(TObjectIterator<UPackage> It;It;++It)PackagesBefore.Add(*It);
 LevelPackage->SetDirtyFlag(false);SetCommitFailureAfterSources(1);
 if(!Run("assert(import_mesh_terrain_heightmap(png,{definition=definition,sections_x=2})==nil);assert(open_mesh_terrain():list('terrains').total==before+1)"))return false;
 SetCommitFailureAfterSources(-1);
 TestFalse(TEXT("partial source creation rollback restores level dirty"),LevelPackage->IsDirty());
 for(TObjectIterator<UPackage> It;It;++It)if(!PackagesBefore.Contains(*It)&&It->GetName().Contains(TEXT("__ExternalActors__")))TestFalse(TEXT("newly rolled back external actor package is clean"),It->IsDirty());
 SetCommitFailureAfterSources(1);
 if(!Run("assert(import_mesh_terrain_heightmap(png,{terrain_path=imported.terrain_path,seam_policy='independent',sections_x=2,center={x=10000,y=0}})==nil);assert(open_mesh_terrain(imported.terrain_path):info().modifier_count==2);assert(open_mesh_terrain_source(imported.source_ids[1]):sample({position={x=-100,y=-50,z=-100}}).position.z==-100)"))return false;
 SetCommitFailureAfterSources(-1);
 TestFalse(TEXT("partial append rollback restores level dirty"),LevelPackage->IsDirty());
 SetCommitFailureAfterSources(1);SetRollbackDeletionFailure(true);
 if(!Run("assert(import_mesh_terrain_heightmap(png,{definition=definition,sections_x=2})==nil);assert(open_mesh_terrain():list('terrains').total==before+2)"))return false;
 SetCommitFailureAfterSources(-1);SetRollbackDeletionFailure(false);
 TestTrue(TEXT("incomplete compensation reports retained Undo"),Session.Trace.Last().Contains(TEXT("Undo transaction retained")));
 if(!TestTrue(TEXT("Undo removes retained source and owning terrain"),GEditor->UndoTransaction()))return false;
 if(!Run("assert(open_mesh_terrain():list('terrains').total==before+1);assert(open_mesh_terrain(imported.terrain_path):info().modifier_count==2)"))return false;
 sol::table Imported=Lua["imported"];const std::string ExistingPath=Imported.get<std::string>("terrain_path");
 auto* Existing=FindObject<AMeshPartition>(nullptr,UTF8_TO_TCHAR(ExistingPath.c_str()));
 if(!TestNotNull(TEXT("terrain for nested transaction"),Existing))return false;
 const FString OriginalLabel=Existing->GetActorLabel();
 {
  FScopedTransaction Outer(NSLOCTEXT("NeoStack","HeightmapOuterUndo","Heightmap outer earlier edit"));
  Existing->Modify();Existing->SetActorLabel(TEXT("Earlier edit must survive failed nested import"));
  SetCommitFailureAfterSources(1);
  if(!Run("assert(import_mesh_terrain_heightmap(png,{terrain_path=imported.terrain_path,seam_policy='independent',sections_x=2})==nil);assert(open_mesh_terrain(imported.terrain_path):info().modifier_count==2)"))return false;
  SetCommitFailureAfterSources(-1);
 }
 if(!TestTrue(TEXT("Undo preserved outer transaction earlier edit"),GEditor->UndoTransaction()))return false;
 TestEqual(TEXT("earlier label restored"),Existing->GetActorLabel(),OriginalLabel);
 if(!Run("assert(open_mesh_terrain(imported.terrain_path):info().modifier_count==2);assert(open_mesh_terrain_source(imported.source_ids[1]):info().vertex_count==4)"))return false;
 return true;
}
#endif
