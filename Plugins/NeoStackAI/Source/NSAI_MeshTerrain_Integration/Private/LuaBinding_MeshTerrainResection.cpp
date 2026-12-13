#include "MeshTerrainTopologyBinding.h"
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "Modifiers/MeshPartitionMeshProvider.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NSAIMeshTerrainTopology
{
namespace
{
bool ReadGridVector(sol::object Object,bool Integer,FVector& Out,FString& Error)
{
 if(!Object.is<sol::table>()){Error=TEXT("Expected complete {x,y,z} table");return false;}
 sol::table Table=Object.as<sol::table>();
 for(auto Pair:Table)
 {
  if(!Pair.first.is<std::string>()){Error=TEXT("Vector keys must be x,y,z");return false;}
  const std::string Key=Pair.first.as<std::string>();
  if(Key!="x"&&Key!="y"&&Key!="z"){Error=TEXT("Unknown vector key");return false;}
 }
 const char* Keys[]={"x","y","z"};
 for(int32 Axis=0;Axis<3;++Axis)
 {
  sol::object Value=Table[Keys[Axis]];
  if(!Value.is<double>()){Error=TEXT("All x,y,z values must be numeric");return false;}
  const double Number=Value.as<double>();
  if(!FMath::IsFinite(Number)||FMath::Abs(Number)>1e8
   ||(Integer&&(Number<1||Number>64||Number!=FMath::FloorToDouble(Number))))
  {Error=Integer?TEXT("Cell counts must be integers1..64"):TEXT("World bounds must be finite within +/-100000000cm");return false;}
  Out[Axis]=Number;
 }
 return true;
}
}

void BindResectionSource(sol::state& Lua,FLuaSessionData& Session,sol::table& Handle,const FString& Path)
{
 Handle.set_function("resection",[&Lua,&Session,Path](sol::object,sol::table Options)->sol::object
 {
  auto Fail=[&](const FString& Error){Session.Log(TEXT("[FAIL] mesh_terrain_source resection -> ")+Error);return sol::make_object(Lua,sol::lua_nil);};
  for(auto Pair:Options)
   if(!Pair.first.is<std::string>()||(Pair.first.as<std::string>()!="cells"&&Pair.first.as<std::string>()!="bounds"))
    return Fail(TEXT("Resection accepts only cells and bounds"));
  FVector Cells,Min,Max;FString Error;
  if(!ReadGridVector(Options["cells"],true,Cells,Error))return Fail(Error);
  sol::object BoundsObject=Options["bounds"];
  if(!BoundsObject.is<sol::table>())return Fail(TEXT("bounds requires min and max world-coordinate tables"));
  sol::table Bounds=BoundsObject.as<sol::table>();
  for(auto Pair:Bounds)
   if(!Pair.first.is<std::string>()||(Pair.first.as<std::string>()!="min"&&Pair.first.as<std::string>()!="max"))
    return Fail(TEXT("bounds accepts only min and max"));
  if(!ReadGridVector(Bounds["min"],false,Min,Error)||!ReadGridVector(Bounds["max"],false,Max,Error))return Fail(Error);
  auto* Source=Path.StartsWith(TEXT("/"))?FindObject<UE::MeshPartition::UMeshProviderModifier>(nullptr,*Path):nullptr;
  if(!IsValid(Source)||Source->GetPathName()!=Path)return Fail(TEXT("Expected exact loaded native base provider path"));
  FResectionResult Result;
  if(!ResectionSource(Source,FIntVector(int32(Cells.X),int32(Cells.Y),int32(Cells.Z)),FBox(Min,Max),Session,Result,Error))return Fail(Error);
  sol::table Out=Lua.create_table(),Sections=Lua.create_table();int32 Index=1;
  for(const FResectionSection& Section:Result.Sections)
  {
   sol::table Row=Lua.create_table(),Cell=Lua.create_table(),Map=Lua.create_table();
   Cell["x"]=Section.Cell.X;Cell["y"]=Section.Cell.Y;Cell["z"]=Section.Cell.Z;
   Row["cell"]=Cell;Row["source_id"]=TCHAR_TO_UTF8(*Section.SourceId);
   TArray<int32> IDs;Section.TriangleMap.GetKeys(IDs);IDs.Sort();int32 MapIndex=1;
   for(int32 ID:IDs){sol::table Entry=Lua.create_table();Entry["old_id"]=ID;Entry["new_id"]=Section.TriangleMap[ID];Map[MapIndex++]=Entry;}
   Row["triangle_map"]=Map;Sections[Index++]=Row;
  }
  Out["retained_source_id"]=TCHAR_TO_UTF8(*Result.RetainedSourceId);
  Out["changed"]=Result.Changed;Out["saved"]=false;Out["sections"]=Sections;
  return sol::make_object(Lua,Out);
 });
}
}
#endif
