#pragma once
#include "Lua/LuaBindingRegistry.h"
#include <sol/forward.hpp>
namespace NSAIMeshTerrainWeld { void BindWeldSource(sol::state&,FLuaSessionData&,sol::table&,const FString&); }
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
namespace UE::MeshPartition { class UMeshProviderModifier; }
namespace NSAIMeshTerrainWeld
{
struct FWeldResult
{
 bool Changed=false;
 int32 VerticesBefore=0,VerticesAfter=0,TrianglesBefore=0,TrianglesAfter=0;
 TArray<int32> AddedVertexIds,RemovedVertexIds,AddedTriangleIds,RemovedTriangleIds;
 int32 EqualizationSplits=0;
 double MaximumPairDistance=0;
};
bool WeldSource(UE::MeshPartition::UMeshProviderModifier* Source,const TArray<int32>& KeepVertices,
 const TArray<int32>& DiscardVertices,double MaxDistance,double Interpolation,bool AllowTriangleDeletion,
 FLuaSessionData&,FWeldResult&,FString& Error);
}
#endif
