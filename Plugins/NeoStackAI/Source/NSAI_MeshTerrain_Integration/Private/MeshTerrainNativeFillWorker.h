#pragma once
#include "CoreMinimal.h"
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "DynamicMesh/DynamicMesh3.h"
namespace NSAIMeshTerrainNativeFillWorker
{
struct FOptions
{
 bool Smooth=false;
 bool IgnoreBoundaryTriangles=false,OptimizeDevelopability=true,OptimizeTriangles=true;
 double DevelopabilityTolerance=.0001;
 bool ConstrainToHoleInterior=true;
 double InteriorSmoothness=.2;
 int32 RemeshingExteriorRegionWidth=2,SmoothingExteriorRegionWidth=2,SmoothingInteriorRegionWidth=2;
 double FillDensityScalar=1;
 bool ProjectDuringRemesh=false;
};
// Disposable -NeoStackMeshWorker process ONLY. Parent owns time/memory limits.
// CapTriangles carry a fresh temporary native group; unrestricted smooth can
// modify original surrounding geometry. Output arguments are atomic on failure.
bool Execute(const UE::Geometry::FDynamicMesh3& Input,const TArray<int32>& LoopVertices,
 const FOptions&,UE::Geometry::FDynamicMesh3& Output,TArray<int32>& CapTriangles,FString& Error);
}
#endif
