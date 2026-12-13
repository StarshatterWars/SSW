#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "MeshTerrainConversionBinding.h"
#include "ConversionUtils/SceneComponentToDynamicMesh.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Editor.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
namespace NSAIMeshTerrainConversion
{
namespace
{
std::string Text(const FString& V){return TCHAR_TO_UTF8(*V);}
sol::object Fail(sol::state& L,FLuaSessionData& S,const FString& E){S.Log(TEXT("[FAIL] mesh_terrain_conversion -> ")+E);return sol::make_object(L,sol::lua_nil);}
bool Keys(sol::table O,const TSet<FString>& Allowed,FString& E)
{
 for(auto P:O)if(!P.first.is<std::string>()||!Allowed.Contains(UTF8_TO_TCHAR(P.first.as<std::string>().c_str()))){E=TEXT("Unknown static mesh conversion option");return false;}
 return true;
}
bool Number(sol::table O,const char* K,double Default,double Min,double Max,double& Out,FString& E)
{
 sol::object V=O[K];Out=Default;
 if(V.valid()&&V!=sol::lua_nil){if(!V.is<double>()){E=TEXT("Expected numeric option: ")+FString(UTF8_TO_TCHAR(K));return false;}Out=V.as<double>();}
 if(!FMath::IsFinite(Out)||Out<Min||Out>Max){E=TEXT("Out of range option: ")+FString(UTF8_TO_TCHAR(K));return false;}return true;
}
bool LODOptions(sol::table O,int32& LOD,bool& HiRes,FString& E)
{
 double N;if(!Number(O,"lod",0,0,64,N,E))return false;
 if(N!=FMath::FloorToDouble(N)){E=TEXT("lod must be an integer");return false;}LOD=int32(N);
 sol::object V=O["hires"];if(V.valid()&&V!=sol::lua_nil&&!V.is<bool>()){E=TEXT("hires must be boolean");return false;}
 HiRes=O.get_or("hires",false);if(HiRes&&LOD!=0){E=TEXT("hires uses lod=0 only");return false;}return true;
}
sol::table Info(sol::state& L,UStaticMesh* A,const NSAIMeshTerrainImport::FSourceSection& S,int32 LOD,bool HiRes)
{
 sol::table R=L.create_table(),Materials=L.create_table();
 R["asset_path"]=A?Text(A->GetPathName()):std::string();R["lod"]=LOD;R["hires"]=HiRes;R["section_count"]=1;
 R["vertex_count"]=S.Mesh.VertexCount();R["triangle_count"]=S.Mesh.TriangleCount();R["material_count"]=S.Materials.Num();
 for(int32 I=0;I<S.Materials.Num();++I)Materials[I+1]=S.Materials[I]?Text(S.Materials[I]->GetPathName()):std::string();
 R["material_paths"]=Materials;R["uv_layer_count"]=S.Mesh.HasAttributes()?S.Mesh.Attributes()->NumUVLayers():0;
 sol::table MaterialTriangles=L.create_table();TArray<int32> Counts;Counts.Init(0,S.Materials.Num());
 if(S.Mesh.HasAttributes()&&S.Mesh.Attributes()->HasMaterialID())for(int TID:S.Mesh.TriangleIndicesItr()){int32 ID=S.Mesh.Attributes()->GetMaterialID()->GetValue(TID);if(Counts.IsValidIndex(ID))++Counts[ID];}
 for(int32 I=0;I<Counts.Num();++I)MaterialTriangles[I+1]=Counts[I];R["material_triangle_counts"]=MaterialTriangles;
 R["has_colors"]=S.Mesh.HasAttributes()&&S.Mesh.Attributes()->HasPrimaryColors();
 R["has_tangents"]=S.Mesh.HasAttributes()&&S.Mesh.Attributes()->HasTangentSpace();
 FBox Bounds(ForceInit);for(int VID:S.Mesh.VertexIndicesItr())Bounds+=S.WorldTransform.TransformPosition(S.Mesh.GetVertex(VID));
 auto Vector=[&](FVector V){sol::table T=L.create_table();T["x"]=V.X;T["y"]=V.Y;T["z"]=V.Z;return T;};
 R["bounds_min"]=Vector(Bounds.Min);R["bounds_max"]=Vector(Bounds.Max);return R;
}
}
bool StageStaticMesh(UStaticMesh* Asset,int32 LOD,bool HiRes,const FTransform& Transform,NSAIMeshTerrainImport::FSourceSection& Out,FString& Error)
{
 using namespace NSAIMeshTerrainImport;
 if(!IsInGameThread()||!IsValid(Asset)){Error=TEXT("A valid static mesh asset on the game thread is required");return false;}
 if(Asset->IsCompiling()){Error=TEXT("Static mesh is compiling; retry after asset compilation completes");return false;}
 const FVector Scale=Transform.GetScale3D();
 if(Transform.ContainsNaN()||Scale.X<=0||!Scale.Equals(FVector(Scale.X),1e-8)){Error=TEXT("Only finite positive uniform world scale is supported");return false;}
 // Native conversion clamps source indices even when closest-LOD fallback is
 // disabled. Validate the selected source explicitly before entering that API.
 if(LOD<0||(HiRes?LOD!=0||!Asset->IsHiResMeshDescriptionValid():LOD>=Asset->GetNumSourceModels()||!Asset->IsMeshDescriptionValid(LOD))){Error=TEXT("Requested authored source LOD is unavailable; render/generated LOD fallback is disabled");return false;}
 const FMeshDescription* Description=HiRes?Asset->GetHiResMeshDescription():Asset->GetMeshDescription(LOD);
 if(!Description||Description->Vertices().Num()==0||Description->Vertices().Num()>65536||Description->Triangles().Num()==0||Description->VertexInstances().Num()>65536||Description->Triangles().Num()>131072){Error=TEXT("Source must contain geometry within65536 vertices/vertex instances and131072 triangles");return false;}
 if(Asset->GetStaticMaterials().Num()>64){Error=TEXT("Static mesh material slot limit is64");return false;}
 const auto& Settings=HiRes?Asset->GetHiResSourceModel().BuildSettings:Asset->GetSourceModel(LOD).BuildSettings;
 if(Settings.BuildScale3D.ContainsNaN()||Settings.BuildScale3D.X<=0||Settings.BuildScale3D.Y<=0||Settings.BuildScale3D.Z<=0){Error=TEXT("Source build scale must be finite and positive");return false;}
 // Validate authored attributes before native build-settings processing performs
 // geometric calculations. No asset write or live-world transaction has begun.
 FStaticMeshConstAttributes Attributes(*Description);auto Positions=Attributes.GetVertexPositions();
 auto Normals=Attributes.GetVertexInstanceNormals();auto Tangents=Attributes.GetVertexInstanceTangents();
 auto Signs=Attributes.GetVertexInstanceBinormalSigns();auto Colors=Attributes.GetVertexInstanceColors();auto UVs=Attributes.GetVertexInstanceUVs();
 if(!Positions.IsValid()||!Normals.IsValid()||!Tangents.IsValid()||!Signs.IsValid()||!UVs.IsValid()||UVs.GetNumChannels()>8){Error=TEXT("Source requires standard position/normal/tangent/UV attributes and at most8 UV layers");return false;}
 for(FVertexID VID:Description->Vertices().GetElementIDs())
 {
  const FVector3d Position=FVector3d(Positions[VID])*FVector3d(Settings.BuildScale3D);
  if(Positions[VID].ContainsNaN()||Position.ContainsNaN()||Position.GetAbsMax()>1e8||Transform.TransformPosition(Position).ContainsNaN()){Error=TEXT("Source positions must be finite and build-scaled coordinates within+/-100000000cm");return false;}
 }
 for(FVertexInstanceID ID:Description->VertexInstances().GetElementIDs())
 {
  if(Normals[ID].ContainsNaN()||!FMath::IsFinite(Normals[ID].SizeSquared())||Tangents[ID].ContainsNaN()||!FMath::IsFinite(Tangents[ID].SizeSquared())||!FMath::IsFinite(Signs[ID])||(Colors.IsValid()&&Colors[ID].ContainsNaN())){Error=TEXT("Source normal, tangent or color attribute is non-finite");return false;}
  if(UVs.IsValid())for(int32 Channel=0;Channel<UVs.GetNumChannels();++Channel)if(UVs.Get(ID,Channel).ContainsNaN()){Error=TEXT("Source UV attribute is non-finite");return false;}
 }
 // Native section remapping clamps corrupt slot IDs. Refuse those before it
 // can silently substitute another material; HiRes requires an exact slot name.
 int32 SectionIndex=0;auto SlotNames=Attributes.GetPolygonGroupMaterialSlotNames();
 for(FPolygonGroupID Group:Description->PolygonGroups().GetElementIDs())
 {
  int32 MaterialIndex=SectionIndex;
  if(HiRes)
  {
   if(!SlotNames.IsValid()){Error=TEXT("HiRes polygon group material names are unavailable");return false;}
   int32 MatchCount=0;for(int32 I=0;I<Asset->GetStaticMaterials().Num();++I)if(Asset->GetStaticMaterials()[I].MaterialSlotName==SlotNames[Group]){MaterialIndex=I;++MatchCount;}
   if(MatchCount!=1){Error=TEXT("HiRes source material names must match exactly one asset slot");return false;}
  }
  else if(Asset->GetSectionInfoMap().IsValidSection(LOD,SectionIndex))MaterialIndex=Asset->GetSectionInfoMap().Get(LOD,SectionIndex).MaterialIndex;
  if(MaterialIndex<0||MaterialIndex>=FMath::Max(1,Asset->GetStaticMaterials().Num())){Error=TEXT("Source section material index is invalid; native fallback refused");return false;}
  ++SectionIndex;
 }
 FSourceSection Staged;Staged.WorldTransform=Transform;
 UE::Conversion::FStaticMeshConversionOptions Options;
 Options.bApplyBuildSettings=true;Options.bRequestTangents=true;Options.bUseBuildScale=true;Options.bUseSectionMaterialIndices=false;
 FText NativeError;
 if(!UE::Conversion::StaticMeshToDynamicMesh(Asset,Staged.Mesh,NativeError,Options,HiRes?UE::Conversion::EMeshLODType::HiResSourceModel:UE::Conversion::EMeshLODType::SourceModel,LOD,false)){Error=NativeError.ToString();return false;}
 if(Staged.Mesh.VertexCount()==0||Staged.Mesh.VertexCount()>65536||Staged.Mesh.TriangleCount()==0||Staged.Mesh.TriangleCount()>131072){Error=TEXT("Converted geometry exceeds65536 vertices/131072 triangles or is empty");return false;}
 for(int VID:Staged.Mesh.VertexIndicesItr())if(Staged.Mesh.GetVertex(VID).ContainsNaN()){Error=TEXT("Converted source has non-finite positions");return false;}
 for(const FStaticMaterial& M:Asset->GetStaticMaterials())Staged.Materials.Add(M.MaterialInterface);
 // A mesh with no assigned slots still needs slot0 to preserve native default material semantics.
 if(Staged.Materials.IsEmpty())Staged.Materials.Add(nullptr);
 if(Staged.Mesh.HasAttributes()&&Staged.Mesh.Attributes()->HasMaterialID())
  for(int TID:Staged.Mesh.TriangleIndicesItr())if(!Staged.Materials.IsValidIndex(Staged.Mesh.Attributes()->GetMaterialID()->GetValue(TID))){Error=TEXT("Converted triangle references an unavailable material slot");return false;}
 Out=MoveTemp(Staged);return true;
}
bool StageComponent(USceneComponent* Component,int32 LOD,bool HiRes,NSAIMeshTerrainImport::FSourceSection& Out,FString& Error)
{
 using namespace NSAIMeshTerrainImport;
 UWorld* W=IsInGameThread()&&GEditor&&!GEditor->PlayWorld?GEditor->GetEditorWorldContext().World():nullptr;
 if(!W||!IsValid(Component)||Component->GetWorld()!=W||!IsValid(Component->GetOwner())||Component->GetOwner()->IsActorBeingDestroyed()||!Component->IsRegistered())
 {Error=TEXT("Expected exact registered component in current editor world outside PIE");return false;}
 if(Component->IsA<UInstancedStaticMeshComponent>()||Component->IsA<USplineMeshComponent>())
 {Error=TEXT("Instanced and spline-deformed components are unsupported; use a plain static or dynamic mesh component");return false;}
 const FTransform Transform=Component->GetComponentTransform();const FVector Scale=Transform.GetScale3D();
 if(Transform.ContainsNaN()||!Transform.GetRotation().IsNormalized()||Scale.X<.0001||Scale.X>10000||!Scale.Equals(FVector(Scale.X),1e-8))
 {Error=TEXT("Component requires finite positive uniform scale0.0001..10000");return false;}
 FSourceSection Staged;UMeshComponent* Materials=nullptr;
 if(auto* Static=Cast<UStaticMeshComponent>(Component))
 {
  if(!StageStaticMesh(Static->GetStaticMesh(),LOD,HiRes,Transform,Staged,Error))return false;
  Materials=Static;
 }
 else if(auto* Dynamic=Cast<UDynamicMeshComponent>(Component))
 {
  if(LOD!=0||HiRes){Error=TEXT("Dynamic mesh components have no authored LOD/HiRes selection");return false;}
  bool Valid=false;
  Dynamic->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& Mesh)
  {
   if(Mesh.VertexCount()==0||Mesh.VertexCount()>65536||Mesh.TriangleCount()==0||Mesh.TriangleCount()>131072||Mesh.MaxVertexID()>65536||Mesh.MaxTriangleID()>131072||Mesh.MaxEdgeID()>393216)return;
   if(Mesh.HasAttributes())
   {
    const auto* Attributes=Mesh.Attributes();
    // UE 5.8 stores internal triangle labels separately. AppendTriangles does not
    // preserve them, and this authored representation does not expose them.
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    const bool HasInternalTriangleLabels=!Attributes->GetTriangleLabelAttributes().IsEmpty();
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    if(HasInternalTriangleLabels)return;
    // Morph targets have their own map; NumAttachedAttributes does not include them.
    if(Attributes->NumUVLayers()>8||Attributes->NumNormalLayers()>3||Attributes->NumWeightLayers()>128||Attributes->NumPolygroupLayers()>128||Attributes->NumSculptLayers()>0||Attributes->NumAttachedAttributes()>0||!Attributes->GetSkinWeightsAttributes().IsEmpty()||!Attributes->GetMorphTargetAttributes().IsEmpty()||Attributes->GetNumBones()>0)return;
    for(int32 I=0;I<Attributes->NumUVLayers();++I)if(Attributes->GetUVLayer(I)->MaxElementID()>393216)return;
    for(int32 I=0;I<Attributes->NumNormalLayers();++I)if(Attributes->GetNormalLayer(I)->MaxElementID()>393216)return;
    if(Attributes->PrimaryColors()&&Attributes->PrimaryColors()->MaxElementID()>393216)return;
   }
   if(!Mesh.CheckValidity(UE::Geometry::FDynamicMesh3::FValidityOptions(),UE::Geometry::EValidityCheckFailMode::ReturnOnly))return;
   Staged.Mesh=Mesh;Valid=true;
  });
  if(!Valid){Error=TEXT("Dynamic mesh is empty, invalid, has unsupported attributes or exceeds bounded geometry/index limits");return false;}
  Staged.WorldTransform=Transform;Materials=Dynamic;
 }
 else {Error=TEXT("Only StaticMeshComponent and DynamicMeshComponent authored geometry is supported");return false;}
 const int32 MaterialCount=FMath::Max(Staged.Materials.Num(),Materials->GetNumMaterials());
 if(MaterialCount>64){Error=TEXT("At most64 component material slots are supported");return false;}
 Staged.Materials.SetNum(FMath::Max(1,MaterialCount));for(int32 I=0;I<Staged.Materials.Num();++I)Staged.Materials[I]=Materials->GetMaterial(I);
 for(int VID:Staged.Mesh.VertexIndicesItr())
 {
  const auto& Mesh=Staged.Mesh;
  if((Mesh.HasVertexNormals()&&Mesh.GetVertexNormal(VID).ContainsNaN())||
     (Mesh.HasVertexColors()&&Mesh.GetVertexColor(VID).ContainsNaN())||
     (Mesh.HasVertexUVs()&&Mesh.GetVertexUV(VID).ContainsNaN()))
  {Error=TEXT("Component has nonfinite vertex normal/color/UV data");return false;}
  const FVector P=Transform.TransformPosition(Staged.Mesh.GetVertex(VID));
  if(P.ContainsNaN()||P.GetAbsMax()>1e8){Error=TEXT("Component geometry must be finite within+/-100000000 worldcm");return false;}
 }
 if(Staged.Mesh.HasAttributes())
 {
  const auto* A=Staged.Mesh.Attributes();
  if(A->NumUVLayers()>8||A->NumNormalLayers()>3||A->NumWeightLayers()>128||A->NumSculptLayers()>0){Error=TEXT("Unsupported dynamic attribute counts or sculpt layers; flatten sculpt layers explicitly before copying");return false;}
  auto FiniteOverlay=[](const auto* Overlay,int32 Dimensions)
  {
   if(!Overlay)return true;
   if(Overlay->MaxElementID()>1048576)return false;
   for(int EID:Overlay->ElementIndicesItr()){auto V=Overlay->GetElement(EID);for(int32 K=0;K<Dimensions;++K)if(!FMath::IsFinite(V[K]))return false;}return true;
  };
  for(int32 I=0;I<A->NumUVLayers();++I)if(!FiniteOverlay(A->GetUVLayer(I),2)){Error=TEXT("Nonfinite or oversized UV overlay");return false;}
  for(int32 I=0;I<A->NumNormalLayers();++I)if(!FiniteOverlay(A->GetNormalLayer(I),3)){Error=TEXT("Nonfinite or oversized normal/tangent overlay");return false;}
  if(!FiniteOverlay(A->PrimaryColors(),4)){Error=TEXT("Nonfinite or oversized color overlay");return false;}
  for(int32 I=0;I<A->NumWeightLayers();++I)for(int VID:Staged.Mesh.VertexIndicesItr()){float V=0;A->GetWeightLayer(I)->GetValue(VID,&V);if(!FMath::IsFinite(V)){Error=TEXT("Nonfinite weight attribute");return false;}}
  if(A->HasMaterialID())for(int TID:Staged.Mesh.TriangleIndicesItr())if(!Staged.Materials.IsValidIndex(A->GetMaterialID()->GetValue(TID))){Error=TEXT("Component triangle references unavailable material slot");return false;}
 }
 Out=MoveTemp(Staged);return true;
}
const TArray<FLuaFunctionDoc>& GetLuaDocs()
{
 static const TArray<FLuaFunctionDoc> Docs{
  {TEXT("inspect_mesh_terrain_component(component_path,{lod=0,hires=false}?)"),TEXT("Copy-inspect exact registered editor StaticMeshComponent or DynamicMeshComponent authored geometry with world transform and effective material slots. Static authored LOD only; dynamic current UDynamicMesh. Rejects ISM/HISM/spline meshes, sculpt layers, custom attached attributes, skinning/bones, malformed/oversized meshes. No render/WPO/Nanite/instance-color/postprocessor or collision extraction."),TEXT("inspection table or nil")},
  {TEXT("import_mesh_terrain_component(component_path,{definition?|terrain_path?,seam_policy?,label?,lod?,hires?})"),TEXT("Copy one loaded component into one terrain source, preserving input and component world transform. Exactly one definition or terrain_path; append requires seam_policy='independent'. Positive uniform scale only. Effective material slots and mesh attributes retained; definition controls compiled material. No transform overrides, input deletion, save or build. Dynamic mesh has no LOD/HiRes. Same geometry budgets as static copy; sparse vertex/triangle/edge index limits65536/131072/393216."),TEXT("inspection plus terrain_path/source_ids/saved=false or nil")},
  {TEXT("inspect_mesh_terrain_static_mesh(asset_path,{lod=0,hires=false}?)"),TEXT("Read-only detached conversion of an authored static-mesh source LOD. Missing/generated-only/render LODs are refused without fallback; hires explicitly selects existing high-resolution source with lod0. Native build scale and normal/tangent build settings apply. Reports counts, bounds, UV layers, colors/tangents and material paths. Limits:65536 source vertex instances and converted vertices,131072 triangles,64 material slots. Source colors use native linear-to-sRGB conversion."),TEXT("inspection table or nil")},
  {TEXT("import_mesh_terrain_static_mesh(asset_path,options)"),TEXT("Copy one static mesh into one unsaved authored terrain base section; input stays intact. options: definition OR terrain_path (append requires seam_policy='independent'),lod integer0..64(default0),hires boolean(defaultfalse),label1..128chars,location={x,y,z} worldcm each+/-100000000,rotation={pitch,yaw,roll} degrees each+/-360,scale positive uniform0.0001..10000(default1). Native source material slots/triangle IDs and UV/normal/tangent/color overlays retained; terrain definition independently controls compiled output material. No welding, replacement, source deletion, render/Nanite extraction, collision transfer, build or save. Explicit source LOD and bounded geometry limits match inspection."),TEXT("inspection fields plus terrain_path,source_ids,source_count,saved=false; nil on failure")}
 };return Docs;
}
void BindLua(sol::state& L,FLuaSessionData& Session)
{
 using namespace NSAIMeshTerrainImport;
 using namespace UE::MeshPartition;
 auto ComponentOperation=[&L,&Session](std::string Path,sol::table O,bool Import)->sol::object
 {
  FString Error;int32 LOD=0;bool HiRes=false;
  TSet<FString> Allowed{TEXT("lod"),TEXT("hires")};if(Import)for(const TCHAR* K:{TEXT("definition"),TEXT("terrain_path"),TEXT("seam_policy"),TEXT("label")})Allowed.Add(K);
  if(!Keys(O,Allowed,Error)||!LODOptions(O,LOD,HiRes,Error))return Fail(L,Session,Error);
  const FString ExactPath=UTF8_TO_TCHAR(Path.c_str());
  if(!ExactPath.StartsWith(TEXT("/")))return Fail(L,Session,TEXT("Component identity must be an exact absolute object path"));
  auto* C=FindObject<USceneComponent>(nullptr,*ExactPath);FSourceSection Source;
  if(!C||C->GetPathName()!=ExactPath)return Fail(L,Session,TEXT("Component exact path is not loaded"));
  if(!StageComponent(C,LOD,HiRes,Source,Error))return Fail(L,Session,Error);
  auto* Static=Cast<UStaticMeshComponent>(C);sol::table R=Info(L,Static?Static->GetStaticMesh():nullptr,Source,LOD,HiRes);
  R["component_path"]=Path;R["representation"]="authored_component_mesh";
  if(!Import)return sol::make_object(L,R);
  for(const char* K:{"definition","terrain_path","seam_policy","label"}){sol::object V=O[K];if(V.valid()&&V!=sol::lua_nil&&!V.is<std::string>())return Fail(L,Session,TEXT("Destination options must be strings"));}
  const FString TP=UTF8_TO_TCHAR(O.get_or("terrain_path",std::string()).c_str()),DP=UTF8_TO_TCHAR(O.get_or("definition",std::string()).c_str()),Label=UTF8_TO_TCHAR(O.get_or("label",std::string("Component Terrain")).c_str());
  if(TP.IsEmpty()==DP.IsEmpty()||Label.IsEmpty()||Label.Len()>128)return Fail(L,Session,TEXT("Specify exactly one definition or terrain_path and valid label"));
  AMeshPartition* Existing=nullptr;UMeshPartitionDefinition* Definition=nullptr;
  if(!TP.IsEmpty()){Existing=FindObject<AMeshPartition>(nullptr,*TP);if(!IsValid(Existing)||Existing->GetWorld()!=C->GetWorld()||Existing->IsActorBeingDestroyed()||O.get_or("seam_policy",std::string())!="independent")return Fail(L,Session,TEXT("Append requires loaded terrain and independent seam policy"));}
  else{Definition=LoadObject<UMeshPartitionDefinition>(nullptr,*DP);if(!Definition)return Fail(L,Session,TEXT("Definition unavailable"));}
  TArray<FSourceSection> Sections;Sections.Add(MoveTemp(Source));AMeshPartition* Terrain=nullptr;TArray<FString> Ids;
  if(!CommitSources(Existing,Definition,MoveTemp(Sections),Label,Session,Terrain,Ids,Error))return Fail(L,Session,Error);
  sol::table Sources=L.create_table();for(int32 I=0;I<Ids.Num();++I)Sources[I+1]=Text(Ids[I]);R["source_ids"]=Sources;R["source_count"]=Ids.Num();R["terrain_path"]=Text(Terrain->GetPathName());R["saved"]=false;return sol::make_object(L,R);
 };
 L.set_function("inspect_mesh_terrain_component",[ComponentOperation,&L](std::string P,sol::optional<sol::table> O){return ComponentOperation(P,O?*O:L.create_table(),false);});
 L.set_function("import_mesh_terrain_component",[ComponentOperation](std::string P,sol::table O){return ComponentOperation(P,O,true);});

 L.set_function("inspect_mesh_terrain_static_mesh",[&L,&Session](std::string Path,sol::optional<sol::table> Options)->sol::object{
  sol::table O=Options?*Options:L.create_table();FString Error;int32 LOD=0;bool HiRes=false;
  if(!Keys(O,{TEXT("lod"),TEXT("hires")},Error)||!LODOptions(O,LOD,HiRes,Error))return Fail(L,Session,Error);
  UStaticMesh* A=LoadObject<UStaticMesh>(nullptr,UTF8_TO_TCHAR(Path.c_str()));FSourceSection S;
  if(!StageStaticMesh(A,LOD,HiRes,FTransform::Identity,S,Error))return Fail(L,Session,Error);return sol::make_object(L,Info(L,A,S,LOD,HiRes));
 });
 L.set_function("import_mesh_terrain_static_mesh",[&L,&Session](std::string Path,sol::table O)->sol::object{
  FString Error;int32 LOD=0;bool HiRes=false;
  if(!Keys(O,{TEXT("lod"),TEXT("hires"),TEXT("definition"),TEXT("terrain_path"),TEXT("seam_policy"),TEXT("label"),TEXT("location"),TEXT("rotation"),TEXT("scale")},Error)||!LODOptions(O,LOD,HiRes,Error))return Fail(L,Session,Error);
  UWorld* W=GEditor&&!GEditor->PlayWorld?GEditor->GetEditorWorldContext().World():nullptr;
  if(!W||!W->GetWorldPartition())return Fail(L,Session,TEXT("Import requires an active World Partition editor world"));
  for(const char* K:{"definition","terrain_path","seam_policy","label"}){sol::object V=O[K];if(V.valid()&&V!=sol::lua_nil&&!V.is<std::string>())return Fail(L,Session,TEXT("Expected string option: ")+FString(UTF8_TO_TCHAR(K)));}
  FString TerrainPath=UTF8_TO_TCHAR(O.get_or("terrain_path",std::string()).c_str()),DefinitionPath=UTF8_TO_TCHAR(O.get_or("definition",std::string()).c_str()),Label=UTF8_TO_TCHAR(O.get_or("label",std::string("Static Mesh Terrain")).c_str());
  if(TerrainPath.IsEmpty()==DefinitionPath.IsEmpty()||Label.IsEmpty()||Label.Len()>128)return Fail(L,Session,TEXT("Specify exactly one definition or terrain_path and label1..128chars"));
  AMeshPartition* Existing=nullptr;UMeshPartitionDefinition* Definition=nullptr;
  if(!TerrainPath.IsEmpty()){Existing=FindObject<AMeshPartition>(nullptr,*TerrainPath);if(!IsValid(Existing)||Existing->GetWorld()!=W||Existing->IsActorBeingDestroyed()||O.get_or("seam_policy",std::string())!="independent")return Fail(L,Session,TEXT("Append requires loaded terrain and seam_policy='independent'"));}
  else{Definition=LoadObject<UMeshPartitionDefinition>(nullptr,*DefinitionPath);if(!Definition)return Fail(L,Session,TEXT("Mesh Terrain definition not found"));}
  FVector Location=FVector::ZeroVector;FRotator Rotation=FRotator::ZeroRotator;double Scale;
  if(!Number(O,"scale",1,.0001,10000,Scale,Error))return Fail(L,Session,Error);
  sol::object V=O["location"];
  if(V.valid()&&V!=sol::lua_nil){if(!V.is<sol::table>())return Fail(L,Session,TEXT("location must be x/y/z table"));auto T=V.as<sol::table>();if(!Keys(T,{TEXT("x"),TEXT("y"),TEXT("z")},Error)||!Number(T,"x",0,-1e8,1e8,Location.X,Error)||!Number(T,"y",0,-1e8,1e8,Location.Y,Error)||!Number(T,"z",0,-1e8,1e8,Location.Z,Error))return Fail(L,Session,Error);}
  V=O["rotation"];
  if(V.valid()&&V!=sol::lua_nil){if(!V.is<sol::table>())return Fail(L,Session,TEXT("rotation must be pitch/yaw/roll table"));auto T=V.as<sol::table>();if(!Keys(T,{TEXT("pitch"),TEXT("yaw"),TEXT("roll")},Error)||!Number(T,"pitch",0,-360,360,Rotation.Pitch,Error)||!Number(T,"yaw",0,-360,360,Rotation.Yaw,Error)||!Number(T,"roll",0,-360,360,Rotation.Roll,Error))return Fail(L,Session,Error);}
  UStaticMesh* A=LoadObject<UStaticMesh>(nullptr,UTF8_TO_TCHAR(Path.c_str()));FSourceSection S;
  if(!StageStaticMesh(A,LOD,HiRes,FTransform(Rotation,Location,FVector(Scale)),S,Error))return Fail(L,Session,Error);
  sol::table R=Info(L,A,S,LOD,HiRes);TArray<FSourceSection> Sections;Sections.Add(MoveTemp(S));AMeshPartition* Terrain;TArray<FString> Ids;
  if(!CommitSources(Existing,Definition,MoveTemp(Sections),Label,Session,Terrain,Ids,Error))return Fail(L,Session,Error);
  sol::table SourceIds=L.create_table();for(int32 I=0;I<Ids.Num();++I)SourceIds[I+1]=Text(Ids[I]);R["source_ids"]=SourceIds;R["source_count"]=Ids.Num();R["terrain_path"]=Text(Terrain->GetPathName());R["saved"]=false;return sol::make_object(L,R);
 });
}
}
#endif
