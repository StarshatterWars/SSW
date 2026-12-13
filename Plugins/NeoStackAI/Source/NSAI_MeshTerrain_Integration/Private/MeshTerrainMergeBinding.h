#pragma once
#include "Lua/LuaBindingRegistry.h"
#include <sol/forward.hpp>
namespace NSAIMeshTerrainMerge { void BindSource(sol::state&,FLuaSessionData&,sol::table&,const FString&); }
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
namespace UE::MeshPartition { class UMeshProviderModifier; }
namespace NSAIMeshTerrainMerge
{
struct FMergeResult
{
 FString RetainedSourceId;
 TArray<FString> ConsumedSourceIds;
 TMap<FString,TMap<int32,int32>> TriangleMaps;
};
using FExecutionScope=TFunction<bool(TFunctionRef<bool()>,FString&)>;
bool MergeSources(UE::MeshPartition::UMeshProviderModifier* Retained,const TArray<UE::MeshPartition::UMeshProviderModifier*>& Others,FLuaSessionData&,FMergeResult&,FString& Error,const FExecutionScope& ExecutionScope={});
#if WITH_DEV_AUTOMATION_TESTS
// 1 after retained write, 2 after first deletion, 3 after second deletion, etc.
void SetMergeFailureForTest(int32 Stage);
void SetMergeRecoveryFailureForTest(bool Enabled);
#endif
}
#endif
