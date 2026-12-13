#pragma once
#include "Lua/LuaBindingRegistry.h"
#include <sol/forward.hpp>
namespace NSAIMeshTerrainTopology
{
void BindSource(sol::state& Lua,FLuaSessionData& Session,sol::table& Handle,const FString& Path);
void BindResectionSource(sol::state& Lua,FLuaSessionData& Session,sol::table& Handle,const FString& Path);
}
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
namespace UE::MeshPartition {class UMeshProviderModifier;}
namespace UE::Geometry {class FDynamicMesh3;}
namespace NSAIMeshTerrainTopology
{
bool EditSourceMesh(UE::MeshPartition::UMeshProviderModifier* Source,const FString& Label,
 FLuaSessionData& Session,TFunctionRef<bool(UE::Geometry::FDynamicMesh3&,const FTransform&,FString&)> Operation,
 bool& Changed,FString& Error);
struct FSplitResult
{
 FString OriginalSourceId,NewSourceId;
 TMap<int32,int32> RetainedTriangleMap,NewTriangleMap;
};
bool SplitSource(UE::MeshPartition::UMeshProviderModifier* Source,const TArray<int32>& TriangleIds,
 const FString& Label,FLuaSessionData& Session,FSplitResult& Out,FString& Error);
struct FResectionSection
{
 FIntVector Cell;
 FString SourceId;
 TMap<int32,int32> TriangleMap;
};
struct FResectionResult
{
 FString RetainedSourceId;
 bool Changed=false;
 TArray<FResectionSection> Sections;
};
bool ResectionSource(UE::MeshPartition::UMeshProviderModifier* Source,FIntVector Cells,
 FBox WorldBounds,FLuaSessionData& Session,FResectionResult& Out,FString& Error);
#if WITH_DEV_AUTOMATION_TESTS
// 0: normal, 1: fail after creation, 2: fail after retained-source write.
void SetSplitFailureForTest(int32 Stage);
void SetSplitCleanupFailureForTest(bool Enabled);
void SetResectionFailureForTest(int32 Stage);
void SetResectionCleanupFailureForTest(bool Enabled);
void SetSourceEditFailureForTest(bool Enabled);
#endif
}
#endif
