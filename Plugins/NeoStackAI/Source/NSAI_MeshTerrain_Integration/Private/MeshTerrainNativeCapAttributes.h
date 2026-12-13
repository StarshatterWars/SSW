#pragma once
#include "CoreMinimal.h"
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "DynamicMesh/DynamicMesh3.h"
#include "MeshTerrainHoleFillBinding.h"
namespace NSAIMeshTerrainNativeCapAttributes
{
bool Apply(UE::Geometry::FDynamicMesh3& Result,const UE::Geometry::FDynamicMesh3& Original,
 const FTransform&,const NSAIMeshTerrainHoleFill::FHoleFillOptions&,
 const TArray<int32>& CapTriangles,FString& Error);
}
#endif
