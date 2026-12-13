#include "MeshTerrainImportBinding.h"
#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "Lua/LuaPathSandbox.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionRectangleGenerator.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Components/DynamicMeshComponent.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
namespace NSAIMeshTerrainImport
{
namespace
{
constexpr int64 MaxVertices=65536,MaxTriangles=131072,MaxBytes=8*1024*1024;
std::string Text(const FString& Value){return TCHAR_TO_UTF8(*Value);}
UWorld* World(){return IsInGameThread()&&GEditor&&!GEditor->PlayWorld?GEditor->GetEditorWorldContext().World():nullptr;}
sol::object Fail(sol::state& L,FLuaSessionData& S,const FString& E){S.Log(TEXT("[FAIL] mesh_terrain_import -> ")+E);return sol::make_object(L,sol::lua_nil);}
bool Read(const FString& Input,FHeightmap& Image,FString& Error)
{
 const FString Path=NeoLuaPath::NormalizePath(Input);
 if(!NeoLuaPath::IsPathAllowed(Path)){Error=TEXT("Heightmap path is outside allowed host read paths");return false;}
 TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path));
 const int64 Size=Reader?Reader->TotalSize():-1;
 if(Size<33||Size>MaxBytes){Error=TEXT("PNG file must exist and contain 33 bytes..8 MiB");return false;}
 TArray64<uint8> Bytes;
 Bytes.SetNumUninitialized(Size);Reader->Serialize(Bytes.GetData(),Size);
 if(Reader->IsError()){Error=TEXT("Could not read complete heightmap PNG");return false;}
 return DecodePNG(Bytes,Image,Error);
}
bool Keys(const sol::table& O,const TSet<FString>& Allowed,FString& E)
{
 for(const auto& P:O)if(!P.first.is<std::string>()||!Allowed.Contains(UTF8_TO_TCHAR(P.first.as<std::string>().c_str()))){E=TEXT("Unknown heightmap option");return false;}
 return true;
}
bool Number(const sol::table& O,const char* Key,double Default,double Min,double Max,double& Out,FString& E)
{
 sol::object V=O[Key];Out=Default;
 if(V.valid()&&V!=sol::lua_nil){if(!V.is<double>()){E=TEXT("Expected numeric option: ")+FString(UTF8_TO_TCHAR(Key));return false;}Out=V.as<double>();}
 if(!FMath::IsFinite(Out)||Out<Min||Out>Max){E=TEXT("Out of range option: ")+FString(UTF8_TO_TCHAR(Key));return false;}return true;
}
sol::table Info(sol::state& L,const FHeightmap& I,int32 SX,int32 SY)
{
 sol::table R=L.create_table();R["width"]=I.Width;R["height"]=I.Height;R["bit_depth"]=I.BitDepth;
 R["sample_count"]=I.Samples.Num();R["section_count"]=SX*SY;
 R["vertex_count"]=int64(I.Width-1+SX)*(I.Height-1+SY);R["triangle_count"]=int64(I.Width-1)*(I.Height-1)*2;
 uint16 Min=65535,Max=0;for(uint16 V:I.Samples){Min=FMath::Min(Min,V);Max=FMath::Max(Max,V);}
 R["minimum"]=Min;R["maximum"]=Max;R["normalized_minimum"]=double(Min)/65535;R["normalized_maximum"]=double(Max)/65535;
 R["height_encoding"]="unsigned sample / 65535";R["row_direction"]="PNG first row is world -Y; flip_y reverses";return R;
}
bool SectionCounts(const sol::table& O,const FHeightmap& I,int32& SX,int32& SY,FString& Error)
{
 double X,Y;if(!Number(O,"sections_x",1,1,FMath::Min(64,I.Width-1),X,Error)||!Number(O,"sections_y",1,1,FMath::Min(64,I.Height-1),Y,Error))return false;
 if(X!=FMath::FloorToDouble(X)||Y!=FMath::FloorToDouble(Y)){Error=TEXT("Section counts must be integers");return false;}SX=X;SY=Y;
 if(int64(SX)*SY>64||int64(I.Width-1+SX)*(I.Height-1+SY)>MaxVertices||int64(I.Width-1)*(I.Height-1)*2>MaxTriangles){Error=TEXT("Import exceeds aggregate 64 sections/65536 vertices/131072 triangles (including shared boundary copies)");return false;}return true;
}
}
bool DecodePNG(const TArray64<uint8>& Bytes,FHeightmap& Out,FString& Error)
{
 static const uint8 Signature[]={137,80,78,71,13,10,26,10};
 if(Bytes.Num()<33||Bytes.Num()>MaxBytes||FMemory::Memcmp(Bytes.GetData(),Signature,8)!=0||FMemory::Memcmp(Bytes.GetData()+12,"IHDR",4)!=0){Error=TEXT("Expected a bounded valid PNG file");return false;}
 auto Big32=[&](int32 Offset)->uint32{return(uint32(Bytes[Offset])<<24)|(uint32(Bytes[Offset+1])<<16)|(uint32(Bytes[Offset+2])<<8)|Bytes[Offset+3];};
 const uint32 Width=Big32(16),Height=Big32(20);const int32 Depth=Bytes[24];
 if(Big32(8)!=13||Width<2||Height<2||Width>MaxVertices||Height>MaxVertices||uint64(Width)*Height>MaxVertices||Bytes[25]!=0||(Depth!=8&&Depth!=16)||Bytes[26]!=0||Bytes[27]!=0||Bytes[28]>1)
 {Error=TEXT("PNG must be grayscale (no alpha), 8 or 16 bit, at least 2x2, at most 65536 samples; no resampling");return false;}
 IImageWrapperModule& Module=FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
 auto Wrapper=Module.CreateImageWrapper(EImageFormat::PNG);
 if(!Wrapper||!Wrapper->SetCompressed(Bytes.GetData(),Bytes.Num())||Wrapper->GetWidth()!=Width||Wrapper->GetHeight()!=Height||Wrapper->GetBitDepth()!=Depth){Error=TEXT("PNG header or payload is invalid");return false;}
 TArray64<uint8> Raw;
 if(!Wrapper->GetRaw(ERGBFormat::Gray,Depth,Raw)||Raw.Num()!=int64(Width)*Height*(Depth/8)){Error=TEXT("PNG decoded byte count mismatch or decode failure");return false;}
 FHeightmap Result;Result.Width=Width;Result.Height=Height;Result.BitDepth=Depth;Result.Samples.SetNumUninitialized(int32(Width*Height));
 // ImageWrapper provides native endian Gray16, matching UE's heightmap importer.
 if(Depth==16)FMemory::Memcpy(Result.Samples.GetData(),Raw.GetData(),Raw.Num());
 else for(int32 I=0;I<Result.Samples.Num();++I)Result.Samples[I]=uint16(Raw[I])*257;
 Out=MoveTemp(Result);return true;
}
bool StageHeightmap(const FHeightmap& Image,int32 SX,int32 SY,const FVector& Size,const FVector& Center,bool FlipY,TArray<FSourceSection>& Out,FString& Error)
{
 using namespace UE::MeshPartition;
 using namespace UE::Geometry;
 const int32 QX=Image.Width-1,QY=Image.Height-1;
 if(QX<1||QY<1||Image.Samples.Num()!=int64(Image.Width)*Image.Height||SX<1||SY<1||SX>QX||SY>QY||int64(SX)*SY>64||int64(QX+SX)*(QY+SY)>MaxVertices||int64(QX)*QY*2>MaxTriangles||Size.ContainsNaN()||Center.ContainsNaN()||Size.X<=0||Size.Y<=0||Size.Z<0)
 {Error=TEXT("Invalid staged heightmap dimensions, sections, size, or aggregate budget");return false;}
 TArray<FSourceSection> Staged;Staged.Reserve(SX*SY);
 TFunction<double(FVector2f)> Height=[&](FVector2f UV){const int32 X=FMath::Clamp(FMath::RoundToInt(UV.X*QX),0,QX);int32 Y=FMath::Clamp(FMath::RoundToInt(UV.Y*QY),0,QY);if(FlipY)Y=QY-Y;return double(Image.Samples[Y*Image.Width+X])/65535.;};
 for(int32 Y=0;Y<SY;++Y)for(int32 X=0;X<SX;++X)
 {
  // Even integer partition of quads, always positive. Native ceiling partition
  // can leave zero-resolution tail sections and must not receive these counts.
  const int32 X0=QX*X/SX,X1=QX*(X+1)/SX,Y0=QY*Y/SY,Y1=QY*(Y+1)/SY;
  FRectangleGeneratorUtils::FSectionInfo S;S.IndexXY=FInt32Point(X,Y);S.Resolution=FInt32Point(X1-X0,Y1-Y0);S.MinUV=FVector2d(double(X0)/QX,double(Y0)/QY);S.MaxUV=FVector2d(double(X1)/QX,double(Y1)/QY);
  auto& Section=Staged.AddDefaulted_GetRef();FRectangleGeneratorUtils::GenerateSectionMesh(Section.Mesh,S,Size,Height);
  const FVector2d Mid=(S.MinUV+S.MaxUV)*.5;
  Section.WorldTransform=FTransform(Center+FVector((Mid.X-.5)*Size.X,(Mid.Y-.5)*Size.Y,0));
  FMeshNormals::QuickRecomputeOverlayNormals(Section.Mesh);
 }
 Out=MoveTemp(Staged);return true;
}
#if WITH_DEV_AUTOMATION_TESTS
static int32 FailureAfterSources=-1;
static bool FailRollbackDeletion=false;
void SetRollbackDeletionFailure(bool Enabled){FailRollbackDeletion=Enabled;}
void SetCommitFailureAfterSources(int32 Count){FailureAfterSources=Count;}
#endif
bool CommitSources(UE::MeshPartition::AMeshPartition* Existing,UE::MeshPartition::UMeshPartitionDefinition* Definition,TArray<FSourceSection>&& Sections,const FString& Label,FLuaSessionData& Session,UE::MeshPartition::AMeshPartition*& OutTerrain,TArray<FString>& OutIds,FString& Error,int32 VertexBudget)
{
 using namespace UE::MeshPartition;
 OutTerrain=nullptr;OutIds.Reset();UWorld* W=World();
 if(!W||!GEditor->Trans||GIsTransacting||!W->GetWorldPartition()||Sections.IsEmpty()||Sections.Num()>64||(!Existing&&!Definition)){Error=TEXT("Source creation requires an active WP editor, definition, and 1..64 sections");return false;}
 if(Existing&&(!IsValid(Existing)||Existing->GetWorld()!=W||Existing->IsActorBeingDestroyed()||!Cast<UMeshPartitionEditorComponent>(Existing->GetMeshPartitionComponent()))){Error=TEXT("Existing terrain must be loaded and initialized in this editor world");return false;}
 int64 Vertices=0,Triangles=0;
 for(const auto& S:Sections)
 {
  Vertices+=S.Mesh.VertexCount();Triangles+=S.Mesh.TriangleCount();
  if(S.Mesh.VertexCount()==0||S.Mesh.TriangleCount()==0||S.WorldTransform.ContainsNaN()){Error=TEXT("Empty or invalid staged source mesh");return false;}
  for(int VID:S.Mesh.VertexIndicesItr())if(S.Mesh.GetVertex(VID).ContainsNaN()){Error=TEXT("Non-finite staged source vertex");return false;}
  if(S.Materials.Num()>64){Error=TEXT("Source material slot limit is64");return false;}
  if(!S.Materials.IsEmpty()&&S.Mesh.HasAttributes()&&S.Mesh.Attributes()->HasMaterialID())
   for(int TID:S.Mesh.TriangleIndicesItr())if(!S.Materials.IsValidIndex(S.Mesh.Attributes()->GetMaterialID()->GetValue(TID))){Error=TEXT("Source triangle material index is outside staged material slots");return false;}
 }
 if(VertexBudget<1||VertexBudget>82240||Vertices>VertexBudget||Triangles>MaxTriangles){Error=TEXT("Staged source mesh exceeds aggregate budget");return false;}
 ULevel* Level=Existing?Existing->GetLevel():W->PersistentLevel.Get();
 if(!Level||!Session.EnsureAssetEditable(Level,TEXT("Import terrain sources"))||(Existing&&!Session.EnsureAssetEditable(Existing,TEXT("Import terrain sources")))){Error=TEXT("Destination level or terrain is not editable");return false;}
 TMap<UPackage*,bool> Dirty;for(UObject* O:{static_cast<UObject*>(Level),static_cast<UObject*>(Existing)})if(O){Dirty.FindOrAdd(O->GetPackage(),O->GetPackage()->IsDirty());}
 const bool OwnTransaction=!GEditor->IsTransactionActive();
 FScopedTransaction Transaction(NSLOCTEXT("NeoStack","TerrainImportSources","Import terrain sources"));Level->Modify();
 TArray<AActor*> Created;
 auto Rollback=[&]()
 {
  bool Removed=true;
  for(int32 I=Created.Num()-1;I>=0;--I)
  {
   AActor* A=Created[I];UPackage* P=A->GetPackage();
   // A surviving source must retain its parent; keep both in the transaction
   // so Undo remains available when compensation itself cannot finish.
   if(A->IsA<AMeshPartition>()&&!Removed){Error+=TEXT("; retained owning terrain ")+A->GetPathName();continue;}
   bool InjectFailure=false;
#if WITH_DEV_AUTOMATION_TESTS
   if(!A->IsA<AMeshPartition>()&&FailRollbackDeletion){InjectFailure=true;FailRollbackDeletion=false;}
#endif
   if(!InjectFailure&&W->EditorDestroyActor(A,true)){if(!Dirty.Contains(P))P->SetDirtyFlag(false);}
   else {Removed=false;Error+=TEXT("; cleanup failed, owned actor retained: ")+A->GetPathName();}
  }
  if(OwnTransaction&&Removed)Transaction.Cancel();
  if(!Removed)Error+=TEXT("; rollback incomplete; Undo transaction retained");
  if(Removed)for(const auto& Pair:Dirty)Pair.Key->SetDirtyFlag(Pair.Value);
  OutIds.Reset();return false;
 };
 AMeshPartition* Terrain=Existing;
 if(!Terrain)
 {
  FActorSpawnParameters P;P.ObjectFlags=RF_Transactional;P.bCreateActorPackage=true;P.OverrideLevel=Level;
  Terrain=W->SpawnActor<AMeshPartition>(AMeshPartition::StaticClass(),FTransform::Identity,P);
  if(!Terrain){Error=TEXT("Could not spawn terrain actor");return Rollback();}Created.Add(Terrain);Terrain->Modify();
  auto* Editor=NewObject<UMeshPartitionEditorComponent>(Terrain,TEXT("MeshTerrainEditor"),RF_Transactional);Editor->Modify();
  Terrain->AddInstanceComponent(Editor);Terrain->SetMeshPartitionComponent(Editor);Terrain->SetMeshPartitionDefinition(Definition);Terrain->SetActorLabel(Label);
 }
 else Terrain->Modify();
 auto* Editor=CastChecked<UMeshPartitionEditorComponent>(Terrain->GetMeshPartitionComponent());TArray<FBox> Bounds;
 for(auto& S:Sections)
 {
#if WITH_DEV_AUTOMATION_TESTS
  if(FailureAfterSources>=0&&OutIds.Num()==FailureAfterSources){Error=TEXT("Injected source creation failure");return Rollback();}
#endif
  FActorSpawnParameters P;P.ObjectFlags=RF_Transactional;P.bCreateActorPackage=true;P.OverrideLevel=Level;
  AActor* Actor=W->SpawnActor<AActor>(P);
  if(!Actor){Error=TEXT("Could not spawn imported source actor");return Rollback();}Created.Add(Actor);Actor->Modify();
  Actor->bIsEditorOnlyActor=true;Actor->SetIsSpatiallyLoaded(true);Actor->SetActorLabel(Label+TEXT(" Source"));
  auto* Source=NewObject<UMeshProviderModifier>(Actor,TEXT("MegaMeshMeshProvider"),RF_Transactional);Source->Modify();
  // The engine creates this named default subobject in UMeshProviderModifier's
  // constructor; SetMaterial forwards directly to it, so it needs its own record.
  auto* MeshComponent=Cast<UDynamicMeshComponent>(Source->GetDefaultSubobjectByName(TEXT("MeshComponent")));
  if(!MeshComponent){Error=TEXT("Native source mesh component was not initialized");return Rollback();}
  MeshComponent->SetFlags(RF_Transactional);MeshComponent->Modify();
  // Match exported SpawnBaseModifier lifecycle, adding Modify before every
  // authored write and an explicit destination level instead of CurrentLevel.
  Source->SetIgnoreChanged(true);Source->SetAffectedMeshPartition(Terrain);Source->SetMesh(MoveTemp(S.Mesh),true);
  for(int32 I=0;I<S.Materials.Num();++I)Source->SetMaterial(I,S.Materials[I]);
  Source->SetIsTemporarilyHiddenInEditor(Editor->ShouldHideBaseModifiers());
  Actor->SetRootComponent(Source);Actor->AddInstanceComponent(Source);Source->RegisterComponent();Source->SetWorldTransform(S.WorldTransform);Source->SetIgnoreChanged(false);
  Bounds.Append(Source->ComputeBounds());OutIds.Add(Source->GetPathName());Actor->MarkPackageDirty();
 }
 Editor->OnBoundsChanged(Bounds,EChangeType::StateChange);Terrain->MarkPackageDirty();OutTerrain=Terrain;return true;
}
const TArray<FLuaFunctionDoc>& GetLuaDocs()
{
 static const TArray<FLuaFunctionDoc> Docs{
  {TEXT("inspect_mesh_terrain_heightmap(host_png_path,{sections_x?,sections_y?}?)"),TEXT("Read grayscale PNG8/16 on the editor host through shared path sandbox. Reports dimensions, unsigned extrema and aggregate vertex/triangle/section counts. PNG first row maps to world -Y. At least2x2, at most65536 input samples and8MiB encoded; RGB/alpha/palette/other bit depths rejected; no resampling. Section counts positive integers, up to64 total; duplicate boundary vertices count toward65536, triangles<=131072."),TEXT("inspection table or nil")},
  {TEXT("import_mesh_terrain_heightmap(host_png_path,options)"),TEXT("Create unsaved loaded source sections from PNG, staged before mutation. options: definition=asset_path for a new identity-transform terrain OR terrain_path=exact loaded terrain path to append; size_x/size_y:positive world cm<=1000000 (default1000); height_range:0..1000000cm(default1000); z_offset:+/-100000000cm(default0); center={x,y}:world XY center(+/-100000000,default0); flip_y:boolean(defaultfalse); sections_x/y(default1); label:1..128chars. Z=z_offset+unsigned_sample/65535*height_range (8bit expands*257), never Landscape signed encoding. Existing terrain append requires seam_policy='independent': no welding, overlap rejection, resampling or replacement. New section shared boundary positions match; overlay normals computed per section. No modal UI, disk saves, runtime compile, channel import or streaming. Explicit save/build separately."),TEXT("terrain_path, source_ids, source_count, dimensions and geometry counts; nil on failure")}
 };return Docs;
}
void BindLua(sol::state& L,FLuaSessionData& Session)
{
 using namespace UE::MeshPartition;
 L.set_function("inspect_mesh_terrain_heightmap",[&L,&Session](std::string Path,sol::optional<sol::table> Options)->sol::object{
  sol::table O=Options?*Options:L.create_table();FString Error;
  if(!Keys(O,{TEXT("sections_x"),TEXT("sections_y")},Error))return Fail(L,Session,Error);
  FHeightmap Image;if(!Read(UTF8_TO_TCHAR(Path.c_str()),Image,Error))return Fail(L,Session,Error);
  int32 SX,SY;if(!SectionCounts(O,Image,SX,SY,Error))return Fail(L,Session,Error);return sol::make_object(L,Info(L,Image,SX,SY));
 });
 L.set_function("import_mesh_terrain_heightmap",[&L,&Session](std::string Path,sol::table O)->sol::object{
  FString Error;
  if(!Keys(O,{TEXT("definition"),TEXT("terrain_path"),TEXT("size_x"),TEXT("size_y"),TEXT("height_range"),TEXT("z_offset"),TEXT("center"),TEXT("flip_y"),TEXT("sections_x"),TEXT("sections_y"),TEXT("label"),TEXT("seam_policy")},Error))return Fail(L,Session,Error);
  if(!World()||!World()->GetWorldPartition())return Fail(L,Session,TEXT("Import requires an active World Partition editor world"));
  FHeightmap Image;if(!Read(UTF8_TO_TCHAR(Path.c_str()),Image,Error))return Fail(L,Session,Error);
  int32 SX,SY;if(!SectionCounts(O,Image,SX,SY,Error))return Fail(L,Session,Error);
  FVector Size,Center=FVector::ZeroVector;
  if(!Number(O,"size_x",1000,.01,1000000,Size.X,Error)||!Number(O,"size_y",1000,.01,1000000,Size.Y,Error)||!Number(O,"height_range",1000,0,1000000,Size.Z,Error)||!Number(O,"z_offset",0,-1e8,1e8,Center.Z,Error))return Fail(L,Session,Error);
  sol::object CenterValue=O["center"],Flip=O["flip_y"];
  if(CenterValue.valid()&&CenterValue!=sol::lua_nil){if(!CenterValue.is<sol::table>())return Fail(L,Session,TEXT("center must be an x/y table"));auto C=CenterValue.as<sol::table>();if(!Keys(C,{TEXT("x"),TEXT("y")},Error)||!Number(C,"x",0,-1e8,1e8,Center.X,Error)||!Number(C,"y",0,-1e8,1e8,Center.Y,Error))return Fail(L,Session,Error);}
  if(Flip.valid()&&Flip!=sol::lua_nil&&!Flip.is<bool>())return Fail(L,Session,TEXT("flip_y must be boolean"));
  for(const char* Key:{"definition","terrain_path","label","seam_policy"}){sol::object V=O[Key];if(V.valid()&&V!=sol::lua_nil&&!V.is<std::string>())return Fail(L,Session,TEXT("Expected string option: ")+FString(UTF8_TO_TCHAR(Key)));}
  const FString TerrainPath=UTF8_TO_TCHAR(O.get_or("terrain_path",std::string()).c_str()),DefinitionPath=UTF8_TO_TCHAR(O.get_or("definition",std::string()).c_str()),Label=UTF8_TO_TCHAR(O.get_or("label",std::string("Imported Mesh Terrain")).c_str());
  if(Label.IsEmpty()||Label.Len()>128||TerrainPath.IsEmpty()==DefinitionPath.IsEmpty())return Fail(L,Session,TEXT("Specify exactly one definition or terrain_path; label must contain1..128chars"));
  AMeshPartition* Existing=nullptr;UMeshPartitionDefinition* Definition=nullptr;
  if(!TerrainPath.IsEmpty()){Existing=FindObject<AMeshPartition>(nullptr,*TerrainPath);if(!IsValid(Existing)||Existing->GetWorld()!=World()||Existing->IsActorBeingDestroyed()||O.get_or("seam_policy",std::string())!="independent")return Fail(L,Session,TEXT("Append requires an exact loaded terrain and explicit seam_policy='independent'"));}
  else {Definition=LoadObject<UMeshPartitionDefinition>(nullptr,*DefinitionPath);if(!Definition)return Fail(L,Session,TEXT("Mesh Terrain definition not found"));}
  TArray<FSourceSection> Sections;if(!StageHeightmap(Image,SX,SY,Size,Center,O.get_or("flip_y",false),Sections,Error))return Fail(L,Session,Error);
  AMeshPartition* Terrain=nullptr;TArray<FString> Sources;
  if(!CommitSources(Existing,Definition,MoveTemp(Sections),Label,Session,Terrain,Sources,Error))return Fail(L,Session,Error);
  sol::table R=Info(L,Image,SX,SY),Ids=L.create_table();for(int32 I=0;I<Sources.Num();++I)Ids[I+1]=Text(Sources[I]);R["terrain_path"]=Text(Terrain->GetPathName());R["source_ids"]=Ids;R["source_count"]=Sources.Num();R["saved"]=false;return sol::make_object(L,R);
 });
}
}
#endif
