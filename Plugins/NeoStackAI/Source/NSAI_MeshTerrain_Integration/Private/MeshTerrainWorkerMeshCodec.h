#pragma once
#include "CoreMinimal.h"
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "DynamicMesh/DynamicMesh3.h"
namespace NSAIMeshTerrainWorkerMesh
{
// Versioned bounded transport. Vertex/triangle/overlay IDs preserved; edge IDs
// and trailing free slots are rebuilt. Both outputs remain unchanged on error.
bool Encode(const UE::Geometry::FDynamicMesh3&,TArray<uint8>&,FString&);
bool Decode(const TArray<uint8>&,UE::Geometry::FDynamicMesh3&,FString&);
}
#endif
