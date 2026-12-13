#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainConversionBinding.h"
#include "MeshTerrainExtensionBinding.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshAttributes.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "FileHelpers.h"
#include "HAL/PlatformMath.h"
#include <limits>
#include "Editor.h"
#include "EngineUtils.h"
#include "Engine/Level.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
namespace
{
UStaticMesh* MakeConversionFixture(UPackage* Package,const TCHAR* Name=TEXT("SourceMesh"))
{
 auto* Asset=NewObject<UStaticMesh>(Package,Name,RF_Transactional);
 Asset->AddSourceModel();auto& Settings=Asset->GetSourceModel(0).BuildSettings;
 Settings.bRecomputeNormals=false;Settings.bRecomputeTangents=false;Settings.BuildScale3D=FVector(2,3,4);
 auto* Material0=NewObject<UMaterial>(Package,TEXT("Material0"));auto* Material1=NewObject<UMaterial>(Package,TEXT("Material1"));
 Asset->GetStaticMaterials().Add(FStaticMaterial(Material0,FName(TEXT("Slot0"))));Asset->GetStaticMaterials().Add(FStaticMaterial(Material1,FName(TEXT("Slot1"))));
 FMeshDescription Mesh;FStaticMeshAttributes Attributes(Mesh);Attributes.Register();
 auto Positions=Attributes.GetVertexPositions();auto UVs=Attributes.GetVertexInstanceUVs();UVs.SetNumChannels(2);
 auto Normals=Attributes.GetVertexInstanceNormals();auto Tangents=Attributes.GetVertexInstanceTangents();auto Signs=Attributes.GetVertexInstanceBinormalSigns();auto Colors=Attributes.GetVertexInstanceColors();
 const FVector3f Points[]={FVector3f(0,0,0),FVector3f(10,0,0),FVector3f(0,10,0),FVector3f(0,0,10)};
 FVertexID Vertices[4];for(int32 I=0;I<4;++I){Vertices[I]=Mesh.CreateVertex();Positions[Vertices[I]]=Points[I];}
 for(int32 Face=0;Face<2;++Face)
 {
  auto Group=Mesh.CreatePolygonGroup();Attributes.GetPolygonGroupMaterialSlotNames()[Group]=FName(Face==0?TEXT("Slot1"):TEXT("Slot0"));
  TArray<FVertexInstanceID> Corners;
  for(int32 I=0;I<3;++I)
  {
   const int32 Vertex=Face==0?I:(I==0?0:(I==1?3:1));auto Instance=Mesh.CreateVertexInstance(Vertices[Vertex]);Corners.Add(Instance);
   UVs.Set(Instance,0,FVector2f(I*.25f,Face*.5f));UVs.Set(Instance,1,FVector2f(I*.1f,.75f));
   Normals[Instance]=Face==0?FVector3f(0,0,1):FVector3f(0,1,0);Tangents[Instance]=FVector3f(1,0,0);Signs[Instance]=1;
   Colors[Instance]=FVector4f(.25f,.5f,1,1);
  }
  Mesh.CreatePolygon(Group,Corners);
 }
 Asset->CreateMeshDescription(0,MoveTemp(Mesh));Asset->CommitMeshDescription(0);
 Asset->GetSectionInfoMap().Set(0,0,FMeshSectionInfo(1));Asset->GetSectionInfoMap().Set(0,1,FMeshSectionInfo(0));
 return Asset;
}
bool CheckConversion(FAutomationTestBase& Test,const UE::Geometry::FDynamicMesh3& Mesh)
{
 bool Good=Test.TestEqual(TEXT("two triangles survive"),Mesh.TriangleCount(),2);
 if(!Test.TestTrue(TEXT("attributes survive"),Mesh.HasAttributes()))return false;
 const auto* A=Mesh.Attributes();Good&=Test.TestEqual(TEXT("two UV layers"),A->NumUVLayers(),2);
 Good&=Test.TestTrue(TEXT("tangent space retained"),A->HasTangentSpace());Good&=Test.TestTrue(TEXT("colors retained"),A->HasPrimaryColors());
 if(!A->HasMaterialID())return Test.TestTrue(TEXT("material IDs retained"),false);
 Good&=Test.TestEqual(TEXT("section0 remaps slot1"),A->GetMaterialID()->GetValue(0),1);Good&=Test.TestEqual(TEXT("section1 remaps slot0"),A->GetMaterialID()->GetValue(1),0);
 const auto Bounds=Mesh.GetBounds();Good&=Test.TestTrue(TEXT("build scale applied once"),Bounds.Max.Equals(FVector3d(20,30,40),1e-6));
 if(A->NumUVLayers()==2){auto IDs=A->GetUVLayer(1)->GetTriangle(0);Good&=Test.TestTrue(TEXT("second UV values preserved"),A->GetUVLayer(1)->GetElement(IDs.A).Equals(FVector2f(0,.75f),1e-6f));}
 if(A->HasPrimaryColors()){auto IDs=A->PrimaryColors()->GetTriangle(0);const FVector4f Color=A->PrimaryColors()->GetElement(IDs.A);Good&=Test.TestTrue(TEXT("native linear to sRGB policy"),Color.X>.5f&&Color.X<.55f&&Color.Y>.73f&&Color.Y<.74f);}
 auto NormalIDs=A->PrimaryNormals()->GetTriangle(1);Good&=Test.TestTrue(TEXT("hard normal retained"),A->PrimaryNormals()->GetElement(NormalIDs.A).Equals(FVector3f(0,1,0),1e-6f));return Good;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainStaticMeshStageTest,"NeoStack.MeshTerrain.StaticMeshStageAttributes",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainStaticMeshStageTest::RunTest(const FString& Parameters)
{
 UPackage* Package=CreatePackage(*FString::Printf(TEXT("/Temp/StaticMeshStage_%s"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
 TStrongObjectPtr<UStaticMesh> Asset(MakeConversionFixture(Package));Package->SetDirtyFlag(false);
 NSAIMeshTerrainImport::FSourceSection S;FString Error;
 if(!TestTrue(TEXT("authored source conversion"),NSAIMeshTerrainConversion::StageStaticMesh(Asset.Get(),0,false,FTransform::Identity,S,Error))){AddError(Error);return false;}
 CheckConversion(*this,S.Mesh);TestEqual(TEXT("source material pointers"),S.Materials[1],Asset->GetStaticMaterials()[1].MaterialInterface.Get());
 TestFalse(TEXT("conversion does not dirty asset"),Package->IsDirty());
 TestEqual(TEXT("source geometry unchanged by buildscale"),FStaticMeshConstAttributes(*Asset->GetMeshDescription(0)).GetVertexPositions()[FVertexID(1)],FVector3f(10,0,0));
 TestFalse(TEXT("invalid LOD cannot silently clamp"),NSAIMeshTerrainConversion::StageStaticMesh(Asset.Get(),1,false,FTransform::Identity,S,Error));
 TestFalse(TEXT("missing hires cannot fall back"),NSAIMeshTerrainConversion::StageStaticMesh(Asset.Get(),0,true,FTransform::Identity,S,Error));
 TestFalse(TEXT("negative world scale rejected"),NSAIMeshTerrainConversion::StageStaticMesh(Asset.Get(),0,false,FTransform(FQuat::Identity,FVector::ZeroVector,FVector(-1)),S,Error));
 auto* Description=Asset->GetMeshDescription(0);FStaticMeshAttributes Attributes(*Description);
 auto Positions=Attributes.GetVertexPositions();const FVector3f Original=Positions[FVertexID(1)];Positions[FVertexID(1)]=FVector3f(std::numeric_limits<float>::quiet_NaN(),0,0);
 TestFalse(TEXT("nonfinite authored position refused before native build processing"),NSAIMeshTerrainConversion::StageStaticMesh(Asset.Get(),0,false,FTransform::Identity,S,Error));Positions[FVertexID(1)]=Original;
 auto UVs=Attributes.GetVertexInstanceUVs();const FVector2f OriginalUV=UVs.Get(FVertexInstanceID(0),0);UVs.Set(FVertexInstanceID(0),0,FVector2f(std::numeric_limits<float>::quiet_NaN(),0));
 TestFalse(TEXT("nonfinite UV refused"),NSAIMeshTerrainConversion::StageStaticMesh(Asset.Get(),0,false,FTransform::Identity,S,Error));UVs.Set(FVertexInstanceID(0),0,OriginalUV);
 Asset->GetSectionInfoMap().Set(0,0,FMeshSectionInfo(100));TestFalse(TEXT("invalid material slot refuses native clamp"),NSAIMeshTerrainConversion::StageStaticMesh(Asset.Get(),0,false,FTransform::Identity,S,Error));Asset->GetSectionInfoMap().Set(0,0,FMeshSectionInfo(1));
 Asset->GetSourceModel(0).BuildSettings.BuildScale3D=FVector(1e30);TestFalse(TEXT("unsafe buildscale refused before native float geometry"),NSAIMeshTerrainConversion::StageStaticMesh(Asset.Get(),0,false,FTransform::Identity,S,Error));Asset->GetSourceModel(0).BuildSettings.BuildScale3D=FVector(2,3,4);
 TestEqual(TEXT("failed staging retains prior detached geometry"),S.Mesh.TriangleCount(),2);
 TestFalse(TEXT("all failures leave asset clean"),Package->IsDirty());return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainPersistentConversionFixtureTest,"NeoStack.MeshTerrain.StaticMeshPersistentFixture",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainPersistentConversionFixtureTest::RunTest(const FString& Parameters)
{
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))||!FParse::Param(FCommandLine::Get(),TEXT("NeoStackPersistConversionFixture"))){AddWarning(TEXT("Persistent fixture setup not exercised: requires both explicit fixture flags"));return true;}
 if(FPaths::GetBaseFilename(FPaths::GetProjectFilePath())!=TEXT("NeoStackSupportTest")){AddError(TEXT("Fixture save is restricted to the existing NeoStackSupportTest project"));return false;}
 const FString PackageName=TEXT("/Game/NeoStackSupport/MeshTerrain/SM_ConversionFixture");
 if(FPackageName::DoesPackageExist(PackageName)||FindPackage(nullptr,*PackageName)){AddInfo(TEXT("Existing conversion fixture preserved; no overwrite"));return true;}
 auto* Package=CreatePackage(*PackageName);TStrongObjectPtr<UStaticMesh> Asset(MakeConversionFixture(Package,TEXT("SM_ConversionFixture")));
 Asset->SetFlags(RF_Public|RF_Standalone);for(auto& Material:Asset->GetStaticMaterials())Material.MaterialInterface->SetFlags(RF_Public|RF_Standalone);
 TArray<FText> Errors;Asset->Build(true,&Errors);for(const FText& Error:Errors)AddError(Error.ToString());if(!Errors.IsEmpty())return false;
 Asset->MarkPackageDirty();TArray<UPackage*> Packages{Package};
 if(!TestTrue(TEXT("save newly owned rich fixture"),UEditorLoadingAndSavingUtils::SavePackages(Packages,false)))return false;
 AddInfo(TEXT("Saved reusable fixture /Game/NeoStackSupport/MeshTerrain/SM_ConversionFixture.SM_ConversionFixture; material objects Material0 and Material1 share the package"));return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainStaticMeshUndoTest,"NeoStack.MeshTerrain.StaticMeshCopyUndoAndMaterials",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainStaticMeshUndoTest::RunTest(const FString& Parameters)
{
 using namespace UE::MeshPartition;
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))){AddWarning(TEXT("Not exercised: requires dedicated WP fixture flag"));return true;}
 UWorld* W=GEditor?GEditor->GetEditorWorldContext().World():nullptr;if(!W||!W->GetWorldPartition()||GEditor->PlayWorld)return false;
 UPackage* Package=CreatePackage(*FString::Printf(TEXT("/Temp/StaticMeshCopy_%s"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
 TStrongObjectPtr<UStaticMesh> Asset(MakeConversionFixture(Package));TStrongObjectPtr<UMeshPartitionDefinition> Definition(NewObject<UMeshPartitionDefinition>(Package,TEXT("Definition"),RF_Transactional));Package->SetDirtyFlag(false);
 TSet<TWeakObjectPtr<AActor>> Before;for(TActorIterator<AActor> It(W);It;++It)Before.Add(*It);
 auto* LevelPackage=W->PersistentLevel->GetPackage();const bool WasDirty=LevelPackage->IsDirty();
 ON_SCOPE_EXIT{
  NSAIMeshTerrainImport::SetCommitFailureAfterSources(-1);
  TArray<AActor*> Created,Terrains;for(TActorIterator<AActor> It(W);It;++It)if(!Before.Contains(*It)){if(It->IsA<AMeshPartition>())Terrains.Add(*It);else if(It->FindComponentByClass<UMeshProviderModifier>())Created.Add(*It);}
  Created.Append(Terrains);for(AActor* A:Created){auto* P=A->GetPackage();W->EditorDestroyActor(A,true);if(P!=LevelPackage)P->SetDirtyFlag(false);}LevelPackage->SetDirtyFlag(WasDirty);Package->SetDirtyFlag(false);
 };
 sol::state Lua;Lua.open_libraries(sol::lib::base);FLuaSessionData Session;NSAIMeshTerrainConversion::BindLua(Lua,Session);NSAIMeshTerrainExtension::BindMeshTerrainLua(Lua,Session);
 Lua["asset"]=TCHAR_TO_UTF8(*Asset->GetPathName());Lua["definition"]=TCHAR_TO_UTF8(*Definition->GetPathName());
 auto Run=[&](const char* Code){auto R=Lua.safe_script(Code,sol::script_pass_on_error);if(!R.valid()){sol::error E=R;AddError(UTF8_TO_TCHAR(E.what()));for(auto& Trace:Session.Trace)AddError(Trace);return false;}return true;};
 if(!Run("result=assert(import_mesh_terrain_static_mesh(asset,{definition=definition,location={x=100,y=200,z=300},scale=2}));assert(result.source_count==1 and result.material_count==2)"))return false;
 sol::table R=Lua["result"];sol::table Ids=R["source_ids"];const FString SourcePath=UTF8_TO_TCHAR(Ids.get<std::string>(1).c_str());
 auto Check=[&](){auto* Source=FindObject<UMeshProviderModifier>(nullptr,*SourcePath);if(!TestNotNull(TEXT("created provider exists"),Source))return false;CheckConversion(*this,*Source->GetMesh());auto* Component=Cast<UDynamicMeshComponent>(Source->GetDefaultSubobjectByName(TEXT("MeshComponent")));if(!TestNotNull(TEXT("source internal mesh component exists"),Component))return false;TestEqual(TEXT("slot0 assignment"),Component->GetMaterial(0),Asset->GetStaticMaterials()[0].MaterialInterface.Get());TestEqual(TEXT("slot1 assignment"),Component->GetMaterial(1),Asset->GetStaticMaterials()[1].MaterialInterface.Get());TestTrue(TEXT("world transform retained"),Source->GetComponentTransform().Equals(FTransform(FQuat::Identity,FVector(100,200,300),FVector(2)),1e-6));return true;};
 if(!Check())return false;
 if(!TestTrue(TEXT("Undo source creation"),GEditor->UndoTransaction()))return false;
 if(!Run("assert(open_mesh_terrain(result.terrain_path)==nil)"))return false;
 if(!TestTrue(TEXT("Redo source creation"),GEditor->RedoTransaction())||!Check())return false;
 if(!Run("assert(import_mesh_terrain_static_mesh(asset,{terrain_path=result.terrain_path})==nil);appended=assert(import_mesh_terrain_static_mesh(asset,{terrain_path=result.terrain_path,seam_policy='independent'}));assert(open_mesh_terrain(result.terrain_path):info().modifier_count==2)"))return false;
 if(!TestTrue(TEXT("Undo append"),GEditor->UndoTransaction())||!Check())return false;
 if(!Run("assert(open_mesh_terrain(result.terrain_path):info().modifier_count==1)"))return false;
 LevelPackage->SetDirtyFlag(false);NSAIMeshTerrainImport::SetCommitFailureAfterSources(0);
 if(!Run("assert(import_mesh_terrain_static_mesh(asset,{definition=definition})==nil)"))return false;
 NSAIMeshTerrainImport::SetCommitFailureAfterSources(-1);TestFalse(TEXT("failed copy restores level dirty"),LevelPackage->IsDirty());TestFalse(TEXT("input asset never dirtied"),Package->IsDirty());
 FActorSpawnParameters Spawn;Spawn.OverrideLevel=W->PersistentLevel;Spawn.ObjectFlags=RF_Transactional;
 AActor* Input=W->SpawnActor<AActor>(Spawn);if(!TestNotNull(TEXT("component input actor"),Input))return false;
 ON_SCOPE_EXIT{if(IsValid(Input)){auto* P=Input->GetPackage();W->EditorDestroyActor(Input,true);if(P!=LevelPackage)P->SetDirtyFlag(false);}};
 auto* Root=NewObject<USceneComponent>(Input,NAME_None,RF_Transactional);Input->AddInstanceComponent(Root);Input->SetRootComponent(Root);Root->RegisterComponent();
 Input->SetActorTransform(FTransform(FRotator(0,35,0),FVector(300,400,500),FVector(2)));
 auto* Static=NewObject<UStaticMeshComponent>(Input,NAME_None,RF_Transactional);Input->AddInstanceComponent(Static);Static->SetupAttachment(Root);Static->SetRelativeLocation(FVector(30,40,50));Static->SetStaticMesh(Asset.Get());Static->SetMaterial(0,Asset->GetMaterial(1));Static->RegisterComponent();
 NSAIMeshTerrainImport::FSourceSection StaticStage;FString StageError;
 if(!TestTrue(TEXT("stage transformed static component"),NSAIMeshTerrainConversion::StageComponent(Static,0,false,StaticStage,StageError))){AddError(StageError);return false;}
 TestTrue(TEXT("component hierarchy transform retained"),StaticStage.WorldTransform.Equals(Static->GetComponentTransform()));
 TestEqual(TEXT("effective material override retained"),StaticStage.Materials[0],Asset->GetMaterial(1));
 CheckConversion(*this,StaticStage.Mesh);
 auto* Dynamic=NewObject<UDynamicMeshComponent>(Input,NAME_None,RF_Transactional);Input->AddInstanceComponent(Dynamic);Dynamic->SetupAttachment(Root);Dynamic->SetRelativeLocation(FVector(-30,0,0));
 UE::Geometry::FDynamicMesh3 Snapshot=StaticStage.Mesh;
 // Include a sparse, unreferenced vertex to verify exact authored layout copy.
 int Spare=Snapshot.AppendVertex(FVector3d(1,2,3));Snapshot.AppendVertex(FVector3d(7,8,9));Snapshot.RemoveVertex(Spare,false);
 Dynamic->SetMesh(UE::Geometry::FDynamicMesh3(Snapshot));Dynamic->ConfigureMaterialSet(StaticStage.Materials);Dynamic->RegisterComponent();
 Input->GetPackage()->SetDirtyFlag(false);const FTransform InputTransform=Input->GetActorTransform();
 UE::Geometry::FDynamicMesh3::FSameAsOptions Same;Same.bCheckEdgeIDs=true;Same.bCheckNormals=true;Same.bCheckColors=true;Same.bCheckUVs=true;Same.bCheckGroups=true;Same.bCheckAttributes=true;Same.EpsilonFloat=0;Same.EpsilonDouble=0;
 auto InputUnchanged=[&](){bool Equal=false;Dynamic->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M){Equal=M.IsSameAs(Snapshot,Same);});return TestTrue(TEXT("complete dynamic input and attributes unchanged"),Equal)&&TestTrue(TEXT("input actor transform unchanged"),Input->GetActorTransform().Equals(InputTransform))&&TestFalse(TEXT("input package remains clean"),Input->GetPackage()->IsDirty());};
 NSAIMeshTerrainImport::FSourceSection DynamicStage;
 if(!TestTrue(TEXT("stage current dynamic mesh"),NSAIMeshTerrainConversion::StageComponent(Dynamic,0,false,DynamicStage,StageError))){AddError(StageError);return false;}
 TestTrue(TEXT("all dynamic staged attributes preserved"),DynamicStage.Mesh.IsSameAs(Snapshot,Same));
 Lua["component"]=TCHAR_TO_UTF8(*Dynamic->GetPathName());
 Lua["short_component"]=TCHAR_TO_UTF8(*Dynamic->GetName());
 if(!Run("assert(inspect_mesh_terrain_component(short_component)==nil);assert(import_mesh_terrain_component(short_component,{definition=definition})==nil)"))return false;
 auto CountCopyActors=[&](){int32 Count=0;for(TActorIterator<AActor> It(W);It;++It)if(It->IsA<AMeshPartition>()||It->FindComponentByClass<UMeshProviderModifier>())++Count;return Count;};
 const int32 BeforeComponentCopy=CountCopyActors();
 if(!Run("component_copy=assert(import_mesh_terrain_component(component,{definition=definition}));assert(component_copy.representation=='authored_component_mesh')"))return false;
 auto CheckComponentCopy=[&](){sol::table Copy=Lua["component_copy"];sol::table Paths=Copy["source_ids"];auto* Provider=FindObject<UMeshProviderModifier>(nullptr,UTF8_TO_TCHAR(Paths.get<std::string>(1).c_str()));return TestNotNull(TEXT("component provider"),Provider)&&TestTrue(TEXT("complete copied geometry/attributes"),Provider->GetMesh()->IsSameAs(Snapshot,Same))&&TestTrue(TEXT("copied component worldtransform"),Provider->GetComponentTransform().Equals(Dynamic->GetComponentTransform()))&&InputUnchanged();};
 if(!CheckComponentCopy())return false;
 TestEqual(TEXT("component copy creates terrain and provider"),CountCopyActors(),BeforeComponentCopy+2);
 if(!TestTrue(TEXT("Undo component copy"),GEditor->UndoTransaction())||!InputUnchanged())return false;
 TestEqual(TEXT("Undo removes copied terrain and provider"),CountCopyActors(),BeforeComponentCopy);
 if(!TestTrue(TEXT("Redo component copy"),GEditor->RedoTransaction())||!CheckComponentCopy())return false;
 TestEqual(TEXT("Redo restores copied terrain and provider"),CountCopyActors(),BeforeComponentCopy+2);
 NSAIMeshTerrainImport::SetCommitFailureAfterSources(0);
 if(!Run("assert(import_mesh_terrain_component(component,{definition=definition})==nil)"))return false;
 NSAIMeshTerrainImport::SetCommitFailureAfterSources(-1);
 if(!InputUnchanged())return false;
 TestEqual(TEXT("failed component copy leaves actor set unchanged"),CountCopyActors(),BeforeComponentCopy+2);
 TestFalse(TEXT("dynamic HiRes rejected"),NSAIMeshTerrainConversion::StageComponent(Dynamic,0,true,DynamicStage,StageError));
 Dynamic->SetRelativeScale3D(FVector(1,2,1));TestFalse(TEXT("nonuniform component rejected"),NSAIMeshTerrainConversion::StageComponent(Dynamic,0,false,DynamicStage,StageError));Dynamic->SetRelativeScale3D(FVector(1));Input->GetPackage()->SetDirtyFlag(false);
 for(UClass* Unsupported:{UInstancedStaticMeshComponent::StaticClass(),USplineMeshComponent::StaticClass()}){auto* C=NewObject<USceneComponent>(Input,Unsupported);Input->AddInstanceComponent(C);C->RegisterComponent();TestFalse(TEXT("instanced/deformed component rejected"),NSAIMeshTerrainConversion::StageComponent(C,0,false,DynamicStage,StageError));C->DestroyComponent();}
 UE::Geometry::FDynamicMesh3 Bad=Snapshot;Bad.Attributes()->PrimaryUV()->SetElement(0,FVector2f(std::numeric_limits<float>::quiet_NaN(),0));Dynamic->SetMesh(MoveTemp(Bad));
 TestFalse(TEXT("nonfinite component UV refused"),NSAIMeshTerrainConversion::StageComponent(Dynamic,0,false,DynamicStage,StageError));Dynamic->SetMesh(UE::Geometry::FDynamicMesh3(Snapshot));Input->GetPackage()->SetDirtyFlag(false);
 Bad=Snapshot;Bad.EnableVertexNormals(FVector3f(0,0,1));Bad.SetVertexNormal(0,FVector3f(std::numeric_limits<float>::quiet_NaN(),0,1));Dynamic->SetMesh(MoveTemp(Bad));
 TestFalse(TEXT("nonfinite per-vertex normal refused"),NSAIMeshTerrainConversion::StageComponent(Dynamic,0,false,DynamicStage,StageError));Dynamic->SetMesh(UE::Geometry::FDynamicMesh3(Snapshot));Input->GetPackage()->SetDirtyFlag(false);
 Bad=Snapshot;Bad.Attributes()->AttachMorphTargetAttribute(TEXT("UnsupportedMorph"),new UE::Geometry::FDynamicMeshMorphTargetAttribute(&Bad));Dynamic->SetMesh(MoveTemp(Bad));Input->GetPackage()->SetDirtyFlag(false);
 TestFalse(TEXT("separately stored morph attributes refused before copy"),NSAIMeshTerrainConversion::StageComponent(Dynamic,0,false,DynamicStage,StageError));
 auto MorphRefusal=Lua.safe_script("assert(inspect_mesh_terrain_component(component)==nil)",sol::script_pass_on_error);TestTrue(TEXT("morph refusal survives through Lua"),MorphRefusal.valid());
 TestFalse(TEXT("morph refusal leaves input clean"),Input->GetPackage()->IsDirty());Dynamic->SetMesh(UE::Geometry::FDynamicMesh3(Snapshot));Input->GetPackage()->SetDirtyFlag(false);
 Bad=Snapshot;
 PRAGMA_DISABLE_DEPRECATION_WARNINGS
 Bad.Attributes()->AttachTriangleLabelAttribute(TEXT("InternalLabels"),new UE::Geometry::FDynamicMeshTriangleLabelAttribute(&Bad));
 PRAGMA_ENABLE_DEPRECATION_WARNINGS
 Dynamic->SetMesh(MoveTemp(Bad));Input->GetPackage()->SetDirtyFlag(false);
 TestFalse(TEXT("internal triangle labels refuse before copy or split"),NSAIMeshTerrainConversion::StageComponent(Dynamic,0,false,DynamicStage,StageError));
 auto LabelRefusal=Lua.safe_script("assert(inspect_mesh_terrain_component(component)==nil)",sol::script_pass_on_error);TestTrue(TEXT("triangle label refusal survives through Lua"),LabelRefusal.valid());
 TestFalse(TEXT("triangle label refusal leaves input clean"),Input->GetPackage()->IsDirty());Dynamic->SetMesh(UE::Geometry::FDynamicMesh3(Snapshot));Input->GetPackage()->SetDirtyFlag(false);
 TestEqual(TEXT("input static component material override unchanged"),Static->GetMaterial(0),Asset->GetMaterial(1));
 TestTrue(TEXT("input static component asset unchanged"),Static->GetStaticMesh()==Asset.Get());
 TestFalse(TEXT("input static asset package remains clean"),Package->IsDirty());
 NSAIMeshTerrainImport::FSourceSection FinalStatic;
 if(!NSAIMeshTerrainConversion::StageStaticMesh(Asset.Get(),0,false,FTransform::Identity,FinalStatic,StageError))return false;
 TestTrue(TEXT("input static authored geometry remains unchanged"),FinalStatic.Mesh.IsSameAs(StaticStage.Mesh,Same));
 return InputUnchanged();
}
#endif
