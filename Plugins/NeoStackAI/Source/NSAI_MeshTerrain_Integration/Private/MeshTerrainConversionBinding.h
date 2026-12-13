#pragma once
#include "Lua/LuaBindingRegistry.h"
namespace sol {class state;}
namespace NSAIMeshTerrainConversion
{
const TArray<FLuaFunctionDoc>& GetLuaDocs();
void BindLua(sol::state& Lua,FLuaSessionData& Session);
}
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "MeshTerrainImportBinding.h"
class UStaticMesh;
class USceneComponent;
namespace NSAIMeshTerrainConversion
{
bool StageComponent(USceneComponent* Component,int32 LOD,bool HiRes,
 NSAIMeshTerrainImport::FSourceSection& Out,FString& Error);
// Read-only, detached conversion. Source LOD selection never silently falls back.
bool StageStaticMesh(UStaticMesh* Asset,int32 LOD,bool HiRes,const FTransform& Transform,
 NSAIMeshTerrainImport::FSourceSection& Out,FString& Error);
}
#endif
