#pragma once
#include "Lua/LuaBindingRegistry.h"
namespace sol {class state;}
namespace NSAIMeshTerrainImport
{
const TArray<FLuaFunctionDoc>& GetLuaDocs();
void BindLua(sol::state& Lua,FLuaSessionData& Session);
}
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "DynamicMesh/DynamicMesh3.h"
namespace UE::MeshPartition {class AMeshPartition;class UMeshPartitionDefinition;}
class UMaterialInterface;
namespace NSAIMeshTerrainImport
{
struct FHeightmap
{
 int32 Width=0,Height=0,BitDepth=0;
 TArray<uint16> Samples;
};
struct FSourceSection
{
 UE::Geometry::FDynamicMesh3 Mesh;
 FTransform WorldTransform;
 TArray<UMaterialInterface*> Materials;
};
bool DecodePNG(const TArray64<uint8>& Bytes,FHeightmap& Out,FString& Error);
bool StageHeightmap(const FHeightmap& Image,int32 SectionsX,int32 SectionsY,const FVector& Size,const FVector& Center,bool FlipY,TArray<FSourceSection>& Out,FString& Error);
#if WITH_DEV_AUTOMATION_TESTS
void SetCommitFailureAfterSources(int32 Count);
void SetRollbackDeletionFailure(bool Enabled);
#endif
// Consumes complete staged meshes. Creates new sources only; never replaces or
// removes existing sources and never saves packages. All sizes are world cm.
bool CommitSources(UE::MeshPartition::AMeshPartition* Existing,UE::MeshPartition::UMeshPartitionDefinition* Definition,TArray<FSourceSection>&& Sections,const FString& Label,FLuaSessionData& Session,UE::MeshPartition::AMeshPartition*& OutTerrain,TArray<FString>& OutSourceIds,FString& Error,int32 VertexBudget=65536);
}
#endif
